/*
 * rca_probe.c - ZCU102 H.264 decoder Root-Cause-Analysis register probe & event sampler
 *
 * READ-ONLY OBSERVATION TOOL. It never reconfigures the design. The only writes it can
 * issue are the ones the existing board software already performs:
 *   - DIAG +0x38 CONTROL  (bit0 = clear counters, bit1 = decoder soft reset)  [explicit sub-commands only]
 *   - VTC  +0x04 ISR      (W1C of sticky frame-sync event bits, for vsync-rate measurement only)
 *
 * Apertures (from hw/vivado/scripts/build_full_system_bd.tcl / sw/app/zcu102_hdmi_bringup.c):
 *   VTC  0xA0000000   DIAG 0xA0010000   DMA 0xA0020000   IIC 0xA0030000
 *   GPIO 0xA0040000   VPHY 0xA0050000   (64 KiB each)
 *
 * Mapping: generic-uio node whose maps/map0/addr matches the base (preferred), else /dev/mem O_SYNC.
 * Force with RCA_BACKEND=uio|devmem.
 *
 * Sub-commands:
 *   info                         resolve and print every aperture/backends
 *   dump                         one key=value snapshot of all observable registers
 *   rd <phys_hex>                single 32-bit read (must fall inside a known aperture)
 *   clear                        DIAG CONTROL = 0x1 (clear fault/frame counters)
 *   softreset                    DIAG CONTROL = 0x2 (decoder soft reset strobe)
 *   vtc-rate <ms>                count VTC ISR frame-sync events for <ms>; prints Hz per event bit
 *   src tpg|live [pattern]       GPIO ch1 source select (same write as zcu102_hdmi_bringup)
 *   sample [opts]                high-rate poll of GPIO ch2 + DIAG counters; logs transitions
 *       -d <ms>        max duration (default 10000)
 *       -o <csv>       event CSV output (default stdout)
 *       -s <file>      summary key=value output (default stderr)
 *       -p <pid>       stop <tail_ms> after this pid exits
 *       -t <tail_ms>   tail time after pid exit (default 3000)
 *       -m             accept human markers on stdin (each line -> MARK row; first char = tag)
 *       -h <ms>        heartbeat row period (default 100)
 *
 * Build: see Makefile (static aarch64). Host build (-DRCA_HOST_MOCK) is only for syntax checks.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <signal.h>
#include <time.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/wait.h>

#define AP_SPAN 0x10000UL

enum { AP_VTC = 0, AP_DIAG, AP_DMA, AP_IIC, AP_GPIO, AP_VPHY, AP_COUNT };

typedef struct {
    const char *name;
    uint64_t    phys;
    volatile uint32_t *base;
    char        how[320];
} aperture_t;

static aperture_t g_ap[AP_COUNT] = {
    { "VTC",  0xA0000000ULL, NULL, "" },
    { "DIAG", 0xA0010000ULL, NULL, "" },
    { "DMA",  0xA0020000ULL, NULL, "" },
    { "IIC",  0xA0030000ULL, NULL, "" },
    { "GPIO", 0xA0040000ULL, NULL, "" },
    { "VPHY", 0xA0050000ULL, NULL, "" },
};

/* ---- register offsets ---- */
#define DIAG_GSTAT      0x00
#define DIAG_CAVLC_CODE 0x04
#define DIAG_CAVLC_CNT  0x08
#define DIAG_IQIT_CODE  0x0C
#define DIAG_IQIT_CNT   0x10
#define DIAG_DBK_CODE   0x14
#define DIAG_DBK_CNT    0x18
#define DIAG_DPB_CODE   0x1C
#define DIAG_DPB_CNT    0x20
#define DIAG_OF_CODE    0x24
#define DIAG_OF_CNT     0x28
#define DIAG_UNDERRUN   0x2C
#define DIAG_FRAMES     0x30
#define DIAG_MBCYC      0x34
#define DIAG_CTRL       0x38
#define DIAG_MAGIC      0x3C

#define GPIO_DATA       0x000
#define GPIO_TRI        0x004
#define GPIO_DATA2      0x008
#define GPIO_TRI2       0x00C

#define VPHY_VER        0x000
#define VPHY_PLL_LOCK   0x018
#define VPHY_TXINIT_STS 0x020
#define VPHY_TX_STS     0x078
#define VPHY_INTR_STS   0x11C
#define VPHY_MMCM_CTRL  0x120
#define VPHY_CLKDET_ST  0x204
#define VPHY_CLKDET_FTX 0x20C
#define VPHY_MMCM_LOCKED (1U << 9)

#define VTC_CTL 0x000
#define VTC_ISR 0x004
#define VTC_ERR 0x008
#define VTC_VER 0x010
#define VTC_GASIZE 0x060
#define VTC_GTSTAT 0x064
#define VTC_GHSIZE 0x070
#define VTC_GVSIZE 0x074

#define DMA_CR  0x00
#define DMA_SR  0x04
#define DMA_LEN 0x28

static volatile sig_atomic_t g_stop = 0;
static void on_sig(int s) { (void)s; g_stop = 1; }

static uint64_t now_ns(clockid_t c) {
    struct timespec ts;
    clock_gettime(c, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int read_sysfs_u64(const char *path, uint64_t *out) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char buf[64] = {0};
    if (!fgets(buf, sizeof buf, f)) { fclose(f); return -1; }
    fclose(f);
    *out = strtoull(buf, NULL, 0);
    return 0;
}

static volatile uint32_t *map_uio(uint64_t phys, char *how, size_t howlen) {
    DIR *d = opendir("/sys/class/uio");
    if (!d) return NULL;
    struct dirent *de;
    volatile uint32_t *res = NULL;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "uio", 3) != 0) continue;
        char p[300];
        uint64_t addr = 0, size = 0;
        snprintf(p, sizeof p, "/sys/class/uio/%s/maps/map0/addr", de->d_name);
        if (read_sysfs_u64(p, &addr) != 0) continue;
        snprintf(p, sizeof p, "/sys/class/uio/%s/maps/map0/size", de->d_name);
        if (read_sysfs_u64(p, &size) != 0) size = AP_SPAN;
        if (addr != phys) continue;
        snprintf(p, sizeof p, "/dev/%s", de->d_name);
        int fd = open(p, O_RDWR | O_SYNC);
        if (fd < 0) continue;
        void *m = mmap(NULL, AP_SPAN, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);
        if (m == MAP_FAILED) continue;
        snprintf(how, howlen, "uio:%s", p);
        res = (volatile uint32_t *)m;
        break;
    }
    closedir(d);
    return res;
}

static volatile uint32_t *map_devmem(uint64_t phys, char *how, size_t howlen) {
    int fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) return NULL;
    void *m = mmap(NULL, AP_SPAN, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)phys);
    close(fd);
    if (m == MAP_FAILED) return NULL;
    snprintf(how, howlen, "devmem");
    return (volatile uint32_t *)m;
}

static void map_all(void) {
    if (getenv("RCA_MOCK")) { /* host dry-run: anonymous RAM stands in for every aperture */
        for (int i = 0; i < AP_COUNT; i++) {
            void *m = mmap(NULL, AP_SPAN, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            g_ap[i].base = (m == MAP_FAILED) ? NULL : (volatile uint32_t *)m;
            snprintf(g_ap[i].how, sizeof g_ap[i].how, "MOCK");
        }
        if (g_ap[1].base) g_ap[1].base[0x3C >> 2] = 0xDEADBEEFu;
        if (g_ap[4].base) g_ap[4].base[0x8 >> 2] = 0x141u;
        return;
    }
    const char *be = getenv("RCA_BACKEND");
    bool want_uio = !be || !strcmp(be, "auto") || !strcmp(be, "uio");
    bool want_mem = !be || !strcmp(be, "auto") || !strcmp(be, "devmem");
    for (int i = 0; i < AP_COUNT; i++) {
        if (want_uio) g_ap[i].base = map_uio(g_ap[i].phys, g_ap[i].how, sizeof g_ap[i].how);
        if (!g_ap[i].base && want_mem) g_ap[i].base = map_devmem(g_ap[i].phys, g_ap[i].how, sizeof g_ap[i].how);
        if (!g_ap[i].base) snprintf(g_ap[i].how, sizeof g_ap[i].how, "UNMAPPED");
    }
}

static inline uint32_t rd(int ap, uint32_t off) {
    if (!g_ap[ap].base) return 0xFFFFFFFFu;
    return g_ap[ap].base[off >> 2];
}
static inline void wr(int ap, uint32_t off, uint32_t v) {
    if (!g_ap[ap].base) return;
    g_ap[ap].base[off >> 2] = v;
    __sync_synchronize();
}

static bool vtc_safe(void) {
    if (!g_ap[AP_VPHY].base || !g_ap[AP_VTC].base) return false;
    return (rd(AP_VPHY, VPHY_MMCM_CTRL) & VPHY_MMCM_LOCKED) != 0;
}

/* ------------------------------------------------------------------ */
static int cmd_info(void) {
    for (int i = 0; i < AP_COUNT; i++)
        printf("aperture.%s.phys=0x%010llx\naperture.%s.backend=%s\n",
               g_ap[i].name, (unsigned long long)g_ap[i].phys, g_ap[i].name, g_ap[i].how);
    return 0;
}

static int cmd_dump(void) {
    uint64_t t = now_ns(CLOCK_REALTIME);
    printf("dump.realtime_ns=%llu\n", (unsigned long long)t);
    cmd_info();
    if (g_ap[AP_DIAG].base) {
        static const struct { uint32_t off; const char *n; } dregs[] = {
            {DIAG_GSTAT,"global_status"},{DIAG_CAVLC_CODE,"cavlc_code"},{DIAG_CAVLC_CNT,"cavlc_count"},
            {DIAG_IQIT_CODE,"iqit_code"},{DIAG_IQIT_CNT,"iqit_count"},{DIAG_DBK_CODE,"deblock_code"},
            {DIAG_DBK_CNT,"deblock_count"},{DIAG_DPB_CODE,"dpb_code"},{DIAG_DPB_CNT,"dpb_count"},
            {DIAG_OF_CODE,"outfmt_code"},{DIAG_OF_CNT,"outfmt_count"},{DIAG_UNDERRUN,"underrun_repeat"},
            {DIAG_FRAMES,"frame_counter"},{DIAG_MBCYC,"mb_cycles_last"},{DIAG_CTRL,"control"},{DIAG_MAGIC,"magic"},
            {0x40,"unmapped_0x40"},{0x7C,"unmapped_0x7C"}
        };
        for (size_t i = 0; i < sizeof dregs / sizeof dregs[0]; i++)
            printf("diag.%s=0x%08x\n", dregs[i].n, rd(AP_DIAG, dregs[i].off));
    }
    if (g_ap[AP_GPIO].base) {
        uint32_t g1 = rd(AP_GPIO, GPIO_DATA), g2 = rd(AP_GPIO, GPIO_DATA2);
        printf("gpio.ch1=0x%08x\ngpio.ch1.ext_src_sel=%u\ngpio.ch1.pattern=%u\n", g1, (g1 >> 2) & 1, g1 & 3);
        printf("gpio.tri1=0x%08x\ngpio.tri2=0x%08x\n", rd(AP_GPIO, GPIO_TRI), rd(AP_GPIO, GPIO_TRI2));
        printf("gpio.ch2=0x%03x\n", g2 & 0x7FF);
        printf("gpio.ch2.link_ready=%u\ngpio.ch2.tmds_cdc_ovf_sticky=%u\ngpio.ch2.tmds_cdc_unf_sticky=%u\n",
               g2 & 1, (g2 >> 1) & 1, (g2 >> 2) & 1);
        printf("gpio.ch2.link_state=%u\ngpio.ch2.hpd=%u\ngpio.ch2.si5324_lol=%u\n", (g2 >> 3) & 7, (g2 >> 6) & 1, (g2 >> 7) & 1);
        printf("gpio.ch2.vidout_locked=%u\ngpio.ch2.vidout_ovf=%u\ngpio.ch2.vidout_unf=%u\n",
               (g2 >> 8) & 1, (g2 >> 9) & 1, (g2 >> 10) & 1);
    }
    if (g_ap[AP_VPHY].base) {
        printf("vphy.version=0x%08x\nvphy.pll_lock=0x%08x\nvphy.tx_init_sts=0x%08x\nvphy.tx_sts=0x%08x\n",
               rd(AP_VPHY, VPHY_VER), rd(AP_VPHY, VPHY_PLL_LOCK), rd(AP_VPHY, VPHY_TXINIT_STS), rd(AP_VPHY, VPHY_TX_STS));
        printf("vphy.intr_sts=0x%08x\nvphy.mmcm_ctrl=0x%08x\nvphy.clkdet_stat=0x%08x\nvphy.tx_refclk_hz=%u\n",
               rd(AP_VPHY, VPHY_INTR_STS), rd(AP_VPHY, VPHY_MMCM_CTRL), rd(AP_VPHY, VPHY_CLKDET_ST), rd(AP_VPHY, VPHY_CLKDET_FTX));
    }
    if (vtc_safe()) {
        printf("vtc.ctl=0x%08x\nvtc.isr=0x%08x\nvtc.err=0x%08x\nvtc.version=0x%08x\n",
               rd(AP_VTC, VTC_CTL), rd(AP_VTC, VTC_ISR), rd(AP_VTC, VTC_ERR), rd(AP_VTC, VTC_VER));
        printf("vtc.gen_active_size=0x%08x\nvtc.gen_timing_status=0x%08x\nvtc.gen_hsize=0x%08x\nvtc.gen_vsize=0x%08x\n",
               rd(AP_VTC, VTC_GASIZE), rd(AP_VTC, VTC_GTSTAT), rd(AP_VTC, VTC_GHSIZE), rd(AP_VTC, VTC_GVSIZE));
        for (uint32_t o = 0x78; o <= 0x84; o += 4) printf("vtc.gen_0x%03x=0x%08x\n", o, rd(AP_VTC, o));
    } else {
        printf("vtc.skipped=VPHY_MMCM_NOT_LOCKED\n");
    }
    if (g_ap[AP_DMA].base) {
        printf("dma.mm2s_cr=0x%08x\ndma.mm2s_sr=0x%08x\ndma.mm2s_len=0x%08x\n",
               rd(AP_DMA, DMA_CR), rd(AP_DMA, DMA_SR), rd(AP_DMA, DMA_LEN));
    }
    return 0;
}

static int cmd_rd(const char *a) {
    uint64_t p = strtoull(a, NULL, 0);
    for (int i = 0; i < AP_COUNT; i++) {
        if (p >= g_ap[i].phys && p < g_ap[i].phys + AP_SPAN) {
            if (i == AP_VTC && !vtc_safe()) { fprintf(stderr, "VTC access refused: VPHY MMCM not locked\n"); return 3; }
            printf("0x%010llx=0x%08x\n", (unsigned long long)p, rd(i, (uint32_t)(p - g_ap[i].phys) & ~3u));
            return 0;
        }
    }
    fprintf(stderr, "address outside known apertures\n");
    return 2;
}

static int cmd_vtc_rate(int ms) {
    if (!vtc_safe()) { printf("vtc_rate.status=SKIPPED_VPHY_MMCM_NOT_LOCKED\n"); return 0; }
    static const uint32_t bits[] = { 1u << 12, 1u << 13, 1u << 16 };
    unsigned cnt[3] = {0, 0, 0};
    wr(AP_VTC, VTC_ISR, 0x00013000u);
    uint64_t t0 = now_ns(CLOCK_MONOTONIC), tend = t0 + (uint64_t)ms * 1000000ULL;
    while (now_ns(CLOCK_MONOTONIC) < tend && !g_stop) {
        uint32_t isr = rd(AP_VTC, VTC_ISR);
        uint32_t clr = 0;
        for (int b = 0; b < 3; b++) if (isr & bits[b]) { cnt[b]++; clr |= bits[b]; }
        if (clr) wr(AP_VTC, VTC_ISR, clr);
        usleep(200);
    }
    double sec = (double)(now_ns(CLOCK_MONOTONIC) - t0) / 1e9;
    for (int b = 0; b < 3; b++)
        printf("vtc_rate.isr_bit%u.events=%u\nvtc_rate.isr_bit%u.hz=%.3f\n",
               (unsigned)__builtin_ctz(bits[b]), cnt[b], (unsigned)__builtin_ctz(bits[b]), cnt[b] / sec);
    printf("vtc_rate.window_s=%.3f\n", sec);
    return 0;
}

/* A pid is "alive" if /proc/<pid>/stat exists and its state is not Z (zombie) or X (dead).
 * The watched player is a child of the shell, not of this process, so it lingers as a zombie
 * until the shell reaps it; kill(pid,0) would wrongly report it alive. */
static bool pid_alive(pid_t pid) {
    char p[64], buf[512];
    snprintf(p, sizeof p, "/proc/%d/stat", (int)pid);
    FILE *f = fopen(p, "r");
    if (!f) return false;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    char *rp = strrchr(buf, ')');
    if (!rp || rp[1] == 0 || rp[2] == 0) return false;
    char state = rp[2];
    return state != 'Z' && state != 'X';
}

/* GPIO ch1 source select, identical to what zcu102_hdmi_bringup --mode live/tpg writes
 * (DATA[2] = ext_src_sel, DATA[1:0] = TPG pattern). No clock/PHY re-initialisation. */
static int cmd_src(int argc, char **argv) {
    if (argc < 1) { fprintf(stderr, "src tpg|live [pattern]\n"); return 2; }
    uint32_t pat = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 0) & 3u : (rd(AP_GPIO, GPIO_DATA) & 3u);
    uint32_t v = pat | (!strcmp(argv[0], "live") ? 4u : 0u);
    wr(AP_GPIO, GPIO_TRI, 0x0);
    wr(AP_GPIO, GPIO_DATA, v);
    printf("gpio.ch1.write=0x%x\n", v);
    return 0;
}

/* ------------------------------------------------------------------ */
typedef struct {
    uint32_t g2, gstat, frames, cavlc, iqit, dbk, dpb, of, underrun, mbcyc, dmasr;
} snap_t;

static void take(snap_t *s, bool fast) {
    s->g2 = rd(AP_GPIO, GPIO_DATA2) & 0x7FF;
    s->frames = rd(AP_DIAG, DIAG_FRAMES);
    s->gstat = rd(AP_DIAG, DIAG_GSTAT);
    if (!fast) {
        s->cavlc = rd(AP_DIAG, DIAG_CAVLC_CNT);
        s->iqit = rd(AP_DIAG, DIAG_IQIT_CNT);
        s->dbk = rd(AP_DIAG, DIAG_DBK_CNT);
        s->dpb = rd(AP_DIAG, DIAG_DPB_CNT);
        s->of = rd(AP_DIAG, DIAG_OF_CNT);
        s->underrun = rd(AP_DIAG, DIAG_UNDERRUN);
        s->mbcyc = rd(AP_DIAG, DIAG_MBCYC);
        s->dmasr = rd(AP_DMA, DMA_SR);
    }
}

#define NBUCKET 12
static const double k_bucket_ms[NBUCKET] = { 1, 2, 5, 10, 14, 17, 20, 34, 50, 100, 500, 1e12 };

typedef struct {
    uint64_t rise[11], fall[11];
    uint64_t samples, rows, marks;
    uint64_t frame_events, frame_increments, frame_multi_jumps, frame_backwards;
    uint64_t gap_hist[NBUCKET];
    double   gap_min_ms, gap_max_ms, gap_sum_ms;
    uint64_t first_frame_ns, last_frame_ns;
    uint64_t unlocked_ns, unf_ns; /* time-weighted durations */
    uint64_t gstat_changes;
} stats_t;

static const char *k_bit_names[11] = {
    "link_ready", "tmds_cdc_ovf", "tmds_cdc_unf", "link_state0", "link_state1", "link_state2",
    "hpd", "si5324_lol", "vidout_locked", "vidout_ovf", "vidout_unf"
};

static void emit_row(FILE *o, const char *kind, uint64_t mono0, uint64_t mono, uint64_t real,
                     const snap_t *s, const char *extra) {
    fprintf(o, "%s,%.6f,%llu,0x%03x,%u,%u,%u,%u,%u,%u,%u,%u,%u,0x%02x,0x%08x,%u,%u,%u,%u,%s\n",
            kind, (double)(mono - mono0) / 1e9, (unsigned long long)real,
            s->g2, (s->g2 >> 8) & 1, (s->g2 >> 10) & 1, (s->g2 >> 9) & 1, s->g2 & 1,
            (s->g2 >> 1) & 1, (s->g2 >> 2) & 1, (s->g2 >> 6) & 1, (s->g2 >> 7) & 1,
            s->frames, s->gstat, s->dmasr, s->cavlc, s->dpb, s->of, s->mbcyc, extra ? extra : "");
}

static int cmd_sample(int argc, char **argv) {
    int dur_ms = 10000, tail_ms = 3000, hb_ms = 100;
    pid_t watch = 0;
    bool marks = false;
    const char *csv = NULL, *sum = NULL;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "-d") && i + 1 < argc) dur_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) csv = argv[++i];
        else if (!strcmp(argv[i], "-s") && i + 1 < argc) sum = argv[++i];
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) watch = (pid_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) tail_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-h") && i + 1 < argc) hb_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-m")) marks = true;
    }
    if (!g_ap[AP_GPIO].base || !g_ap[AP_DIAG].base) {
        fprintf(stderr, "sample: GPIO or DIAG aperture unmapped\n");
        return 3;
    }
    FILE *o = csv ? fopen(csv, "w") : stdout;
    FILE *so = sum ? fopen(sum, "w") : stderr;
    if (!o || !so) { perror("open output"); return 2; }
    setvbuf(o, NULL, _IOFBF, 1 << 20);
    fprintf(o, "kind,t_s,realtime_ns,gpio2,vid_locked,vid_unf,vid_ovf,link_ready,tmds_ovf_sticky,tmds_unf_sticky,"
               "hpd,si5324_lol,frames,gstat,dmasr,cavlc_cnt,dpb_cnt,outfmt_cnt,mb_cycles,note\n");

    int stdin_flags = fcntl(0, F_GETFL);
    if (marks && stdin_flags >= 0) fcntl(0, F_SETFL, stdin_flags | O_NONBLOCK);

    stats_t st;
    memset(&st, 0, sizeof st);
    st.gap_min_ms = 1e18;

    snap_t prev, cur;
    take(&prev, false);
    const snap_t first = prev;
    uint64_t mono0 = now_ns(CLOCK_MONOTONIC);
    uint64_t real0 = now_ns(CLOCK_REALTIME);
    emit_row(o, "START", mono0, mono0, real0, &prev, NULL);
    uint64_t last_frame_ns = mono0, last_hb = mono0, last_slow = mono0, last_t = mono0;
    uint64_t deadline = mono0 + (uint64_t)dur_ms * 1000000ULL;
    uint64_t pid_exit_ns = 0;
    uint32_t iter = 0;
    char linebuf[256];
    size_t linelen = 0;

    while (!g_stop) {
        bool slow = false;
        uint64_t t = now_ns(CLOCK_MONOTONIC);
        if (t - last_slow > 2000000ULL) { slow = true; last_slow = t; }
        take(&cur, !slow);
        if (!slow) {
            cur.cavlc = prev.cavlc; cur.iqit = prev.iqit; cur.dbk = prev.dbk; cur.dpb = prev.dpb;
            cur.of = prev.of; cur.underrun = prev.underrun; cur.mbcyc = prev.mbcyc; cur.dmasr = prev.dmasr;
        }
        st.samples++;
        uint64_t dt = t - last_t;
        if (!((prev.g2 >> 8) & 1)) st.unlocked_ns += dt;
        if ((prev.g2 >> 10) & 1) st.unf_ns += dt;
        last_t = t;

        uint32_t diff = cur.g2 ^ prev.g2;
        bool row = false;
        char note[96] = "";
        if (diff) {
            for (int b = 0; b < 11; b++) if (diff & (1u << b)) {
                if (cur.g2 & (1u << b)) st.rise[b]++; else st.fall[b]++;
            }
            snprintf(note, sizeof note, "gpio2_change_mask=0x%03x", diff);
            row = true;
        }
        if (cur.frames != prev.frames) {
            st.frame_events++;
            if (cur.frames > prev.frames) {
                uint32_t inc = cur.frames - prev.frames;
                st.frame_increments += inc;
                if (inc > 1) st.frame_multi_jumps++;
            } else {
                st.frame_backwards++;
            }
            if (st.first_frame_ns == 0) st.first_frame_ns = t;
            else {
                double g = (double)(t - last_frame_ns) / 1e6;
                if (g < st.gap_min_ms) st.gap_min_ms = g;
                if (g > st.gap_max_ms) st.gap_max_ms = g;
                st.gap_sum_ms += g;
                for (int k = 0; k < NBUCKET; k++) if (g < k_bucket_ms[k]) { st.gap_hist[k]++; break; }
            }
            st.last_frame_ns = t;
            last_frame_ns = t;
            row = true;
        }
        if (cur.gstat != prev.gstat) { st.gstat_changes++; row = true; }
        if (slow && (cur.cavlc != prev.cavlc || cur.dpb != prev.dpb || cur.of != prev.of ||
                     cur.iqit != prev.iqit || cur.dbk != prev.dbk || cur.dmasr != prev.dmasr)) row = true;

        if (row) {
            emit_row(o, diff ? "GPIO" : (cur.frames != prev.frames ? "FRAME" : "DIAG"), mono0, t,
                     now_ns(CLOCK_REALTIME), &cur, note);
            st.rows++;
        }
        if (t - last_hb > (uint64_t)hb_ms * 1000000ULL) {
            take(&cur, false);
            emit_row(o, "HB", mono0, t, now_ns(CLOCK_REALTIME), &cur, NULL);
            last_hb = t;
        }
        prev = cur;

        if ((++iter & 0x3FF) == 0) {
            if (marks) {
                char c;
                while (read(0, &c, 1) == 1) {
                    if (c == '\n') {
                        linebuf[linelen] = 0;
                        snap_t m; take(&m, false);
                        char nb[300];
                        snprintf(nb, sizeof nb, "MARK:%s", linelen ? linebuf : "g");
                        emit_row(o, "MARK", mono0, now_ns(CLOCK_MONOTONIC), now_ns(CLOCK_REALTIME), &m, nb);
                        fflush(o);
                        st.marks++;
                        linelen = 0;
                    } else if (linelen + 1 < sizeof linebuf && c != ',' && c != '\r') {
                        linebuf[linelen++] = c;
                    }
                }
            }
            if (watch > 0 && pid_exit_ns == 0 && (iter & 0x3FFF) == 0) {
                if (!pid_alive(watch)) {
                    pid_exit_ns = t;
                    snap_t m; take(&m, false);
                    emit_row(o, "PIDEXIT", mono0, t, now_ns(CLOCK_REALTIME), &m, "watched_pid_exited");
                }
            }
            if (pid_exit_ns && t - pid_exit_ns > (uint64_t)tail_ms * 1000000ULL) break;
            if (t > deadline) break;
        }
    }

    if (marks && stdin_flags >= 0) fcntl(0, F_SETFL, stdin_flags); /* restore: shell prompts must block again */
    snap_t last; take(&last, false);
    uint64_t tend = now_ns(CLOCK_MONOTONIC);
    emit_row(o, "END", mono0, tend, now_ns(CLOCK_REALTIME), &last, NULL);
    fflush(o);
    if (o != stdout) fclose(o);

    double win = (double)(tend - mono0) / 1e9;
    fprintf(so, "sample.window_s=%.3f\n", win);
    fprintf(so, "sample.samples=%llu\nsample.rate_hz=%.0f\nsample.rows=%llu\nsample.marks=%llu\n",
            (unsigned long long)st.samples, st.samples / (win > 0 ? win : 1), (unsigned long long)st.rows,
            (unsigned long long)st.marks);
    fprintf(so, "sample.stopped_by=%s\n", g_stop ? "signal" : (pid_exit_ns ? "pid_exit" : "duration"));
    for (int b = 0; b < 11; b++)
        fprintf(so, "gpio2.%s.start=%u\ngpio2.%s.end=%u\ngpio2.%s.rises=%llu\ngpio2.%s.falls=%llu\n",
                k_bit_names[b], (first.g2 >> b) & 1, k_bit_names[b], (last.g2 >> b) & 1,
                k_bit_names[b], (unsigned long long)st.rise[b], k_bit_names[b], (unsigned long long)st.fall[b]);
    fprintf(so, "vidout.unlocked_ms=%.3f\nvidout.unf_ms=%.3f\n", st.unlocked_ns / 1e6, st.unf_ns / 1e6);
    fprintf(so, "frames.start=%u\nframes.end=%u\nframes.delta=%u\n", first.frames, last.frames, last.frames - first.frames);
    fprintf(so, "frames.events=%llu\nframes.multi_jumps=%llu\nframes.backwards=%llu\n",
            (unsigned long long)st.frame_events, (unsigned long long)st.frame_multi_jumps,
            (unsigned long long)st.frame_backwards);
    if (st.frame_events > 1) {
        double span = (double)(st.last_frame_ns - st.first_frame_ns) / 1e9;
        fprintf(so, "frames.decode_span_s=%.4f\n", span);
        fprintf(so, "frames.decode_fps=%.3f\n", span > 0 ? (double)(st.frame_increments - 1) / span : 0.0);
        fprintf(so, "frames.gap_min_ms=%.3f\nframes.gap_max_ms=%.3f\nframes.gap_avg_ms=%.3f\n",
                st.gap_min_ms, st.gap_max_ms, st.gap_sum_ms / (double)(st.frame_events - 1));
        for (int k = 0; k < NBUCKET; k++)
            fprintf(so, "frames.gap_hist_lt_%gms=%llu\n", k_bucket_ms[k] > 1e9 ? 99999.0 : k_bucket_ms[k],
                    (unsigned long long)st.gap_hist[k]);
    }
    fprintf(so, "diag.gstat.start=0x%08x\ndiag.gstat.end=0x%08x\ndiag.gstat.changes=%llu\n",
            first.gstat, last.gstat, (unsigned long long)st.gstat_changes);
    fprintf(so, "diag.cavlc_count.delta=%u\ndiag.iqit_count.delta=%u\ndiag.deblock_count.delta=%u\n",
            last.cavlc - first.cavlc, last.iqit - first.iqit, last.dbk - first.dbk);
    fprintf(so, "diag.dpb_count.delta=%u\ndiag.outfmt_count.delta=%u\ndiag.underrun_repeat.delta=%u\n",
            last.dpb - first.dpb, last.of - first.of, last.underrun - first.underrun);
    fprintf(so, "diag.mb_cycles_last=%u\ndma.sr.end=0x%08x\n", last.mbcyc, last.dmasr);
    if (so != stderr) fclose(so);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s info|dump|rd <addr>|clear|softreset|vtc-rate <ms>|sample [opts]\n", argv[0]);
        return 2;
    }
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    map_all();
    const char *c = argv[1];
    if (!strcmp(c, "info")) return cmd_info();
    if (!strcmp(c, "dump")) return cmd_dump();
    if (!strcmp(c, "rd") && argc > 2) return cmd_rd(argv[2]);
    if (!strcmp(c, "clear")) {
        wr(AP_DIAG, DIAG_CTRL, 0x1);
        printf("diag.clear=done\n");
        return 0;
    }
    if (!strcmp(c, "softreset")) {
        wr(AP_DIAG, DIAG_CTRL, 0x2);
        printf("diag.softreset=done\n");
        return 0;
    }
    if (!strcmp(c, "vtc-rate")) return cmd_vtc_rate(argc > 2 ? atoi(argv[2]) : 2000);
    if (!strcmp(c, "src")) return cmd_src(argc - 2, argv + 2);
    if (!strcmp(c, "sample")) return cmd_sample(argc - 2, argv + 2);
    fprintf(stderr, "unknown command %s\n", c);
    return 2;
}
