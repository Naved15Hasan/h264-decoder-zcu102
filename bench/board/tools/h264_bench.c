/*
 * h264_bench.c -- ZCU102 H.264 decoder benchmark probe (static aarch64)
 *
 * Measures the PL decoder the way a datasheet would: per-frame commit times
 * relative to the start of the bitstream DMA, with the stream already staged
 * in the u-dma-buf (the uncached copy is NOT inside the timed window), and the
 * board's INA226 rail power sampled in a background thread over the same
 * window. It drives the same HAL as h264_player_hw and never touches the
 * design: decoder soft reset + counter clear + DMA reset, then one DMA
 * transfer of the whole (non-VCL-stripped) stream, then it watches
 * FRAME_COUNTER (diag reg 0x30) until the expected frame count is reached.
 *
 * Sub-commands
 *   h264_bench decode -i <s.264> -n <frames> [opts]   timed decode (+ power)
 *   h264_bench power  -d <sec> [-r <hz>] [--power-csv f]   power window only
 *   h264_bench rails                                   list INA226/AMS sensors
 *
 * Output: human-readable progress on stderr; exactly one machine-readable
 *   "BENCH k=v k=v ..." line on stdout per run, plus optional CSV files:
 *   --frames-csv  frame,t_ns            (t from DMA start, CLOCK_MONOTONIC)
 *   --power-csv   t_ns,<rail>_mw,...    (per sample, all INA226 channels)
 *
 * Board-side rule (see bench/README.md): keep this cheap. Frame CSVs are one
 * line per frame; power CSVs are capped at --power-max-samples rows.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>

#include "hal.h"
#include "h264_dma.h"
#include "h264_regs.h"

#define MAX_RAILS 32
#define MAX_TEMPS 8

/* ------------------------------------------------------------------ util -- */
static volatile sig_atomic_t g_stop = 0;
static void on_sig(int s) { (void)s; g_stop = 1; }

static inline uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void sleep_ns(uint64_t ns) {
    struct timespec ts = { (time_t)(ns / 1000000000ULL), (long)(ns % 1000000000ULL) };
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
}

static int read_sysfs_double(const char *path, double *out) {
    char buf[64];
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    *out = strtod(buf, NULL);
    return 0;
}

static int read_sysfs_str(const char *path, char *out, size_t cap) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    ssize_t n = read(fd, out, cap - 1);
    close(fd);
    if (n <= 0) return -1;
    out[n] = 0;
    char *nl = strchr(out, '\n');
    if (nl) *nl = 0;
    return 0;
}

/* --------------------------------------------------------------- sensors -- */
typedef struct {
    char   id[32];        /* iio:deviceN */
    char   label[48];     /* DT label (e.g. ina226-u79) or "" */
    char   bus_addr[32];  /* i2c "<bus>-00<addr>" from the device path */
    int    mux_ch;        /* PCA9548 channel of that bus, -1 if not behind a mux */
    int    fd_power;      /* in_power2_raw, kept open for pread */
    double power_scale;   /* raw * scale = mW */
    double bus_mv;        /* bus voltage at discovery (mV), for rail identification */
} rail_t;

typedef struct {
    char   id[32];
    char   chan[48];
    double raw, scale, offset;
} temp_t;

static rail_t g_rails[MAX_RAILS];
static int    g_nrails = 0;
static char   g_ams_dir[PATH_MAX] = "";

static const char *iio_root(void) {
    const char *r = getenv("BENCH_IIO_ROOT");   /* host tests point this at a fake tree */
    return (r && *r) ? r : "/sys/bus/iio/devices";
}

/* Which i2c-mux channel is bus "i2c-<n>"? Looks for .../channel-K -> i2c-<n>. */
static int mux_channel_of_bus(int bus) {
    const char *root = getenv("BENCH_I2C_ROOT");
    if (!root || !*root) root = "/sys/bus/i2c/devices";
    DIR *d = opendir(root);
    if (!d) return -1;
    struct dirent *e;
    int ch = -1;
    while (ch < 0 && (e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        for (int k = 0; k < 16 && ch < 0; k++) {
            char p[PATH_MAX + 64], tgt[PATH_MAX];
            snprintf(p, sizeof(p), "%s/%s/channel-%d", root, e->d_name, k);
            ssize_t n = readlink(p, tgt, sizeof(tgt) - 1);
            if (n <= 0) continue;
            tgt[n] = 0;
            const char *b = strrchr(tgt, '/');
            b = b ? b + 1 : tgt;
            if (strncmp(b, "i2c-", 4) == 0 && atoi(b + 4) == bus) ch = k;
        }
    }
    closedir(d);
    return ch;
}

static void discover_sensors(void) {
    DIR *d = opendir(iio_root());
    if (!d) return;
    struct dirent *e;
    char names[64][32];
    int nn = 0;
    while ((e = readdir(d)) != NULL && nn < 64) {
        if (strncmp(e->d_name, "iio:device", 10) == 0) {
            snprintf(names[nn++], sizeof(names[0]), "%.31s", e->d_name);
        }
    }
    closedir(d);
    /* numeric sort so rail order is stable between runs */
    for (int i = 0; i < nn; i++)
        for (int j = i + 1; j < nn; j++)
            if (atoi(names[j] + 10) < atoi(names[i] + 10)) {
                char t[32]; memcpy(t, names[i], 32); memcpy(names[i], names[j], 32); memcpy(names[j], t, 32);
            }
    for (int i = 0; i < nn; i++) {
        char p[PATH_MAX], name[64] = "";
        snprintf(p, sizeof(p), "%s/%s/name", iio_root(), names[i]);
        if (read_sysfs_str(p, name, sizeof(name)) != 0) continue;
        if (strstr(name, "ams")) {
            snprintf(g_ams_dir, sizeof(g_ams_dir), "%s/%s", iio_root(), names[i]);
            continue;
        }
        if (strncmp(name, "ina2", 4) != 0 || g_nrails >= MAX_RAILS) continue;
        rail_t *r = &g_rails[g_nrails];
        memset(r, 0, sizeof(*r));
        snprintf(r->id, sizeof(r->id), "%.31s", names[i]);
        snprintf(p, sizeof(p), "%s/%s/of_node/label", iio_root(), names[i]);
        if (read_sysfs_str(p, r->label, sizeof(r->label)) != 0) r->label[0] = 0;
        /* resolve ".../i2c-N/N-00AA/iio:deviceM" -> "N-00AA" */
        char link[PATH_MAX], real[PATH_MAX];
        snprintf(link, sizeof(link), "%s/%s", iio_root(), names[i]);
        if (realpath(link, real)) {
            char *slash = strrchr(real, '/');
            if (slash) {
                *slash = 0;
                char *prev = strrchr(real, '/');
                if (prev) snprintf(r->bus_addr, sizeof(r->bus_addr), "%.31s", prev + 1);
            }
        }
        r->mux_ch = r->bus_addr[0] ? mux_channel_of_bus(atoi(r->bus_addr)) : -1;
        snprintf(p, sizeof(p), "%s/%s/in_power2_scale", iio_root(), names[i]);
        if (read_sysfs_double(p, &r->power_scale) != 0) continue;
        double vraw = 0, vscale = 0;
        snprintf(p, sizeof(p), "%s/%s/in_voltage1_raw", iio_root(), names[i]);
        read_sysfs_double(p, &vraw);
        snprintf(p, sizeof(p), "%s/%s/in_voltage1_scale", iio_root(), names[i]);
        read_sysfs_double(p, &vscale);
        r->bus_mv = vraw * vscale;
        snprintf(p, sizeof(p), "%s/%s/in_power2_raw", iio_root(), names[i]);
        r->fd_power = open(p, O_RDONLY);
        if (r->fd_power < 0) continue;
        g_nrails++;
    }
}

static double rail_read_mw(const rail_t *r) {
    char buf[32];
    ssize_t n = pread(r->fd_power, buf, sizeof(buf) - 1, 0);
    if (n <= 0) return -1.0;
    buf[n] = 0;
    return strtod(buf, NULL) * r->power_scale;
}

/* AMS: print every in_temp*_raw as "<chan>=<degC>" into out */
static void ams_temps(char *out, size_t cap) {
    out[0] = 0;
    if (!g_ams_dir[0]) { snprintf(out, cap, "ams=none"); return; }
    DIR *d = opendir(g_ams_dir);
    if (!d) return;
    struct dirent *e;
    size_t len = 0;
    while ((e = readdir(d)) != NULL) {
        const char *n = e->d_name;
        size_t L = strlen(n);
        if (strncmp(n, "in_temp", 7) != 0 || L < 5 || strcmp(n + L - 4, "_raw") != 0) continue;
        char base[64], p[PATH_MAX + 128];
        snprintf(base, sizeof(base), "%.*s", (int)(L - 4), n);
        double raw = 0, scale = 1, offset = 0;
        snprintf(p, sizeof(p), "%s/%s_raw", g_ams_dir, base);    if (read_sysfs_double(p, &raw)) continue;
        snprintf(p, sizeof(p), "%s/%s_scale", g_ams_dir, base);  read_sysfs_double(p, &scale);
        snprintf(p, sizeof(p), "%s/%s_offset", g_ams_dir, base); read_sysfs_double(p, &offset);
        /* iio: value = (raw + offset) * scale, in milli-degC */
        double c = (raw + offset) * scale / 1000.0;
        int w = snprintf(out + len, cap - len, "%s%s=%.1f", len ? "," : "", base, c);
        if (w < 0 || (size_t)w >= cap - len) break;
        len += (size_t)w;
    }
    closedir(d);
}

/* ---------------------------------------------------------- power thread -- */
typedef struct {
    double     rate_hz;
    size_t     max_samples;
    FILE      *csv;
    volatile int run;
    /* accumulation, guarded by window flag */
    volatile int   in_window;
    double     sum_mw[MAX_RAILS];
    double     min_mw[MAX_RAILS];
    double     max_mw[MAX_RAILS];
    uint64_t   n;          /* samples inside the window */
    uint64_t   n_total;
    uint64_t   t0_ns;
} power_ctx_t;

static void *power_thread(void *arg) {
    power_ctx_t *pc = (power_ctx_t *)arg;
    uint64_t period = (uint64_t)(1e9 / (pc->rate_hz > 0 ? pc->rate_hz : 20.0));
    uint64_t next = now_ns();
    size_t rows = 0;
    while (pc->run) {
        uint64_t t = now_ns();
        double mw[MAX_RAILS];
        for (int i = 0; i < g_nrails; i++) mw[i] = rail_read_mw(&g_rails[i]);
        if (pc->in_window) {
            for (int i = 0; i < g_nrails; i++) {
                pc->sum_mw[i] += mw[i];
                if (pc->n == 0 || mw[i] < pc->min_mw[i]) pc->min_mw[i] = mw[i];
                if (pc->n == 0 || mw[i] > pc->max_mw[i]) pc->max_mw[i] = mw[i];
            }
            pc->n++;
        }
        pc->n_total++;
        if (pc->csv && rows < pc->max_samples) {
            fprintf(pc->csv, "%" PRId64 ",%d", (int64_t)(t - pc->t0_ns), pc->in_window ? 1 : 0);
            for (int i = 0; i < g_nrails; i++) fprintf(pc->csv, ",%.1f", mw[i]);
            fputc('\n', pc->csv);
            rows++;
        }
        next += period;
        uint64_t n2 = now_ns();
        if (next > n2) sleep_ns(next - n2); else next = n2;
    }
    return NULL;
}

static void power_csv_header(FILE *f) {
    fprintf(f, "t_ns,in_window");
    for (int i = 0; i < g_nrails; i++) fprintf(f, ",%s_mw", g_rails[i].id);
    fputc('\n', f);
    /* identification rows, prefixed with '#', parsed by bench/analysis */
    for (int i = 0; i < g_nrails; i++)
        fprintf(f, "# rail %s label=%s bus=%s mux_ch=%d bus_mv=%.0f\n", g_rails[i].id,
                g_rails[i].label[0] ? g_rails[i].label : "-",
                g_rails[i].bus_addr[0] ? g_rails[i].bus_addr : "-", g_rails[i].mux_ch, g_rails[i].bus_mv);
}

static void print_power_summary(const power_ctx_t *pc) {
    double total = 0;
    for (int i = 0; i < g_nrails; i++) {
        double avg = pc->n ? pc->sum_mw[i] / (double)pc->n : 0;
        total += avg;
        printf(" p_%s=%.1f", g_rails[i].id, avg);
    }
    printf(" p_samples=%" PRIu64 " p_total_mw=%.1f", pc->n, total);
}

/* ---------------------------------------------------------- annex-b scan -- */
static int next_sc(const uint8_t *b, size_t len, size_t from, size_t *sclen) {
    for (size_t i = from; i + 2 < len; i++) {
        if (b[i] == 0 && b[i + 1] == 0) {
            if (b[i + 2] == 1) { *sclen = 3; return (int)i; }
            if (i + 3 < len && b[i + 2] == 0 && b[i + 3] == 1) { *sclen = 4; return (int)i; }
        }
    }
    return -1;
}

typedef struct { size_t vcl, idr, multi_slice, stripped; } scan_t;

/* Copy the stream into dst dropping SEI(6)/AUD(9)/filler(12) exactly as
 * h264_player_hw --strip-non-vcl does; count VCL NALs on the way. */
static size_t stage_stream(const uint8_t *in, size_t len, uint8_t *dst, size_t cap, scan_t *sc) {
    memset(sc, 0, sizeof(*sc));
    size_t l = 0, o = 0;
    int p = next_sc(in, len, 0, &l);
    if (p < 0) return 0;
    while (p >= 0) {
        size_t l2 = 0;
        int q = next_sc(in, len, (size_t)p + l, &l2);
        size_t end = q >= 0 ? (size_t)q : len;
        uint8_t t = ((size_t)p + l < end) ? (in[p + l] & 0x1F) : 0;
        if (t == 6 || t == 9 || t == 12) {
            sc->stripped++;
        } else {
            if (o + (end - (size_t)p) > cap) return 0;
            mmio_safe_memcpy(dst + o, in + p, end - (size_t)p);
            o += end - (size_t)p;
            if (t == 1 || t == 5) {
                sc->vcl++;
                if (t == 5) sc->idr++;
                /* first_mb_in_slice != 0 -> ue(v) does not start with '1' */
                if ((size_t)p + l + 1 < end && (in[p + l + 1] & 0x80) == 0) sc->multi_slice++;
            }
        }
        p = q; l = l2;
    }
    return o;
}

/* ---------------------------------------------------------------- decode -- */
typedef struct {
    const char *input, *udmabuf, *backend, *frames_csv, *power_csv, *label;
    uint32_t    expect;
    int         cpu;
    double      timeout_s, idle_s, power_hz, clk_mhz;
    uint64_t    poll_ns;
    size_t      power_max;
    bool        power;
} dec_opts_t;

static int cmd_decode(const dec_opts_t *o) {
    FILE *f = fopen(o->input, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", o->input); return 2; }
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *raw = malloc((size_t)fsz);
    if (!raw || fread(raw, 1, (size_t)fsz, f) != (size_t)fsz) { fclose(f); return 2; }
    fclose(f);

    if (o->cpu >= 0) {
        cpu_set_t cs; CPU_ZERO(&cs); CPU_SET(o->cpu, &cs);
        sched_setaffinity(0, sizeof(cs), &cs);
    }

    hal_context_t ctx;
    int rc = hal_init_hw_backend(&ctx, o->udmabuf, 0, 0, o->backend);
    if (rc != HAL_SUCCESS) { fprintf(stderr, "HAL init failed (%d)\n", rc); free(raw); return 3; }
    uint32_t magic = 0;
    if (hal_probe_magic(&ctx, &magic) != HAL_SUCCESS) {
        fprintf(stderr, "presence probe failed (0x%08X)\n", magic);
        hal_cleanup(&ctx); free(raw); return 3;
    }

    /* 1. stage (outside the timed window; the u-dma-buf is uncached/WC) */
    scan_t sc;
    uint64_t ts0 = now_ns();
    size_t staged = stage_stream(raw, (size_t)fsz, (uint8_t *)ctx.buf_virt_addr,
                                 ctx.buf_size - H264_DMA_TAIL_FRAMING_LEN, &sc);
    if (staged == 0) { fprintf(stderr, "stream does not fit the %zu B DMA buffer\n", ctx.buf_size);
                       hal_cleanup(&ctx); free(raw); return 4; }
    if (sc.multi_slice) {
        fprintf(stderr, "REFUSED: %zu slice NALs with first_mb_in_slice>0 (multi-slice hangs the decoder, F12)\n",
                sc.multi_slice);
        printf("BENCH label=%s result=REFUSED reason=multi_slice\n", o->label);
        hal_cleanup(&ctx); free(raw); return 5;
    }
    size_t dma_len = 0;
    if (h264_dma_append_tail_framing(ctx.buf_virt_addr, staged, ctx.buf_size, &dma_len) != 0) {
        hal_cleanup(&ctx); free(raw); return 4;
    }
    if (dma_len > AXI_DMA_MAX_TRANSFER_LEN) { hal_cleanup(&ctx); free(raw); return 4; }
    hal_dma_buf_sync(&ctx, 0, dma_len, 1);
    uint64_t stage_ns = now_ns() - ts0;
    uint32_t expect = o->expect ? o->expect : (uint32_t)sc.vcl;

    /* 2. power sampler (starts before reset so the CSV shows the transition) */
    power_ctx_t pc;
    memset(&pc, 0, sizeof(pc));
    pthread_t pth;
    FILE *pcsv = NULL;
    if (o->power && g_nrails > 0) {
        if (o->power_csv) { pcsv = fopen(o->power_csv, "w"); if (pcsv) power_csv_header(pcsv); }
        pc.rate_hz = o->power_hz; pc.max_samples = o->power_max; pc.csv = pcsv;
        pc.run = 1; pc.t0_ns = now_ns();
        pthread_create(&pth, NULL, power_thread, &pc);
        sleep_ns(300000000ULL); /* 300 ms of pre-decode baseline in the CSV */
    }

    char temps0[512]; ams_temps(temps0, sizeof(temps0));

    /* 3. reset + clear + DMA reset, exactly like the player */
    hal_decoder_reset(&ctx);
    hal_clear_counters(&ctx);
    if (hal_dma_reset(&ctx) != HAL_SUCCESS) {
        fprintf(stderr, "DMA reset failed\n");
        if (o->power) { pc.run = 0; pthread_join(pth, NULL); }
        hal_cleanup(&ctx); free(raw); return 6;
    }

    uint64_t *ft = calloc((size_t)expect + 2, sizeof(uint64_t));
    uint32_t last = hal_reg_read(&ctx, H264_REG_FRAME_COUNTER);
    uint32_t base = last;  /* should be 0 after clear */

    /* 4. timed window: t=0 at the DMA length write */
    uint64_t t0 = now_ns();
    pc.t0_ns = t0;   /* power CSV time base = DMA start (pre-roll rows are negative) */
    rc = h264_dma_submit_transfer(ctx.dma_vaddr, ctx.buf_phys_addr, dma_len);
    if (rc != DMA_SUCCESS) {
        fprintf(stderr, "DMA submit failed (%d)\n", rc);
        if (o->power) { pc.run = 0; pthread_join(pth, NULL); }
        hal_cleanup(&ctx); free(raw); free(ft); return 6;
    }
    uint64_t dma_done_ns = 0, last_change = t0;
    uint64_t deadline = t0 + (uint64_t)(o->timeout_s * 1e9);
    uint32_t got = 0, dma_err = 0;
    bool window_open = false;
    const char *why = "complete";
    while (!g_stop) {
        uint32_t fc = hal_reg_read(&ctx, H264_REG_FRAME_COUNTER);
        uint64_t t = now_ns();
        if (fc != last) {
            uint32_t n = fc - base;
            /* a counter that jumps by >1 between polls is recorded at the same t */
            for (uint32_t k = got + 1; k <= n && k <= expect + 1; k++) ft[k] = t - t0;
            got = n;
            last = fc;
            last_change = t;
            if (o->power && !window_open) { pc.in_window = 1; window_open = true; }
        }
        if (!dma_done_ns) {
            uint32_t sr = hal_dma_reg_read(&ctx, AXI_DMA_REG_MM2S_DMASR);
            if (sr & AXI_DMA_DMASR_ERR_ALL) { dma_err = sr; why = "dma_error"; break; }
            if (sr & (AXI_DMA_DMASR_IDLE | AXI_DMA_DMASR_IOC_IRQ)) dma_done_ns = t - t0;
        }
        if (got >= expect) break;
        if (t > deadline) { why = "timeout"; break; }
        if ((t - last_change) > (uint64_t)(o->idle_s * 1e9)) {
            if (dma_done_ns) { why = "stalled"; break; }
            /* a latched fault (CAVLC/IQIT/deblock/DPB/outfmt domains, bits 0-4, or the frame-barrier
             * watchdog, bit 7) with no frame progress: the decoder has stopped and back-pressures
             * the DMA, which then never completes, so don't wait for the timeout */
            if (hal_reg_read(&ctx, H264_REG_GLOBAL_STATUS) & 0x9FU) { why = "fault"; break; }
        }
        if (o->poll_ns) sleep_ns(o->poll_ns);
    }
    uint64_t t_end = now_ns() - t0;
    if (o->power) {
        pc.in_window = 0;
        sleep_ns(300000000ULL);      /* 300 ms post-decode tail in the CSV */
        pc.run = 0;
        pthread_join(pth, NULL);
        if (pcsv) fclose(pcsv);
    }
    char temps1[512]; ams_temps(temps1, sizeof(temps1));

    hal_diag_snapshot_t d;
    hal_read_diag(&ctx, &d);
    if (dma_done_ns) {  /* ack IOC so the next run starts clean */
        hal_dma_reg_write(&ctx, AXI_DMA_REG_MM2S_DMASR, AXI_DMA_DMASR_IOC_IRQ);
    }

    if (o->frames_csv) {
        FILE *fc = fopen(o->frames_csv, "w");
        if (fc) {
            fprintf(fc, "frame,t_ns\n");
            for (uint32_t k = 1; k <= got && k <= expect; k++) fprintf(fc, "%u,%" PRIu64 "\n", k, ft[k]);
            fclose(fc);
        }
    }

    /* board-side headline numbers (the analysis recomputes everything from CSV) */
    uint32_t n = got < expect ? got : expect;
    double first_ms = n >= 1 ? ft[1] / 1e6 : 0;
    double last_ms  = n >= 1 ? ft[n] / 1e6 : 0;
    double fps_all  = (n >= 1 && ft[n]) ? n / (ft[n] / 1e9) : 0;
    double fps_ss   = (n >= 2 && ft[n] > ft[1]) ? (n - 1) / ((ft[n] - ft[1]) / 1e9) : 0;
    uint64_t max_gap = 0;
    for (uint32_t k = 2; k <= n; k++) if (ft[k] - ft[k - 1] > max_gap) max_gap = ft[k] - ft[k - 1];
    bool faults = (d.global_status & H264_STATUS_ALL_FAULTS_V52_MASK) != 0;
    const char *result = (n == expect && !faults && !dma_err && strcmp(why, "complete") == 0) ? "PASS" : "FAIL";

    printf("BENCH label=%s result=%s why=%s file_bytes=%ld dma_bytes=%zu vcl=%zu idr=%zu stripped=%zu"
           " expect=%u frames=%u stage_ms=%.1f first_ms=%.3f last_ms=%.3f dma_done_ms=%.3f end_ms=%.3f"
           " fps_all=%.3f fps_ss=%.3f max_gap_ms=%.3f gstat=0x%02X cavlc=%u(%u) iqit=%u(%u) deblock=%u(%u)"
           " dpb=%u(%u) outfmt=%u(%u) underrun=%u hw_frame_counter=%u mb_cyc_last=%u dmasr_err=0x%08X"
           " poll_us=%.0f cpu=%d",
           o->label, result, why, fsz, dma_len, sc.vcl, sc.idr, sc.stripped, expect, n,
           stage_ns / 1e6, first_ms, last_ms, dma_done_ns / 1e6, t_end / 1e6, fps_all, fps_ss, max_gap / 1e6,
           d.global_status, d.cavlc_fault_code, d.cavlc_fault_count, d.iqit_fault_code, d.iqit_fault_count,
           d.deblock_fault_code, d.deblock_fault_count, d.dpb_fault_code, d.dpb_fault_count,
           d.outfmt_fault_code, d.outfmt_fault_count, d.underrun_repeat_count, d.frame_counter,
           d.mb_cycle_count_last, dma_err, o->poll_ns / 1e3, o->cpu);
    if (o->power && g_nrails) print_power_summary(&pc);
    printf(" temps_start=%s temps_end=%s\n", temps0, temps1);
    fflush(stdout);

    fprintf(stderr, "[bench] %s: %s %u/%u frames, first %.1f ms, %.2f fps (steady %.2f), worst gap %.1f ms, gstat=0x%02X\n",
            o->label, result, n, expect, first_ms, fps_all, fps_ss, max_gap / 1e6, d.global_status);

    free(ft);
    hal_cleanup(&ctx);
    free(raw);
    return strcmp(result, "PASS") == 0 ? 0 : 1;
}

/* ----------------------------------------------------------------- power -- */
static int cmd_power(double secs, double hz, const char *csv, size_t max_rows, const char *label) {
    if (g_nrails == 0) { printf("BENCH label=%s result=SKIP reason=no_ina226\n", label); return 0; }
    power_ctx_t pc;
    memset(&pc, 0, sizeof(pc));
    FILE *f = NULL;
    if (csv) { f = fopen(csv, "w"); if (f) power_csv_header(f); }
    pc.rate_hz = hz; pc.max_samples = max_rows; pc.csv = f; pc.run = 1; pc.t0_ns = now_ns();
    pc.in_window = 1;
    char t0[512]; ams_temps(t0, sizeof(t0));
    pthread_t th;
    pthread_create(&th, NULL, power_thread, &pc);
    uint64_t end = now_ns() + (uint64_t)(secs * 1e9);
    while (!g_stop && now_ns() < end) sleep_ns(50000000ULL);
    pc.run = 0;
    pthread_join(th, NULL);
    if (f) fclose(f);
    char t1[512]; ams_temps(t1, sizeof(t1));
    printf("BENCH label=%s result=PASS window_s=%.2f", label, secs);
    print_power_summary(&pc);
    printf(" temps_start=%s temps_end=%s\n", t0, t1);
    return 0;
}

static int cmd_rails(void) {
    printf("# id label bus_addr mux_ch bus_mV power_mW_now\n");
    for (int i = 0; i < g_nrails; i++)
        printf("RAIL %s %s %s %d %.0f %.1f\n", g_rails[i].id, g_rails[i].label[0] ? g_rails[i].label : "-",
               g_rails[i].bus_addr[0] ? g_rails[i].bus_addr : "-", g_rails[i].mux_ch, g_rails[i].bus_mv,
               rail_read_mw(&g_rails[i]));
    char t[512]; ams_temps(t, sizeof(t));
    printf("AMS %s %s\n", g_ams_dir[0] ? g_ams_dir : "-", t);
    return 0;
}

/* ------------------------------------------------------------------ main -- */
static void usage(void) {
    fprintf(stderr,
        "usage:\n"
        "  h264_bench decode -i <s.264> [-n frames] [--label L] [--frames-csv f] [--power]\n"
        "                    [--power-csv f] [--power-hz 50] [--power-max-samples 4000]\n"
        "                    [--poll-us 20] [--cpu 3] [--timeout-s 120] [--idle-s 2]\n"
        "                    [-u h264buf] [--backend auto|uio|devmem]\n"
        "  h264_bench power  -d <sec> [--power-hz 20] [--power-csv f] [--label L]\n"
        "  h264_bench rails\n");
}

int main(int argc, char **argv) {
    if (argc < 2) { usage(); return 2; }
    const char *cmd = argv[1];
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    discover_sensors();

    dec_opts_t o = {
        .input = NULL, .udmabuf = "h264buf", .backend = "auto", .frames_csv = NULL,
        .power_csv = NULL, .label = "run", .expect = 0, .cpu = 3, .timeout_s = 120.0,
        .idle_s = 2.0, .power_hz = 50.0, .clk_mhz = 200.0, .poll_ns = 20000,
        .power_max = 4000, .power = false,
    };
    double secs = 10.0;
    static struct option lo[] = {
        {"input", 1, 0, 'i'}, {"frames", 1, 0, 'n'}, {"udmabuf", 1, 0, 'u'},
        {"backend", 1, 0, 'b'}, {"frames-csv", 1, 0, 1}, {"power-csv", 1, 0, 2},
        {"label", 1, 0, 3}, {"cpu", 1, 0, 4}, {"timeout-s", 1, 0, 5}, {"idle-s", 1, 0, 6},
        {"power-hz", 1, 0, 7}, {"poll-us", 1, 0, 8}, {"power-max-samples", 1, 0, 9},
        {"power", 0, 0, 10}, {"duration", 1, 0, 'd'}, {0, 0, 0, 0}
    };
    optind = 2;
    int c;
    while ((c = getopt_long(argc, argv, "i:n:u:b:d:", lo, NULL)) != -1) {
        switch (c) {
            case 'i': o.input = optarg; break;
            case 'n': o.expect = (uint32_t)strtoul(optarg, NULL, 0); break;
            case 'u': o.udmabuf = optarg; break;
            case 'b': o.backend = optarg; break;
            case 'd': secs = strtod(optarg, NULL); break;
            case 1: o.frames_csv = optarg; break;
            case 2: o.power_csv = optarg; break;
            case 3: o.label = optarg; break;
            case 4: o.cpu = atoi(optarg); break;
            case 5: o.timeout_s = strtod(optarg, NULL); break;
            case 6: o.idle_s = strtod(optarg, NULL); break;
            case 7: o.power_hz = strtod(optarg, NULL); break;
            case 8: o.poll_ns = (uint64_t)(strtod(optarg, NULL) * 1000.0); break;
            case 9: o.power_max = (size_t)strtoul(optarg, NULL, 0); break;
            case 10: o.power = true; break;
            default: usage(); return 2;
        }
    }
    /* the power window must never write an unbounded file on the SD card */
    if (o.power_max > 20000) o.power_max = 20000;
    if (o.power_hz > 200) o.power_hz = 200;

    if (strcmp(cmd, "decode") == 0) {
        if (!o.input) { usage(); return 2; }
        return cmd_decode(&o);
    }
    if (strcmp(cmd, "power") == 0) {
        if (secs > 120) secs = 120;
        return cmd_power(secs, o.power_hz, o.power_csv, o.power_max, o.label);
    }
    if (strcmp(cmd, "rails") == 0) return cmd_rails();
    usage();
    return 2;
}
