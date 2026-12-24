/**
 * @file h264_player_hw.c
 * @brief Isolated Hardware Video Player & Diagnostic Application
 * Target: AMD Zynq UltraScale+ MPSoC ZCU102 (aarch64 Linux)
 *
 * NOTE: Links EXCLUSIVELY to hal_hw.o, h264_dma.o, and h264_diag.o (ZERO sim code).
 * Fixes Oct-5 ZCU102 failures:
 *   - Uses u-dma-buf sysfs discovery + explicit sync_for_device/sync_for_cpu
 *   - Removes any hardcoded 0x70000000 default (optional --phys-addr fallback only)
 *   - Strips non-VCL Annex-B NALs (SEI=6, AUD=9, Filler=12) by default (--raw bypasses)
 */

#define _GNU_SOURCE
#include "hal.h"
#include "zcu102_mmio.h"
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <inttypes.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define V5_DEFAULT_CORE_CLOCK_HZ 200000000.0
#define BD_GPIO_BASE_PHYS       0x00A0040000ULL
#define BD_GPIO_SPAN            0x10000ULL
#define GPIO_DATA2_OFFSET       0x008U

static volatile sig_atomic_t g_stop_requested = 0;

static void sigint_handler(int sig) {
    (void)sig;
    g_stop_requested = 1;
}

typedef struct {
    size_t nals_total;
    size_t nals_kept;
    size_t nals_stripped;
    size_t sei_stripped;
    size_t aud_stripped;
    size_t filler_stripped;
    size_t in_bytes;
    size_t out_bytes;
} nal_filter_stats_t;

static int find_next_start_code(const uint8_t *buf, size_t len, size_t from, size_t *sc_len) {
    for (size_t i = from; i + 2 < len; i++) {
        if (buf[i] == 0x00U && buf[i + 1] == 0x00U) {
            if (buf[i + 2] == 0x01U) { *sc_len = 3U; return (int)i; }
            if (i + 3 < len && buf[i + 2] == 0x00U && buf[i + 3] == 0x01U) { *sc_len = 4U; return (int)i; }
        }
    }
    return -1;
}

static size_t filter_annexb_stream(const uint8_t *in, size_t in_len,
                                   uint8_t *out, size_t out_cap,
                                   bool strip_non_vcl,
                                   nal_filter_stats_t *st) {
    memset(st, 0, sizeof(*st));
    st->in_bytes = in_len;

    if (!strip_non_vcl) {
        if (in_len > out_cap) return 0;
        mmio_safe_memcpy(out, in, in_len);
        st->out_bytes = in_len;
        return in_len;
    }

    size_t sc_len = 0;
    int pos = find_next_start_code(in, in_len, 0, &sc_len);
    if (pos < 0) {
        if (in_len > out_cap) return 0;
        mmio_safe_memcpy(out, in, in_len);
        st->out_bytes = in_len;
        return in_len;
    }

    size_t out_pos = 0;
    while (pos >= 0) {
        size_t next_sc_len = 0;
        int next_pos = find_next_start_code(in, in_len, (size_t)pos + sc_len, &next_sc_len);
        size_t end = (next_pos >= 0) ? (size_t)next_pos : in_len;
        size_t nal_size = end - (size_t)pos;
        uint8_t nal_hdr = ((size_t)pos + sc_len < end) ? in[(size_t)pos + sc_len] : 0U;
        uint8_t nal_type = nal_hdr & 0x1FU;
        st->nals_total++;

        bool drop = (nal_type == 6U || nal_type == 9U || nal_type == 12U);
        if (drop) {
            st->nals_stripped++;
            if (nal_type == 6U) st->sei_stripped++;
            else if (nal_type == 9U) st->aud_stripped++;
            else st->filler_stripped++;
        } else {
            if (out_pos + nal_size > out_cap) return 0;
            mmio_safe_memcpy(out + out_pos, in + pos, nal_size);
            out_pos += nal_size;
            st->nals_kept++;
        }
        pos = next_pos;
        sc_len = next_sc_len;
    }
    st->out_bytes = out_pos;
    return out_pos;
}

/* F12: Upfront multi-slice detection on Annex-B stream.
 * Hardware supports single-slice frames (first_mb_in_slice == 0). In Exp-Golomb
 * ue(v), first_mb_in_slice == 0 has leading bit 1 (byte[0] & 0x80 != 0). Any
 * VCL slice NAL (type 1 or 5) starting with MSB=0 has first_mb_in_slice > 0. */
static bool detect_multi_slice_annexb(const uint8_t *buf, size_t len,
                                      size_t *out_nal_offset, uint8_t *out_nal_type,
                                      uint8_t *out_first_byte) {
    size_t pos = 0;
    size_t sc_len = 0;
    while (pos < len) {
        size_t next_sc = 0;
        if (pos + 4U <= len && buf[pos] == 0x00U && buf[pos + 1U] == 0x00U &&
            buf[pos + 2U] == 0x00U && buf[pos + 3U] == 0x01U) {
            sc_len = 4U;
        } else if (pos + 3U <= len && buf[pos] == 0x00U && buf[pos + 1U] == 0x00U &&
                   buf[pos + 2U] == 0x01U) {
            sc_len = 3U;
        } else if (pos == 0U) {
            pos++;
            continue;
        } else {
            sc_len = 0U;
        }
        size_t nal_start = pos + sc_len;
        if (sc_len == 0U || nal_start >= len) break;

        size_t next_pos = len;
        for (size_t p = nal_start; p + 2U < len; p++) {
            if (buf[p] == 0x00U && buf[p + 1U] == 0x00U &&
                (buf[p + 2U] == 0x01U ||
                 (p + 3U < len && buf[p + 2U] == 0x00U && buf[p + 3U] == 0x01U))) {
                next_pos = p;
                break;
            }
        }
        (void)next_sc;
        uint8_t nal_type = buf[nal_start] & 0x1FU;
        size_t nal_size = next_pos - nal_start;
        if ((nal_type == 1U || nal_type == 5U) && nal_size >= 2U) {
            uint8_t b0 = buf[nal_start + 1U];
            if ((b0 & 0x80U) == 0U) {
                if (out_nal_offset) *out_nal_offset = nal_start;
                if (out_nal_type) *out_nal_type = nal_type;
                if (out_first_byte) *out_first_byte = b0;
                return true;
            }
        }
        pos = next_pos;
    }
    return false;
}

/* =====================================================================
 * Presentation pacing (per-frame DMA feed)
 * The decoder has no presentation clock: it decodes as fast as data arrives and the
 * display shows the newest completed frame at each 60 Hz vsync. Without pacing a
 * 24 fps clip plays at the decode rate (~42 fps on 1080p film content). The player
 * therefore releases the stream one access unit (frame) at a time at t0 + k/fps.
 * ===================================================================== */
typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t bitpos;
    bool overrun;
} bit_reader_t;

static uint32_t br_bits(bit_reader_t *br, unsigned n) {
    uint32_t v = 0;
    for (unsigned i = 0; i < n; i++) {
        size_t byte = br->bitpos >> 3;
        if (byte >= br->len) { br->overrun = true; return 0; }
        v = (v << 1) | ((br->buf[byte] >> (7U - (br->bitpos & 7U))) & 1U);
        br->bitpos++;
    }
    return v;
}

static uint32_t br_ue(bit_reader_t *br) {
    unsigned zeros = 0;
    while (br_bits(br, 1) == 0U) {
        if (br->overrun || ++zeros > 31U) { br->overrun = true; return 0; }
    }
    if (zeros == 0U) return 0;
    return ((1U << zeros) - 1U) + br_bits(br, zeros);
}

static int32_t br_se(bit_reader_t *br) {
    uint32_t k = br_ue(br);
    return (k & 1U) ? (int32_t)((k + 1U) / 2U) : -(int32_t)(k / 2U);
}

static void br_skip_scaling_list(bit_reader_t *br, int size) {
    int last = 8, next = 8;
    for (int j = 0; j < size && !br->overrun; j++) {
        if (next != 0) next = (last + br_se(br) + 256) % 256;
        last = (next == 0) ? last : next;
    }
}

/* Parse SPS (payload after the 1-byte NAL header) up to VUI timing_info.
 * Returns true and fills num_units_in_tick/time_scale when timing_info_present_flag == 1. */
static bool parse_sps_timing(const uint8_t *payload, size_t len, uint32_t *num_units_in_tick, uint32_t *time_scale) {
    uint8_t rbsp[512];
    size_t n = 0;
    for (size_t i = 0; i < len && n < sizeof(rbsp); i++) {   /* strip emulation-prevention bytes */
        if (i >= 2 && payload[i] == 0x03U && payload[i - 1] == 0x00U && payload[i - 2] == 0x00U) continue;
        rbsp[n++] = payload[i];
    }
    bit_reader_t br = { rbsp, n, 0, false };
    uint32_t profile_idc = br_bits(&br, 8);
    br_bits(&br, 16);                         /* constraint flags + level_idc */
    br_ue(&br);                               /* seq_parameter_set_id */
    if (profile_idc == 100 || profile_idc == 110 || profile_idc == 122 || profile_idc == 244 ||
        profile_idc == 44 || profile_idc == 83 || profile_idc == 86 || profile_idc == 118 ||
        profile_idc == 128 || profile_idc == 138 || profile_idc == 139 || profile_idc == 134 ||
        profile_idc == 135) {
        uint32_t chroma_format_idc = br_ue(&br);
        if (chroma_format_idc == 3U) br_bits(&br, 1);
        br_ue(&br); br_ue(&br);               /* bit depths */
        br_bits(&br, 1);                      /* qpprime_y_zero_transform_bypass */
        if (br_bits(&br, 1)) {                /* seq_scaling_matrix_present */
            int lists = (chroma_format_idc != 3U) ? 8 : 12;
            for (int i = 0; i < lists; i++)
                if (br_bits(&br, 1)) br_skip_scaling_list(&br, i < 6 ? 16 : 64);
        }
    }
    br_ue(&br);                               /* log2_max_frame_num_minus4 */
    uint32_t poc_type = br_ue(&br);
    if (poc_type == 0U) {
        br_ue(&br);
    } else if (poc_type == 1U) {
        br_bits(&br, 1); br_se(&br); br_se(&br);
        uint32_t cycle = br_ue(&br);
        for (uint32_t i = 0; i < cycle && i < 256U && !br.overrun; i++) br_se(&br);
    }
    br_ue(&br);                               /* max_num_ref_frames */
    br_bits(&br, 1);                          /* gaps_in_frame_num_allowed */
    br_ue(&br); br_ue(&br);                   /* pic width/height in mbs */
    if (!br_bits(&br, 1)) br_bits(&br, 1);    /* frame_mbs_only -> mb_adaptive_frame_field */
    br_bits(&br, 1);                          /* direct_8x8_inference */
    if (br_bits(&br, 1)) { br_ue(&br); br_ue(&br); br_ue(&br); br_ue(&br); }   /* frame cropping */
    if (!br_bits(&br, 1)) return false;       /* vui_parameters_present_flag */
    if (br_bits(&br, 1)) {                    /* aspect_ratio_info_present */
        if (br_bits(&br, 8) == 255U) br_bits(&br, 32);
    }
    if (br_bits(&br, 1)) br_bits(&br, 1);     /* overscan_info_present -> overscan_appropriate */
    if (br_bits(&br, 1)) {                    /* video_signal_type_present */
        br_bits(&br, 4);
        if (br_bits(&br, 1)) br_bits(&br, 24);
    }
    if (br_bits(&br, 1)) { br_ue(&br); br_ue(&br); }   /* chroma_loc_info_present */
    if (!br_bits(&br, 1)) return false;       /* timing_info_present_flag */
    uint32_t nu = br_bits(&br, 32);
    uint32_t ts = br_bits(&br, 32);
    if (br.overrun || nu == 0U || ts == 0U) return false;
    *num_units_in_tick = nu;
    *time_scale = ts;
    return true;
}

typedef struct {
    size_t *chunk_end;      /* chunk k = [chunk_end[k-1], chunk_end[k]) of the staged DMA buffer */
    size_t count;           /* number of access units (frames) */
    bool has_timing;
    uint32_t num_units_in_tick;
    uint32_t time_scale;
} au_plan_t;

/* Split the filtered Annex-B stream into one DMA chunk per access unit. A new AU starts at a
 * VCL NAL (single-slice streams only; multi-slice is rejected upfront), together with any
 * SPS/PPS NALs that directly precede it. Each chunk also carries the start code of the next
 * AU: the decoder only completes frame k once it sees the next NAL begin. */
static int build_au_plan(const uint8_t *buf, size_t filtered_len, size_t dma_len, au_plan_t *plan) {
    memset(plan, 0, sizeof(*plan));
    size_t cap = 1024, n_starts = 0;
    size_t *au_sc = (size_t *)malloc(cap * sizeof(size_t));
    size_t *au_sclen = (size_t *)malloc(cap * sizeof(size_t));
    if (!au_sc || !au_sclen) { free(au_sc); free(au_sclen); return -1; }

    size_t sc_len = 0;
    int pos = find_next_start_code(buf, filtered_len, 0, &sc_len);
    long pending_sc = -1;          /* first non-VCL NAL since the last VCL NAL */
    size_t pending_sclen = 0;
    while (pos >= 0) {
        size_t next_sc_len = 0;
        int next_pos = find_next_start_code(buf, filtered_len, (size_t)pos + sc_len, &next_sc_len);
        size_t hdr = (size_t)pos + sc_len;
        size_t end = (next_pos >= 0) ? (size_t)next_pos : filtered_len;
        uint8_t nal_type = (hdr < end) ? (buf[hdr] & 0x1FU) : 0U;
        if (nal_type == 7U && !plan->has_timing && end > hdr + 1U) {
            plan->has_timing = parse_sps_timing(buf + hdr + 1U, end - hdr - 1U,
                                                &plan->num_units_in_tick, &plan->time_scale);
        }
        if (nal_type == 1U || nal_type == 5U) {
            if (n_starts == cap) {
                cap *= 2;
                size_t *a = (size_t *)realloc(au_sc, cap * sizeof(size_t));
                size_t *b = (size_t *)realloc(au_sclen, cap * sizeof(size_t));
                if (!a || !b) { free(a ? a : au_sc); free(b ? b : au_sclen); return -1; }
                au_sc = a; au_sclen = b;
            }
            au_sc[n_starts]    = (pending_sc >= 0) ? (size_t)pending_sc : (size_t)pos;
            au_sclen[n_starts] = (pending_sc >= 0) ? pending_sclen : sc_len;
            n_starts++;
            pending_sc = -1;
        } else if (pending_sc < 0) {
            pending_sc = pos;
            pending_sclen = sc_len;
        }
        pos = next_pos;
        sc_len = next_sc_len;
    }
    if (n_starts == 0) { free(au_sc); free(au_sclen); return -1; }

    plan->chunk_end = (size_t *)malloc(n_starts * sizeof(size_t));
    if (!plan->chunk_end) { free(au_sc); free(au_sclen); return -1; }
    for (size_t k = 0; k + 1 < n_starts; k++) plan->chunk_end[k] = au_sc[k + 1] + au_sclen[k + 1];
    plan->chunk_end[n_starts - 1] = dma_len;     /* last AU + tail framing */
    plan->count = n_starts;
    free(au_sc);
    free(au_sclen);
    return 0;
}

static uint64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void sleep_until_ns(uint64_t t_ns) {
    struct timespec ts = { (time_t)(t_ns / 1000000000ULL), (long)(t_ns % 1000000000ULL) };
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR && !g_stop_requested) { }
}

static void print_usage(const char *prog) {
    printf("===============================================================================\n");
    printf(" H.264 Hardware Streaming Player & Diagnostic Monitor (ZCU102)\n");
    printf(" Backend: HARDWARE (ZCU102 MPSoC via u-dma-buf + generic-uio / /dev/mem)\n");
    printf("===============================================================================\n\n");
    printf("Usage:\n");
    printf("  %s -i <stream.264> [options]\n", prog);
    printf("  %s --diag\n\n", prog);
    printf("Options:\n");
    printf("  -i, --input <file>        Input Annex B H.264 bitstream file\n");
    printf("  -l, --loop <count>        Number of playback loops (default: 1, 0 = infinite)\n");
    printf("      --loop-gap-ms <ms>    Drain/settle gap between -l N loops (default: 500 ms)\n");
    printf("  -u, --udmabuf <dev>       u-dma-buf device name (default: h264buf if present, else udmabuf0)\n");
    printf("      --backend <mode>      MMIO backend: auto|uio|devmem (default: auto)\n");
    printf("      --phys-addr <hex>     Explicit contiguous DDR phys_addr fallback if u-dma-buf absent\n");
    printf("      --buf-size <bytes>    Buffer size for --phys-addr fallback (default: 4194304)\n");
    printf("      --strip-non-vcl       Strip SEI(6)/AUD(9)/Filler(12) Annex-B NALs (default: ON)\n");
    printf("      --raw                 Disable Annex-B non-VCL NAL stripping (send raw stream)\n");
    printf("      --dump-yuv <path>     Dump decoded 1080p YUV420p slot (requires --dpb-phys on PL-only BD)\n");
    printf("      --dpb-phys <hex>      Optional DDR physical address of DPB frame slot for --dump-yuv\n");
    printf("      --clk-mhz <MHz>       Core clock frequency in MHz for equiv FPS (default: 200.0)\n");
    printf("  -f, --fps-target <fps>    Present frames at <fps>, overriding the stream's SPS VUI timing\n");
    printf("                            (default: 0 = use VUI timing_info; unthrottled if the stream has none)\n");
    printf("      --no-pace             Feed the whole stream at once (decode as fast as possible; benchmarks)\n");
    printf("  -v, --verbose             Enable detailed telemetry logging\n");
    printf("  -D, --diag                Print hardware diagnostics (+v_axi4s_vid_out GPIO) and exit\n");
    printf("      --dry-run             Host dry-run mode (uses $U_DMABUF_SYSFS_ROOT & heap staging)\n");
    printf("      --strict-diag         Enforce all 5 global_status fault bits==0 (default on v4 RTL)\n");
    printf("      --v3-waiver           Waive legacy v3 iqit/deblock frame_num LSB alias on older bitstreams\n");
    printf("      --diag-base <addr>    Override Diagnostic regs physical base (default: 0x00A0010000)\n");
    printf("      --dma-base <addr>     Override AXI DMA MM2S physical base (default: 0x00A0020000)\n");
    printf("  -h, --help                Display this help screen\n\n");
}

static FILE *open_stream_file(const char *requested_path, char *resolved_path, size_t max_len) {
    if (!requested_path || requested_path[0] == '\0') return NULL;
    FILE *fp = fopen(requested_path, "rb");
    if (fp) {
        snprintf(resolved_path, max_len, "%s", requested_path);
        return fp;
    }
    const char *candidates[] = {
        "./streams/%s", "../test_streams/%s", "../../verif/tests/streams/%s", "./%s", NULL
    };
    const char *base = strrchr(requested_path, '/');
    base = base ? (base + 1) : requested_path;
    for (int i = 0; candidates[i] != NULL; i++) {
        char try_path[1024];
        snprintf(try_path, sizeof(try_path), candidates[i], base);
        fp = fopen(try_path, "rb");
        if (fp) {
            snprintf(resolved_path, max_len, "%s", try_path);
            return fp;
        }
    }
    return NULL;
}

static void print_gpio_video_status(bool dry_run, zcu102_mmio_backend_t mmio_backend) {
    uint32_t g2 = 0;
    if (dry_run) {
        g2 = (1U << 0) | (2U << 3) | (1U << 6) | (1U << 8);
        printf("[DIAG] v_axi4s_vid_out GPIO Ch2 (DRY-RUN backend=%s 0x%03X): locked=%u ovf=%u unf=%u link_ready=%u hpd=%u si5324_lol=%u\n",
               zcu102_mmio_backend_name(mmio_backend), g2, 1U, 0U, 0U, 1U, 1U, 0U);
        return;
    }
    zcu102_mmio_region_t reg_gpio;
    int shared_fd = -1;
    if (zcu102_mmio_map(&reg_gpio, "GPIO", BD_GPIO_BASE_PHYS, BD_GPIO_SPAN,
                        mmio_backend, &shared_fd, true) == 0) {
        volatile uint32_t *gp = (volatile uint32_t *)reg_gpio.virt;
        g2 = gp[GPIO_DATA2_OFFSET >> 2];
        printf("[DIAG] v_axi4s_vid_out GPIO Ch2 (via %s 0x%03X): locked=%u ovf=%u unf=%u link_ready=%u hpd=%u si5324_lol=%u\n",
               reg_gpio.source, g2 & 0x7FFU, (g2 >> 8) & 1U, (g2 >> 9) & 1U, (g2 >> 10) & 1U,
               g2 & 1U, (g2 >> 6) & 1U, (g2 >> 7) & 1U);
        zcu102_mmio_unmap(&reg_gpio);
    }
    if (shared_fd >= 0) close(shared_fd);
}

static int handle_dump_yuv(const char *path, uint64_t dpb_phys, bool dry_run) {
    const size_t y_sz = 1920U * 1080U;
    const size_t uv_sz = 960U * 540U;
    const size_t frame_sz = y_sz + 2U * uv_sz;
    if (!path || !path[0]) return 0;

    if (dry_run) {
        printf("[DUMP-YUV] DRY-RUN requested '%s' (dpb_phys=0x%010llX): %zu B NV12/I420 layout ready.\n",
               path, (unsigned long long)dpb_phys, frame_sz);
        return 0;
    }
    if (dpb_phys == 0ULL) {
        fprintf(stderr, "[DUMP-YUV] INFO: Skipping '%s' — on v5.0 BD (build_full_system_bd.tcl), PL DDR4 is PL-only\n"
                        "           (axi_smc_ddr4 has S_AXI_DEBLOCK/MC/DISP only, no PS master aperture).\n"
                        "           Pass --dpb-phys <hex> only on a BD that exposes PL DDR4 to PS.\n", path);
        return 0;
    }
    zcu102_mmio_region_t dpb_map;
    if (zcu102_mmio_map(&dpb_map, "DPB_SLOT", dpb_phys, 0x400000ULL,
                        ZCU102_MMIO_DEVMEM, NULL, true) != 0) {
        return -1;
    }
    FILE *out = fopen(path, "wb");
    if (!out) {
        perror("[DUMP-YUV] fopen");
        zcu102_mmio_unmap(&dpb_map);
        return -1;
    }
    const uint8_t *base = (const uint8_t *)(uintptr_t)dpb_map.virt;
    for (int y = 0; y < 1080; y++) fwrite(base + (size_t)y * 1920U, 1, 1920U, out);
    for (int y = 0; y < 540; y++)  fwrite(base + 0x1FE000ULL + (size_t)y * 960U, 1, 960U, out);
    for (int y = 0; y < 540; y++)  fwrite(base + 0x27D800ULL + (size_t)y * 960U, 1, 960U, out);
    fclose(out);
    zcu102_mmio_unmap(&dpb_map);
    printf("[DUMP-YUV] Wrote %zu bytes from 0x%010llX -> %s\n", frame_sz, (unsigned long long)dpb_phys, path);
    return 0;
}

static int dry_run_discover_udmabuf(const char *dev_name, uint64_t phys_fb, size_t size_fb,
                                    uint64_t *out_phys, size_t *out_size) {
    const char *root = getenv("U_DMABUF_SYSFS_ROOT");
    if (!root || !root[0]) root = "/sys/class/u-dma-buf";
    char p_path[320], s_path[320];
    snprintf(p_path, sizeof(p_path), "%s/%s/phys_addr", root, dev_name);
    snprintf(s_path, sizeof(s_path), "%s/%s/size", root, dev_name);
    FILE *pf = fopen(p_path, "r");
    FILE *sf = fopen(s_path, "r");
    if (pf && sf) {
        char pb[64] = {0}, sb[64] = {0};
        if (fgets(pb, sizeof(pb), pf) && fgets(sb, sizeof(sb), sf)) {
            *out_phys = strtoull(pb, NULL, 0);
            *out_size = (size_t)strtoull(sb, NULL, 0);
            fclose(pf);
            fclose(sf);
            return (*out_phys != 0 && *out_size != 0) ? 0 : -1;
        }
        fclose(pf);
        fclose(sf);
        return -1;
    }
    if (pf) fclose(pf);
    if (sf) fclose(sf);
    if (phys_fb != 0ULL) {
        *out_phys = phys_fb;
        *out_size = size_fb ? size_fb : (4U * 1024U * 1024U);
        return 0;
    }
    return -1;
}

static void dry_run_sync_sysfs(const char *dev_name, size_t offset, size_t size, int to_device) {
    const char *root = getenv("U_DMABUF_SYSFS_ROOT");
    if (!root || !root[0]) return;
    const char *names[4] = {"sync_offset", "sync_size", "sync_direction", to_device ? "sync_for_device" : "sync_for_cpu"};
    char vals[4][32];
    snprintf(vals[0], sizeof(vals[0]), "%zu", offset);
    snprintf(vals[1], sizeof(vals[1]), "%zu", size);
    snprintf(vals[2], sizeof(vals[2]), "%d", to_device ? 1 : 2);
    snprintf(vals[3], sizeof(vals[3]), "1");
    for (int i = 0; i < 4; i++) {
        char p[320];
        snprintf(p, sizeof(p), "%s/%s/%s", root, dev_name, names[i]);
        FILE *f = fopen(p, "w");
        if (f) { fputs(vals[i], f); fclose(f); }
    }
}

static void select_default_udmabuf(char *out, size_t out_sz, bool dry_run) {
    const char *sroot = getenv("U_DMABUF_SYSFS_ROOT");
    const char *droot = getenv("U_DMABUF_DEV_ROOT");
    char spath[320], dpath[320];
    if (!sroot || !sroot[0]) sroot = "/sys/class/u-dma-buf";
    if (!droot || !droot[0]) droot = "/dev";
    snprintf(spath, sizeof(spath), "%s/h264buf/phys_addr", sroot);
    snprintf(dpath, sizeof(dpath), "%s/h264buf", droot);
    if (access(spath, R_OK) == 0 && (dry_run || access(dpath, F_OK) == 0)) {
        snprintf(out, out_sz, "h264buf");
    } else {
        snprintf(out, out_sz, "udmabuf0");
    }
}

int main(int argc, char *argv[]) {
    char input_path[1024] = "";
    char udmabuf_dev[64] = "";
    bool udmabuf_explicit = false;
    char dump_yuv_path[512] = "";
    uint32_t loop_count = 1;
    uint32_t loop_gap_ms = 500U;
    double fps_target = 0.0;
    bool pace_enabled = true;
    double core_clk_hz = V5_DEFAULT_CORE_CLOCK_HZ;
    bool verbose = false;
    bool run_diag_mode = false;
    bool strip_non_vcl = true;
    bool dry_run = false;
    bool strict_diag = true;
    zcu102_mmio_backend_t mmio_backend = zcu102_mmio_env_backend(ZCU102_MMIO_AUTO);
    uint64_t phys_addr_override = 0ULL;
    size_t buf_size_override = 0;
    uint64_t dpb_phys_override = 0ULL;
    uintptr_t diag_phys_override = 0;
    uintptr_t dma_phys_override = 0;

    static const struct option long_options[] = {
        {"input",         required_argument, NULL, 'i'},
        {"loop",          required_argument, NULL, 'l'},
        {"udmabuf",       required_argument, NULL, 'u'},
        {"backend",       required_argument, NULL, 'b'},
        {"fps-target",    required_argument, NULL, 'f'},
        {"verbose",       no_argument,       NULL, 'v'},
        {"diag",          no_argument,       NULL, 'D'},
        {"strip-non-vcl", no_argument,       NULL, 1003},
        {"raw",           no_argument,       NULL, 1004},
        {"phys-addr",     required_argument, NULL, 1005},
        {"buf-size",      required_argument, NULL, 1006},
        {"dump-yuv",      required_argument, NULL, 1007},
        {"dpb-phys",      required_argument, NULL, 1008},
        {"dry-run",       no_argument,       NULL, 1009},
        {"strict-diag",   no_argument,       NULL, 1010},
        {"v3-waiver",     no_argument,       NULL, 1011},
        {"diag-base",     required_argument, NULL, 1001},
        {"dma-base",      required_argument, NULL, 1002},
        {"clk-mhz",       required_argument, NULL, 1012},
        {"loop-gap-ms",   required_argument, NULL, 1013},
        {"no-pace",       no_argument,       NULL, 1014},
        {"help",          no_argument,       NULL, 'h'},
        {NULL,            0,                 NULL, 0}
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "b:i:l:u:f:vDh", long_options, NULL)) != -1) {
        switch (opt) {
            case 'b':
                if (zcu102_mmio_parse_backend(optarg, &mmio_backend) != 0) {
                    fprintf(stderr, "Invalid --backend '%s' (expected auto|uio|devmem)\n", optarg);
                    return EXIT_FAILURE;
                }
                break;
            case 'i': snprintf(input_path, sizeof(input_path), "%s", optarg); break;
            case 'l': loop_count = (uint32_t)strtoul(optarg, NULL, 0); break;
            case 'u': snprintf(udmabuf_dev, sizeof(udmabuf_dev), "%s", optarg); udmabuf_explicit = true; break;
            case 'f': fps_target = strtod(optarg, NULL); break;
            case 'v': verbose = true; break;
            case 'D': run_diag_mode = true; break;
            case 1001: diag_phys_override = (uintptr_t)strtoull(optarg, NULL, 0); break;
            case 1002: dma_phys_override  = (uintptr_t)strtoull(optarg, NULL, 0); break;
            case 1003: strip_non_vcl = true; break;
            case 1004: strip_non_vcl = false; break;
            case 1005: phys_addr_override = (uint64_t)strtoull(optarg, NULL, 0); break;
            case 1006: buf_size_override  = (size_t)strtoull(optarg, NULL, 0); break;
            case 1007: snprintf(dump_yuv_path, sizeof(dump_yuv_path), "%s", optarg); break;
            case 1008: dpb_phys_override  = (uint64_t)strtoull(optarg, NULL, 0); break;
            case 1009: dry_run = true; break;
            case 1010: strict_diag = true; break;
            case 1011: strict_diag = false; break;
            case 1012: {
                double mhz = strtod(optarg, NULL);
                if (mhz <= 0.0) {
                    fprintf(stderr, "Invalid --clk-mhz '%s' (must be > 0).\n", optarg);
                    return EXIT_FAILURE;
                }
                core_clk_hz = mhz * 1e6;
                break;
            }
            case 1013: loop_gap_ms = (uint32_t)strtoul(optarg, NULL, 0); break;
            case 1014: pace_enabled = false; break;
            case 'h': print_usage(argv[0]); return EXIT_SUCCESS;
            default:
                fprintf(stderr, "Try '%s --help' for usage instructions.\n", argv[0]);
                printf("RESULT: FAIL rung 0 CLI_ERROR\n");
                return EXIT_FAILURE;
        }
    }
    if (!udmabuf_explicit) {
        select_default_udmabuf(udmabuf_dev, sizeof(udmabuf_dev), dry_run);
    }

    if (run_diag_mode) {
        if (dry_run) {
            printf("[DRY-RUN] --diag: core_clk=%.0f Hz backend=%s dpb_fault=0(0) outfmt_fault=0(0)\n",
                   core_clk_hz, zcu102_mmio_backend_name(mmio_backend));
            print_gpio_video_status(true, mmio_backend);
            return EXIT_SUCCESS;
        }
        hal_diag_dump_system();
        hal_context_t dctx;
        int drc = hal_init_hw_backend(&dctx, udmabuf_dev, phys_addr_override, buf_size_override,
                                      zcu102_mmio_backend_name(mmio_backend));
        if (drc == HAL_SUCCESS) {
            if (diag_phys_override) dctx.diag_base_phys = diag_phys_override;
            if (dma_phys_override)  dctx.dma_base_phys  = dma_phys_override;
            hal_print_banner(&dctx);
            hal_diag_snapshot_t snap;
            if (hal_read_diag(&dctx, &snap) == HAL_SUCCESS) {
                hal_diag_dump_decoded_registers(&snap);
                double fps = (snap.mb_cycle_count_last > 0 && snap.mb_cycle_count_last != NOT_MEASURED)
                    ? (core_clk_hz / (H264_1080P_TOTAL_MBS * (double)snap.mb_cycle_count_last)) : 0.0;
                printf("[DIAG] Core (%.0f MHz): mb_cyc=%u equiv_fps=%.2f dpb_fault=%u(%u) outfmt_fault=%u(%u)\n",
                       core_clk_hz / 1e6, snap.mb_cycle_count_last, fps, snap.dpb_fault_code, snap.dpb_fault_count,
                       snap.outfmt_fault_code, snap.outfmt_fault_count);
            }
            hal_cleanup(&dctx);
        } else {
            fprintf(stderr, "NOTE: Hardware registers not accessible (hal_init_hw_backend code %d).\n", drc);
        }
        print_gpio_video_status(false, mmio_backend);
        return (drc == HAL_SUCCESS) ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    if (input_path[0] == '\0') {
        fprintf(stderr, "Error: Missing required input bitstream file (-i / --input).\n");
        printf("RESULT: FAIL rung 0 CLI_ERROR\n");
        return EXIT_FAILURE;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sigint_handler;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    char resolved_path[1024] = "";
    FILE *fp = open_stream_file(input_path, resolved_path, sizeof(resolved_path));
    if (!fp) {
        fprintf(stderr, "Error: Unable to open '%s': %s\n", input_path, strerror(errno));
        printf("RESULT: FAIL rung 0 FILE_NOT_FOUND\n");
        return EXIT_FAILURE;
    }

    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (file_size <= 0) {
        fprintf(stderr, "Error: Empty stream file (%ld B).\n", file_size);
        fclose(fp);
        return EXIT_FAILURE;
    }

    uint8_t *raw_buf = (uint8_t *)malloc((size_t)file_size);
    if (!raw_buf || fread(raw_buf, 1, (size_t)file_size, fp) != (size_t)file_size) {
        fprintf(stderr, "FATAL: Unable to read bitstream file.\n");
        free(raw_buf);
        fclose(fp);
        return EXIT_FAILURE;
    }
    fclose(fp);

    /* F12: Reject multi-slice streams upfront before touching DMA/PL */
    size_t ms_off = 0;
    uint8_t ms_type = 0, ms_b0 = 0;
    if (detect_multi_slice_annexb(raw_buf, (size_t)file_size, &ms_off, &ms_type, &ms_b0)) {
        fprintf(stderr,
                "FATAL: Multi-slice H.264 stream rejected upfront (NAL type %u at byte %zu, "
                "first_rbsp=0x%02X -> first_mb_in_slice != 0). Re-encode with slices=1.\n",
                ms_type, ms_off, ms_b0);
        printf("RESULT: FAIL rung 0 UNSUPPORTED_MULTI_SLICE\n");
        free(raw_buf);
        return EXIT_FAILURE;
    }

    if (dry_run) {
        uint64_t disc_phys = 0ULL;
        size_t disc_size = 0;
        if (dry_run_discover_udmabuf(udmabuf_dev, phys_addr_override, buf_size_override,
                                     &disc_phys, &disc_size) != 0) {
            fprintf(stderr, "FAIL: u-dma-buf sysfs discovery failed for '%s' and no --phys-addr fallback given.\n", udmabuf_dev);
            free(raw_buf);
            return EXIT_FAILURE;
        }
        uint8_t *stage = (uint8_t *)malloc(disc_size);
        nal_filter_stats_t st;
        size_t filtered_len = filter_annexb_stream(raw_buf, (size_t)file_size, stage,
                                                   disc_size - H264_DMA_TAIL_FRAMING_LEN,
                                                   strip_non_vcl, &st);
        if (filtered_len == 0) {
            fprintf(stderr, "FAIL: filtered stream overflow or invalid size.\n");
            free(stage);
            free(raw_buf);
            return EXIT_FAILURE;
        }
        size_t dma_len = 0;
        if (h264_dma_append_tail_framing(stage, filtered_len, disc_size, &dma_len) != 0) {
            free(stage);
            free(raw_buf);
            return EXIT_FAILURE;
        }
        dry_run_sync_sysfs(udmabuf_dev, 0, dma_len, 1);
        printf("[DRY-RUN] u-dma-buf=%s phys=0x%016llX size=%zu B (no 0x70000000 hardcode)\n",
               udmabuf_dev, (unsigned long long)disc_phys, disc_size);
        printf("[DRY-RUN] strip_non_vcl=%d nals_total=%zu nals_kept=%zu stripped=%zu (SEI=%zu AUD=%zu FILLER=%zu) in=%zu B filtered=%zu B +10B_tail=%zu B\n",
               strip_non_vcl ? 1 : 0, st.nals_total, st.nals_kept, st.nals_stripped,
               st.sei_stripped, st.aud_stripped, st.filler_stripped, st.in_bytes, st.out_bytes, dma_len);
        au_plan_t dplan;
        if (build_au_plan(stage, filtered_len, dma_len, &dplan) == 0) {
            double vui_fps = dplan.has_timing ? (double)dplan.time_scale / (2.0 * dplan.num_units_in_tick) : 0.0;
            double use_fps = !pace_enabled ? 0.0 : (fps_target > 0.0 ? fps_target : vui_fps);
            printf("[DRY-RUN] pacing: access_units=%zu vui_timing=%s (num_units_in_tick=%u time_scale=%u -> %.3f fps) "
                   "pace=%s%.3f fps first_chunk=%zu B last_chunk_end=%zu B\n",
                   dplan.count, dplan.has_timing ? "yes" : "no", dplan.num_units_in_tick, dplan.time_scale, vui_fps,
                   use_fps > 0.0 ? "" : "OFF ", use_fps, dplan.chunk_end[0], dplan.chunk_end[dplan.count - 1]);
            if (verbose) {
                size_t prev = 0;
                for (size_t k = 0; k < dplan.count && k < 8; k++) {
                    printf("[DRY-RUN]   chunk %zu: [%zu, %zu) %zu B, ends with %02X %02X %02X %02X\n", k, prev,
                           dplan.chunk_end[k], dplan.chunk_end[k] - prev,
                           stage[dplan.chunk_end[k] - 4], stage[dplan.chunk_end[k] - 3],
                           stage[dplan.chunk_end[k] - 2], stage[dplan.chunk_end[k] - 1]);
                    prev = dplan.chunk_end[k];
                }
            }
            free(dplan.chunk_end);
        }
        dry_run_sync_sysfs(udmabuf_dev, 0, dma_len, 0);
        if (dump_yuv_path[0]) handle_dump_yuv(dump_yuv_path, dpb_phys_override, true);
        print_gpio_video_status(true, mmio_backend);
        free(stage);
        free(raw_buf);
        return EXIT_SUCCESS;
    }

    hal_context_t ctx;
    int rc = hal_init_hw_backend(&ctx, udmabuf_dev, phys_addr_override, buf_size_override,
                                 zcu102_mmio_backend_name(mmio_backend));
    if (rc != HAL_SUCCESS) {
        fprintf(stderr, "FATAL: Failed to initialize Hardware HAL (code %d).\n", rc);
        printf("RESULT: FAIL rung 0 HAL_INIT_ERROR\n");
        free(raw_buf);
        return EXIT_FAILURE;
    }
    if (diag_phys_override) ctx.diag_base_phys = diag_phys_override;
    if (dma_phys_override)  ctx.dma_base_phys  = dma_phys_override;

    if ((size_t)file_size + H264_DMA_TAIL_FRAMING_LEN > ctx.buf_size) {
        fprintf(stderr, "[ERROR] Stream size (%ld B) + tail framing exceeds buffer (%zu B)!\n",
                file_size, ctx.buf_size);
        printf("RESULT: FAIL rung 0 STREAM_TOO_LARGE\n");
        hal_cleanup(&ctx);
        free(raw_buf);
        return EXIT_FAILURE;
    }

    hal_print_banner(&ctx);
    printf("Input Stream File : %s (%ld B, filter=%s)\n", resolved_path, file_size,
           strip_non_vcl ? "strip-non-vcl" : "raw");

    uint32_t magic = 0;
    rc = hal_probe_magic(&ctx, &magic);
    if (rc != HAL_SUCCESS) {
        fprintf(stderr, "FATAL: Hardware presence probe FAILED! Read 0x%08X, expected 0x%08X\n",
                magic, H264_MAGIC_PRESENCE);
        printf("RESULT: FAIL rung 1 MAGIC_PROBE_MISMATCH\n");
        hal_cleanup(&ctx);
        free(raw_buf);
        return EXIT_FAILURE;
    }
    printf("RESULT: PASS rung 1 (0x%08X)\n\n", magic);

    /* Stage the whole stream into the DMA buffer BEFORE resetting the decoder. The soft reset
     * clears the DPB display slot, so v_axi4s_vid_out unlocks until the first new frame is
     * decoded and the v5.2 HDMI mux falls back to TPG black timing. Copying a large file into
     * the uncached u-dma-buf takes seconds (~3.5 s for 29 MB); doing it first keeps that
     * fallback window to roughly one frame instead of the whole copy. The DMA engine is idle
     * here (the previous run completed), so writing the buffer before hal_dma_reset is safe. */
    nal_filter_stats_t nst;
    size_t filtered_len = filter_annexb_stream(raw_buf, (size_t)file_size,
                                               (uint8_t *)ctx.buf_virt_addr,
                                               ctx.buf_size - H264_DMA_TAIL_FRAMING_LEN,
                                               strip_non_vcl, &nst);
    if (strip_non_vcl || verbose) {
        printf("[NAL-FILTER] Kept %zu/%zu NALs, stripped %zu non-VCL (SEI=%zu AUD=%zu FILLER=%zu): %zu -> %zu B\n",
               nst.nals_kept, nst.nals_total, nst.nals_stripped,
               nst.sei_stripped, nst.aud_stripped, nst.filler_stripped, nst.in_bytes, nst.out_bytes);
    }
    if (filtered_len == 0) {
        hal_cleanup(&ctx);
        free(raw_buf);
        return EXIT_FAILURE;
    }

    size_t dma_transfer_len = 0;
    if (h264_dma_append_tail_framing(ctx.buf_virt_addr, filtered_len, ctx.buf_size, &dma_transfer_len) != 0) {
        printf("RESULT: FAIL rung 0 STREAM_TOO_LARGE\n");
        hal_cleanup(&ctx);
        free(raw_buf);
        return EXIT_FAILURE;
    }
    if (verbose) {
        printf("[STREAM] Staged %zu B + %u B tail = %zu B @ phys=0x%016llX\n",
               filtered_len, H264_TAIL_FRAMING_LEN, dma_transfer_len, (unsigned long long)ctx.buf_phys_addr);
    }

    /* Presentation pacing plan: one DMA chunk per access unit, released at t0 + k/fps. */
    au_plan_t plan = { NULL, 0, false, 0, 0 };
    double pace_fps = 0.0;
    if (pace_enabled && build_au_plan((const uint8_t *)ctx.buf_virt_addr, filtered_len, dma_transfer_len, &plan) == 0) {
        double vui_fps = plan.has_timing ? (double)plan.time_scale / (2.0 * plan.num_units_in_tick) : 0.0;
        pace_fps = (fps_target > 0.0) ? fps_target : vui_fps;
        if (pace_fps > 0.0 && pace_fps <= 240.0) {
            printf("[PACE] %.3f fps (%s) | %zu access units -> one DMA chunk per frame, period %.3f ms\n",
                   pace_fps, (fps_target > 0.0) ? "--fps-target" : "SPS VUI timing_info", plan.count,
                   1000.0 / pace_fps);
            if (plan.has_timing && verbose) {
                printf("[PACE] VUI num_units_in_tick=%u time_scale=%u -> %.3f fps\n",
                       plan.num_units_in_tick, plan.time_scale, vui_fps);
            }
        } else {
            printf("[PACE] OFF: stream has no VUI timing_info and no --fps-target given (decoding unthrottled)\n");
            pace_fps = 0.0;
        }
    } else if (!pace_enabled) {
        printf("[PACE] OFF (--no-pace): decoding unthrottled\n");
    }
    /* Decoder + DMA reset only now, immediately before the first chunk is sent. */
    hal_decoder_reset(&ctx);
    hal_clear_counters(&ctx);
    rc = hal_dma_reset(&ctx);
    if (rc != HAL_SUCCESS) {
        printf("RESULT: FAIL rung 2 DMA_INIT_TIMEOUT\n");
        free(plan.chunk_end);
        hal_cleanup(&ctx);
        free(raw_buf);
        return EXIT_FAILURE;
    }

    uint32_t pace_late_frames = 0;
    double pace_max_late_ms = 0.0;
    uint64_t pace_first_ns = 0, pace_last_ns = 0;
    size_t pace_frames_sent = 0;

    struct timespec start_time, end_time;
    clock_gettime(CLOCK_MONOTONIC, &start_time);
    uint64_t total_bytes_sent = 0;
    uint32_t current_loop = 0;
    uint32_t underrun_clears = 0;
    hal_diag_snapshot_t diag;

    while (!g_stop_requested) {
        current_loop++;
        hal_dma_buf_sync(&ctx, 0, dma_transfer_len, 1); /* DMA_TO_DEVICE cache flush */

        /* Chunk across AXI_DMA_MAX_TRANSFER_LEN (64 MiB - 1 B = 26-bit c_sg_length_width) at NAL boundaries */
        const size_t max_chunk = (size_t)(AXI_DMA_MAX_TRANSFER_LEN & ~0xFFFU);
        const uint8_t *staged = (const uint8_t *)ctx.buf_virt_addr;
        size_t sent_off = 0;
        rc = HAL_SUCCESS;
        if (pace_fps > 0.0) {
            /* Paced feed: chunk k is released at t0 + k * period. No DMA reset between chunks. */
            const uint64_t period_ns = (uint64_t)(1e9 / pace_fps + 0.5);
            const uint64_t t0 = mono_ns();
            if (current_loop == 1) pace_first_ns = t0;
            for (size_t k = 0; k < plan.count && !g_stop_requested; k++) {
                const uint64_t due = t0 + (uint64_t)k * period_ns;
                sleep_until_ns(due);
                const size_t chunk = plan.chunk_end[k] - sent_off;
                uint32_t dma_timeout_ms = (uint32_t)((chunk / (1024U * 1024U)) * 15000U + 30000U);
                rc = hal_dma_transfer(&ctx, ctx.buf_phys_addr + sent_off, chunk, dma_timeout_ms);
                if (rc != HAL_SUCCESS) break;
                sent_off = plan.chunk_end[k];
                pace_frames_sent++;
                const uint64_t done = mono_ns();
                pace_last_ns = done;
                /* late = the decoder could not accept frame k before frame k+1 was due */
                if (done > due + period_ns) {
                    double late_ms = (double)(done - due - period_ns) / 1e6;
                    pace_late_frames++;
                    if (late_ms > pace_max_late_ms) pace_max_late_ms = late_ms;
                }
                if (verbose && (k % 240U) == 0U) {
                    uint32_t fc = hal_reg_read(&ctx, H264_REG_FRAME_COUNTER);
                    printf("[PACE] t=%7.3fs sent AU %zu/%zu, decoded frames=%u\n",
                           (double)(done - pace_first_ns) / 1e9, k + 1, plan.count, fc);
                }
            }
        }
        while (rc == HAL_SUCCESS && pace_fps <= 0.0 && sent_off < dma_transfer_len) {
            size_t chunk = dma_transfer_len - sent_off;
            if (chunk > max_chunk) {
                size_t split = 0;
                for (size_t k = max_chunk; k > 4U; k--) {
                    size_t p = sent_off + k;
                    if (staged[p] == 0x01U && staged[p - 1U] == 0x00U && staged[p - 2U] == 0x00U) {
                        size_t sc = (p >= sent_off + 3U && staged[p - 3U] == 0x00U) ? (p - 3U) : (p - 2U);
                        if (sc > sent_off) { split = sc - sent_off; break; }
                    }
                }
                if (split == 0U) {
                    fprintf(stderr, "[ERROR] Single NAL exceeds AXI DMA 64 MiB-1 B limit (%zu B).\n",
                            (size_t)AXI_DMA_MAX_TRANSFER_LEN);
                    rc = HAL_ERR_INVALID_PARAM;
                    break;
                }
                chunk = split;
            }
            uint32_t dma_timeout_ms = (uint32_t)((chunk / (1024U * 1024U)) * 15000U + 30000U);
            rc = hal_dma_transfer(&ctx, ctx.buf_phys_addr + sent_off, chunk, dma_timeout_ms);
            if (rc != HAL_SUCCESS) break;
            sent_off += chunk;
        }
        hal_dma_buf_sync(&ctx, 0, dma_transfer_len, 0);
        if (rc != HAL_SUCCESS) {
            printf("RESULT: FAIL rung 2 DMA_TRANSFER_ERROR\n");
            hal_cleanup(&ctx);
            free(raw_buf);
            return EXIT_FAILURE;
        }
        if (current_loop == 1) printf("RESULT: PASS rung 2 DMA_TRANSFER_DONE\n\n");
        total_bytes_sent += dma_transfer_len;

        hal_read_diag(&ctx, &diag);
        if ((diag.global_status & H264_STATUS_UNDERRUN_MASK) == H264_STATUS_UNDERRUN_MASK) {
            hal_clear_counters(&ctx);
            underrun_clears++;
            hal_read_diag(&ctx, &diag);
        }
        double inst_fps = (diag.mb_cycle_count_last > 0 && diag.mb_cycle_count_last != NOT_MEASURED) ?
            (core_clk_hz / (H264_1080P_TOTAL_MBS * (double)diag.mb_cycle_count_last)) : 0.0;
        printf("[STREAM] Loop %u: %zu B | Frames=%3u | Status=0x%02X | LastMB=%u cyc (%.1f FPS @ %.0fMHz)\n",
               current_loop, dma_transfer_len, diag.frame_counter, diag.global_status,
               diag.mb_cycle_count_last, inst_fps, core_clk_hz / 1e6);

        if (loop_count > 0 && current_loop >= loop_count) break;
        /* F13: Drain/settle gap between -l N runs + poll QUIESCE_BUSY (bit 6) == 0 */
        uint32_t effective_gap_ms = (loop_gap_ms < 500U) ? 500U : loop_gap_ms;
        if (effective_gap_ms > 0U) {
            usleep((useconds_t)effective_gap_ms * 1000U);
        }
        for (int q = 0; q < 500; q++) {
            uint32_t gs = hal_reg_read(&ctx, H264_REG_GLOBAL_STATUS);
            if ((gs & H264_STATUS_QUIESCE_BUSY_MASK) == 0U) break;
            usleep(100);
        }
        hal_dma_reset(&ctx);
    }

    usleep(50000);
    clock_gettime(CLOCK_MONOTONIC, &end_time);
    hal_read_diag(&ctx, &diag);
    hal_print_diag(&diag);
    print_gpio_video_status(false, mmio_backend);
    if (dump_yuv_path[0]) handle_dump_yuv(dump_yuv_path, dpb_phys_override, false);

    double elapsed_sec = (double)(end_time.tv_sec - start_time.tv_sec) +
                         (double)(end_time.tv_nsec - start_time.tv_nsec) / 1e9;
    printf("[SUMMARY] Sent=%" PRIu64 " B Wall=%.3fs Frames=%u UnderrunClears=%u\n",
           total_bytes_sent, elapsed_sec, diag.frame_counter, underrun_clears);
    if (pace_fps > 0.0 && pace_frames_sent > 1U) {
        double span = (double)(pace_last_ns - pace_first_ns) / 1e9;
        printf("[PACE] target=%.3f fps achieved=%.3f fps over %zu frames (%.3f s) | late frames=%u (max %.1f ms)\n",
               pace_fps, (double)(pace_frames_sent - 1U) / span, pace_frames_sent, span,
               pace_late_frames, pace_max_late_ms);
    }
    free(plan.chunk_end);

    const uint32_t v3_fatal_mask =
        (H264_STATUS_CAVLC_FAULT_MASK | H264_STATUS_DPB_FAULT_MASK |
         H264_STATUS_OUTFMT_FAULT_MASK | H264_STATUS_WDOG_FAULT_MASK);
    bool pass_frames = (diag.frame_counter > 0);
    uint32_t fault_mask = strict_diag ? H264_STATUS_ALL_FAULTS_V52_MASK : v3_fatal_mask;
    bool pass_status = ((diag.global_status & fault_mask) == 0);
    if ((diag.global_status & H264_STATUS_WDOG_FAULT_MASK) != 0U || diag.cavlc_fault_code == 0xFU) {
        fprintf(stderr,
                "[FAULT] Frame-barrier watchdog tripped (global_status=0x%08X, cavlc_fault=%u: %s)\n",
                diag.global_status, diag.cavlc_fault_code, hal_cavlc_fault_name(diag.cavlc_fault_code));
    }
    if (!strict_diag && (diag.global_status & v3_fatal_mask) == 0 &&
        (diag.global_status & (H264_STATUS_IQIT_FAULT_MASK | H264_STATUS_DEBLOCK_FAULT_MASK)) != 0 &&
        diag.frame_counter > 1U) {
        printf("[DIAG-NOTE] global_status bits [2:1] (iqit=%u(%u), deblock=%u(%u)) reflect v3 RTL fault-bus LSB slicing (frame_num[2:0]) on multi-frame streams and are non-fatal when cavlc=0 && dpb=0 && outfmt=0.\n",
               diag.iqit_fault_code, diag.iqit_fault_count, diag.deblock_fault_code, diag.deblock_fault_count);
    }
    printf("RESULT: %s rung 3\n", (pass_frames && pass_status) ? "PASS" : "FAIL");
    hal_cleanup(&ctx);
    free(raw_buf);
    return (pass_frames && pass_status) ? EXIT_SUCCESS : EXIT_FAILURE;
}
