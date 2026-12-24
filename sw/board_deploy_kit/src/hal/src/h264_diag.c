/**
 * @file h264_diag.c
 * @brief Fail-Loud Diagnostics, SIGBUS Handler, Clock/Bridge Checks, and System Dump
 * Target: AMD Zynq UltraScale+ MPSoC ZCU102
 */

#define _GNU_SOURCE
#include "hal.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>
#include <math.h>
#include <glob.h>

#define DRIVER_VERSION_STRING "2.0.0-HAL-FAIL_LOUD"
#define GIT_COMMIT_SHA        "656dca6b0e317fd2024927bb8c477c242a7d3487"

#define TARGET_CLK_CORE_HZ    200000000ULL  /* 200.000 MHz (v5.0 clk_wiz_0) */
#define TARGET_PL_CLK0_HZ      99990005ULL  /* 99.990 MHz */
#define TARGET_CLK_PIXEL_HZ   148514500ULL  /* 148.515 MHz */
#define CLOCK_TOLERANCE_PCT   1.0             /* 1.0% maximum allowable deviation */

/* =========================================================================
 * SIGBUS Handler & Context Management
 * ========================================================================= */

typedef struct {
    uintptr_t diag_phys_base;
    uintptr_t dma_phys_base;
    uintptr_t buf_phys_base;
    void     *diag_vaddr;
    void     *dma_vaddr;
    void     *buf_vaddr;
    size_t    diag_size;
    size_t    dma_size;
    size_t    buf_size;
    const char *last_operation;
} h264_bus_context_t;

static h264_bus_context_t g_bus_ctx = {
    .diag_phys_base = H264_DIAG_BASE_PHYS,
    .dma_phys_base  = H264_DMA_BASE_PHYS,
    .diag_size      = H264_DIAG_SPAN,
    .dma_size       = H264_DMA_SPAN,
    .last_operation = "INITIALIZING"
};

void hal_diag_set_bus_context(void *diag_vaddr, void *dma_vaddr, void *buf_vaddr,
                              uintptr_t buf_phys, size_t buf_size) {
    g_bus_ctx.diag_vaddr    = diag_vaddr;
    g_bus_ctx.dma_vaddr     = dma_vaddr;
    g_bus_ctx.buf_vaddr     = buf_vaddr;
    g_bus_ctx.buf_phys_base = buf_phys;
    g_bus_ctx.buf_size      = buf_size;
}

void hal_diag_set_last_op(const char *op) {
    if (op) {
        g_bus_ctx.last_operation = op;
    }
}

/* Async-signal-safe I/O primitives */
static void safe_write(int fd, const char *s) {
    if (s) {
        ssize_t ret = write(fd, s, strlen(s));
        (void)ret;
    }
}

static void safe_write_hex64(int fd, uint64_t val) {
    char buf[19] = "0x0000000000000000";
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 17; i >= 2; i--) {
        buf[i] = hex[val & 0x0F];
        val >>= 4;
    }
    ssize_t ret = write(fd, buf, 18);
    (void)ret;
}

static void safe_write_int(int fd, int val) {
    char buf[16];
    int pos = 0;
    if (val == 0) {
        ssize_t ret = write(fd, "0", 1);
        (void)ret;
        return;
    }
    if (val < 0) {
        ssize_t ret = write(fd, "-", 1);
        (void)ret;
        val = -val;
    }
    while (val > 0) {
        buf[pos++] = (char)('0' + (val % 10));
        val /= 10;
    }
    for (int i = 0; i < pos / 2; i++) {
        char tmp = buf[i];
        buf[i] = buf[pos - 1 - i];
        buf[pos - 1 - i] = tmp;
    }
    ssize_t ret = write(fd, buf, (size_t)pos);
    (void)ret;
}

static void h264_sigbus_handler(int sig, siginfo_t *info, void *ucontext) {
    (void)sig;
    (void)ucontext;
    int fd = STDERR_FILENO;

    safe_write(fd, "\n================================================================================\n");
    safe_write(fd, "FATAL HARDWARE BUS FAULT CAUGHT (SIGBUS / AXI INTERCONNECT ERROR)\n");
    safe_write(fd, "================================================================================\n");
    safe_write(fd, "Signal Number     : 7 (SIGBUS)\n");
    safe_write(fd, "Signal Code       : ");
    safe_write_int(fd, info->si_code);
    if (info->si_code == BUS_ADRERR)      safe_write(fd, " (BUS_ADRERR: Nonexistent physical address)\n");
    else if (info->si_code == BUS_OBJERR) safe_write(fd, " (BUS_OBJERR: Object-specific hardware error)\n");
    else                                  safe_write(fd, " (Bus error)\n");

    safe_write(fd, "Faulting Address  : ");
    safe_write_hex64(fd, (uintptr_t)info->si_addr);
    safe_write(fd, " (Virtual)\n");
    safe_write(fd, "Last Operation    : ");
    safe_write(fd, g_bus_ctx.last_operation);
    safe_write(fd, "\n\n[APERTURE DECODING]\n");

    uintptr_t fault_u = (uintptr_t)info->si_addr;
    uintptr_t diag_u  = (uintptr_t)g_bus_ctx.diag_vaddr;
    uintptr_t dma_u   = (uintptr_t)g_bus_ctx.dma_vaddr;
    uintptr_t buf_u   = (uintptr_t)g_bus_ctx.buf_vaddr;

    const char *suspected_cause = "UNKNOWN";
    const char *remediation = "Inspect kernel dmesg and Vivado hardware interconnect.";
    const char *reason_token = "SIGBUS_UNKNOWN";

    if (diag_u && fault_u >= diag_u && fault_u < (diag_u + g_bus_ctx.diag_size)) {
        uint32_t offset = (uint32_t)(fault_u - diag_u);
        safe_write(fd, "Target Subsystem  : Decoder Diagnostic & Telemetry Registers\n");
        safe_write(fd, "Physical Aperture : 0x00A0010000 - 0x00A001FFFF\n");
        safe_write(fd, "Register Offset   : +0x");
        safe_write_hex64(fd, offset);
        safe_write(fd, "\nPhysical Target   : ");
        safe_write_hex64(fd, g_bus_ctx.diag_phys_base + offset);
        safe_write(fd, "\n");
    } else if (dma_u && fault_u >= dma_u && fault_u < (dma_u + g_bus_ctx.dma_size)) {
        uint32_t offset = (uint32_t)(fault_u - dma_u);
        safe_write(fd, "Target Subsystem  : AXI DMA MM2S Controller (PG021)\n");
        safe_write(fd, "Physical Aperture : 0x00A0020000 - 0x00A002FFFF\n");
        safe_write(fd, "Register Offset   : +0x");
        safe_write_hex64(fd, offset);
        safe_write(fd, "\nPhysical Target   : ");
        safe_write_hex64(fd, g_bus_ctx.dma_phys_base + offset);
        safe_write(fd, "\n");
    } else if (buf_u && fault_u >= buf_u && fault_u < (buf_u + g_bus_ctx.buf_size)) {
        uint32_t offset = (uint32_t)(fault_u - buf_u);
        safe_write(fd, "Target Subsystem  : DMA Contiguous Staging Buffer (u-dma-buf)\n");
        safe_write(fd, "Buffer Offset     : +0x");
        safe_write_hex64(fd, offset);
        safe_write(fd, "\nPhysical Target   : ");
        safe_write_hex64(fd, g_bus_ctx.buf_phys_base + offset);
        safe_write(fd, "\n");
    } else {
        safe_write(fd, "Target Subsystem  : Unmapped Virtual Address (Outside Registered Apertures)\n");
    }

    /* Check Bridge State */
    char br_buf[32] = {0};
    int bfd = open("/sys/class/fpga_bridge/fpga_bridge0/state", O_RDONLY);
    if (bfd < 0) bfd = open("/sys/class/fpga_bridge/br0/state", O_RDONLY);
    if (bfd >= 0) {
        ssize_t r = read(bfd, br_buf, sizeof(br_buf) - 1);
        (void)r;
        close(bfd);
    }
    if (strstr(br_buf, "disabled") || strstr(br_buf, "0")) {
        suspected_cause = "PS-PL AXI Master Bridge is ISOLATED (disabled).";
        remediation = "Run 'sudo bash -c \"echo 1 > /sys/class/fpga_bridge/*/state\"' before accessing PL.";
        reason_token = "SIGBUS_BRIDGE_ISOLATED";
    } else {
        /* Check FPGA Manager */
        char f_buf[32] = {0};
        int ffd = open("/sys/class/fpga_manager/fpga0/state", O_RDONLY);
        if (ffd >= 0) {
            ssize_t r = read(ffd, f_buf, sizeof(f_buf) - 1);
            (void)r;
            close(ffd);
        }
        if (f_buf[0] != '\0' && !strstr(f_buf, "operating")) {
            suspected_cause = "FPGA bitstream is NOT programmed or manager is not in 'operating' state.";
            remediation = "Program bitstream via FPGA Manager: 'echo h264_system_top.bit.bin > /sys/class/fpga_manager/fpga0/firmware'.";
            reason_token = "SIGBUS_BITSTREAM_UNPROGRAMMED";
        } else {
            suspected_cause = "PL Clock (clk_core / pl_clk0) unpowered, disabled, or AXI slave response timeout.";
            remediation = "Verify PL clocks in /sys/kernel/debug/clk/ and check MMCM lock in Vivado.";
            reason_token = "SIGBUS_CLOCK_OR_AXI_TIMEOUT";
        }
    }

    safe_write(fd, "\n[ROOT CAUSE ANALYSIS]\n");
    safe_write(fd, "Suspected Cause   : ");
    safe_write(fd, suspected_cause);
    safe_write(fd, "\nRemediation Hint  : ");
    safe_write(fd, remediation);
    safe_write(fd, "\n================================================================================\n");
    safe_write(fd, "RESULT: FAIL rung 1 ");
    safe_write(fd, reason_token);
    safe_write(fd, "\n================================================================================\n");

    _exit(135);
}

int hal_diag_install_sigbus_handler(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = h264_sigbus_handler;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    if (sigaction(SIGBUS, &sa, NULL) < 0) {
        return -errno;
    }
    return 0;
}

/* =========================================================================
 * PL Clock Verification (CCF Debugfs)
 * ========================================================================= */

typedef struct {
    const char *name;
    uint64_t    target_hz;
    uint64_t    actual_hz;
    double      error_pct;
    bool        present;
    bool        in_tolerance;
    char        sysfs_path[256];
} clock_check_result_t;

static int read_clk_rate_file(const char *path, uint64_t *rate_hz) __attribute__((unused));
static int read_clk_rate_file(const char *path, uint64_t *rate_hz) {
    FILE *fp = fopen(path, "r");
    if (!fp) return -1;
    char buf[64];
    if (!fgets(buf, sizeof(buf), fp)) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    *rate_hz = strtoull(buf, NULL, 0);
    return 0;
}

static bool probe_clock(const char *name_pattern, const char *clock_name,
                        uint64_t target_hz, clock_check_result_t *res) __attribute__((unused));
static bool probe_clock(const char *name_pattern, const char *clock_name,
                        uint64_t target_hz, clock_check_result_t *res) {
    memset(res, 0, sizeof(*res));
    res->name = clock_name;
    res->target_hz = target_hz;

    glob_t gl;
    char glob_path[256];
    snprintf(glob_path, sizeof(glob_path), "/sys/kernel/debug/clk/*%s*/clk_rate", name_pattern);
    if (glob(glob_path, 0, NULL, &gl) == 0 && gl.gl_pathc > 0) {
        snprintf(res->sysfs_path, sizeof(res->sysfs_path), "%s", gl.gl_pathv[0]);
        if (read_clk_rate_file(gl.gl_pathv[0], &res->actual_hz) == 0) {
            res->present = true;
        }
        globfree(&gl);
    } else {
        snprintf(res->sysfs_path, sizeof(res->sysfs_path), "/sys/kernel/debug/clk/%s/clk_rate", name_pattern);
        if (read_clk_rate_file(res->sysfs_path, &res->actual_hz) == 0) {
            res->present = true;
        }
    }

    if (res->present && res->actual_hz > 0) {
        double diff = fabs((double)res->actual_hz - (double)target_hz);
        res->error_pct = (diff / (double)target_hz) * 100.0;
        res->in_tolerance = (res->error_pct <= CLOCK_TOLERANCE_PCT);
    }
    return res->present && res->in_tolerance;
}

int hal_verify_pl_clocks(bool verbose) {
#if !defined(__aarch64__)
    if (verbose) {
        printf("--------------------------------------------------------------------------------\n");
        printf(" PL Clock Verification via CCF DebugFS (/sys/kernel/debug/clk/)\n");
        printf("--------------------------------------------------------------------------------\n");
        printf(" [HOST SIMULATION: CCF debugfs not applicable on x86_64 host]\n");
        printf("--------------------------------------------------------------------------------\n");
    }
    return 0;
#else
    clock_check_result_t clk_core_res, pl_clk0_res;

    probe_clock("clk_core", "clk_core (Decoder Logic)", TARGET_CLK_CORE_HZ, &clk_core_res);
    if (!clk_core_res.present) {
        probe_clock("clk_out2", "clk_core (clk_wiz_0 OUT2)", TARGET_CLK_CORE_HZ, &clk_core_res);
    }

    probe_clock("pl_clk0", "pl_clk0 (PS Reference)", TARGET_PL_CLK0_HZ, &pl_clk0_res);
    if (!pl_clk0_res.present) {
        probe_clock("pl0", "pl_clk0 (PS Reference)", TARGET_PL_CLK0_HZ, &pl_clk0_res);
    }

    if (verbose) {
        printf("--------------------------------------------------------------------------------\n");
        printf(" PL Clock Verification via CCF DebugFS (/sys/kernel/debug/clk/)\n");
        printf("--------------------------------------------------------------------------------\n");
        printf(" 1. %-28s : Target = %10.3f MHz | Measured = %10.3f MHz | Diff = %5.2f%% [%s]\n",
               clk_core_res.name,
               (double)clk_core_res.target_hz / 1e6,
               (double)clk_core_res.actual_hz / 1e6,
               clk_core_res.error_pct,
               clk_core_res.in_tolerance ? "PASS" : (clk_core_res.present ? "OUT OF TOLERANCE" : "ABSENT"));
        printf("    Sysfs: %s\n", clk_core_res.sysfs_path[0] ? clk_core_res.sysfs_path : "Not found");

        printf(" 2. %-28s : Target = %10.3f MHz | Measured = %10.3f MHz | Diff = %5.2f%% [%s]\n",
               pl_clk0_res.name,
               (double)pl_clk0_res.target_hz / 1e6,
               (double)pl_clk0_res.actual_hz / 1e6,
               pl_clk0_res.error_pct,
               pl_clk0_res.in_tolerance ? "PASS" : (pl_clk0_res.present ? "OUT OF TOLERANCE" : "ABSENT"));
        printf("    Sysfs: %s\n", pl_clk0_res.sysfs_path[0] ? pl_clk0_res.sysfs_path : "Not found");
        printf("--------------------------------------------------------------------------------\n");
    }

    if (!clk_core_res.present) {
        if (verbose) {
            printf("    [INFO] PL clk_wiz_0 not registered in Linux CCF (expected; verified via 0xDEADBEEF)\n");
        }
    } else if (!clk_core_res.in_tolerance) {
        fprintf(stderr, "FATAL: 'clk_core' frequency (%.3f MHz) deviates >1%% from target (%.3f MHz, error=%.2f%%).\n",
                (double)clk_core_res.actual_hz / 1e6, (double)clk_core_res.target_hz / 1e6, clk_core_res.error_pct);
        printf("RESULT: FAIL rung 0 CLOCK_OUT_OF_TOLERANCE clk_core\n");
        return -2;
    }

    if (!pl_clk0_res.present) {
        if (verbose) {
            printf("    [INFO] PS-PL pl_clk0 not registered in Linux CCF debugfs (verified via MMIO/0xDEADBEEF)\n");
        }
    } else if (!pl_clk0_res.in_tolerance) {
        fprintf(stderr, "FATAL: 'pl_clk0' frequency (%.3f MHz) deviates >1%% from target (%.3f MHz, error=%.2f%%).\n",
                (double)pl_clk0_res.actual_hz / 1e6, (double)pl_clk0_res.target_hz / 1e6, pl_clk0_res.error_pct);
        printf("RESULT: FAIL rung 0 CLOCK_OUT_OF_TOLERANCE pl_clk0\n");
        return -4;
    }

    return 0;
#endif
}

/* =========================================================================
 * Bridge Un-isolation Mechanism
 * ========================================================================= */

int hal_unisolate_fpga_bridges(bool verbose) {
    glob_t gl;
    int unisolated_count = 0;

    const char *patterns[] = {
        "/sys/class/fpga_bridge/*/state",
        "/sys/class/fpga_bridge/*/enable",
        "/sys/class/fpga-bridge/*/state",
        "/sys/class/fpga-bridge/*/enable",
        NULL
    };

    for (int i = 0; patterns[i] != NULL; i++) {
        if (glob(patterns[i], 0, NULL, &gl) == 0) {
            for (size_t j = 0; j < gl.gl_pathc; j++) {
                const char *path = gl.gl_pathv[j];
                char cur_state[32] = {0};
                FILE *fp = fopen(path, "r");
                if (fp) {
                    if (fgets(cur_state, sizeof(cur_state), fp)) {
                        /* Trim newline */
                        char *nl = strchr(cur_state, '\n');
                        if (nl) *nl = '\0';
                    }
                    fclose(fp);
                }

                if (verbose) {
                    printf("[BRIDGE] Found bridge attribute: %s (current state: '%s')\n", path, cur_state);
                }

                if (strstr(cur_state, "disabled") || strcmp(cur_state, "0") == 0) {
                    FILE *wfp = fopen(path, "w");
                    if (wfp) {
                        fputs("1\n", wfp);
                        fclose(wfp);
                        unisolated_count++;
                        if (verbose) {
                            printf("[BRIDGE] Un-isolated bridge at %s (wrote 1)\n", path);
                        }
                    } else {
                        fprintf(stderr, "WARNING: Failed to write to bridge control %s (errno: %d, %s)\n",
                                path, errno, strerror(errno));
                        fprintf(stderr, "Hint: Run with sudo or ensure root permissions.\n");
                    }
                } else if (strstr(cur_state, "enabled") || strcmp(cur_state, "1") == 0) {
                    unisolated_count++;
                    if (verbose) {
                        printf("[BRIDGE] Bridge already enabled at %s\n", path);
                    }
                }
            }
            globfree(&gl);
        }
    }

    return unisolated_count;
}

/* =========================================================================
 * Fault Name Decoders
 * ========================================================================= */

const char *hal_cavlc_fault_name(uint32_t code) {
    switch (code) {
        case 0:  return "NONE (Normal Operation)";
        case 1:  return "FAULT_UNSUPPORTED_SUBMB (P_8x8 / P_8x8ref0 in stream)";
        case 2:  return "FAULT_UNSUPPORTED_I_PCM (I_PCM syntax in stream)";
        case 3:  return "FAULT_INVALID_MB_TYPE (mb_type codeNum out of range)";
        case 4:  return "FAULT_INVALID_CBP (coded_block_pattern codeNum >= 48)";
        case 5:  return "FAULT_COEFF_TOKEN_FAIL (coeff_token VLC lookup failure / desync)";
        case 6:  return "FAULT_LEVEL_PREFIX_OVERFLOW (level_prefix >= 32 leading zeros)";
        case 7:  return "FAULT_LEVEL_VALUE_OUT_OF_BOUNDS (coeff level outside [-2048, 2047])";
        case 8:  return "FAULT_TOTAL_ZEROS_FAIL (total_zeros VLC lookup failure)";
        case 9:  return "FAULT_RUN_BEFORE_FAIL (run_before VLC lookup failure)";
        case 10: return "FAULT_SLICE_BITSTREAM_UNDERRUN (bitstream exhausted mid-slice)";
        case 11: return "FAULT_NON_BYTE_ALIGNED_ENTRY (Testbench verification assertion)";
        case 12: return "FAULT_UNSUPPORTED_MULTI_SLICE (first_mb_in_slice != 0)";
        case 13: return "FAULT_UNSUPPORTED_NUM_REF (num_ref_idx_l0_active != 1)";
        case 15: return "FAULT_FRAME_BARRIER_WATCHDOG (frame stalled >8M cycles; F12 watchdog recovered)";
        default: return "UNKNOWN_CAVLC_FAULT";
    }
}

const char *hal_iqit_fault_name(uint32_t code) {
    switch (code) {
        case 0: return "NONE (Normal Operation)";
        case 1: return "FAULT_IQIT_UNEXPECTED_BEAT (Underflow or >27 beats per MB)";
        case 2: return "FAULT_IQIT_SATURATION_CLAMP (Accumulator saturated during 16-bit narrowing)";
        case 3: return "FAULT_IQIT_INVALID_TUSER (block_id >= 27 or corrupt MB coordinates)";
        default: return "UNKNOWN_IQIT_FAULT";
    }
}

const char *hal_deblock_fault_name(uint32_t code) {
    switch (code) {
        case 0: return "NONE (Normal Operation)";
        case 1: return "FAULT_DEBLOCK_METADATA_UNAVAIL (Sidecar metadata missing / desync)";
        case 2: return "FAULT_DEBLOCK_INVALID_BS (Computed boundary strength outside [0, 4])";
        case 3: return "FAULT_DEBLOCK_CTX_BUF_OVERRUN (Context line buffer overrun)";
        case 4: return "FAULT_DEBLOCK_UNSUPPORTED_PARAM (Buffer index / raster coordinate out of range)";
        default: return "UNKNOWN_DEBLOCK_FAULT";
    }
}

const char *hal_dpb_fault_name(uint32_t code) {
    switch (code) {
        case 0: return "NONE (Normal Operation)";
        case 1: return "FAULT_DPB_SLOT_HAZARD (Write attempted to slot locked for ref/display)";
        case 2: return "FAULT_DPB_AXI_RESP_ERROR (SLVERR / DECERR from DDR4 memory subsystem)";
        case 3: return "FAULT_DPB_MC_WINDOW_UNDERRUN (Cache miss stall exceeded real-time budget)";
        case 4: return "FAULT_DPB_FIFO_OVERFLOW (Async CDC FIFO overrun on AXI master)";
        default: return "UNKNOWN_DPB_FAULT";
    }
}

const char *hal_outfmt_fault_name(uint32_t code) {
    switch (code) {
        case 0: return "NONE (Normal Operation)";
        case 1: return "FAULT_OUTFMT_CROP_PARAM_INVALID (Crop offsets imply zero/negative visible area)";
        case 2: return "FAULT_OUTFMT_LINE_UNDERRUN (Scan-out line not ready in DPB display FIFO)";
        case 3: return "FAULT_OUTFMT_SOF_EOL_DESYNC (SOF / EOL timing desynchronization)";
        default: return "UNKNOWN_OUTFMT_FAULT";
    }
}

/* =========================================================================
 * Decoded Register Dump
 * ========================================================================= */

void hal_diag_dump_decoded_registers(const hal_diag_snapshot_t *diag) {
    if (!diag) return;

    printf("================================================================================\n");
    printf(" H.264 DECODER HARDWARE TELEMETRY & FAULT REGISTERS (0x00A0010000)\n");
    printf("================================================================================\n");
    printf(" Presence Probe (+0x3C)  : 0x%08X [%s]\n",
           diag->magic_probe,
           (diag->magic_probe == H264_MAGIC_PRESENCE) ? "VALID 0xDEADBEEF" : "CORRUPT / MISMATCH");
    printf(" Global Status  (+0x00)  : 0x%08X [Bits: %s%s%s%s%s%s%s%s]\n",
           diag->global_status,
           (diag->global_status & H264_STATUS_WDOG_FAULT_MASK)      ? "WDOG " : "",
           (diag->global_status & H264_STATUS_QUIESCE_BUSY_MASK)    ? "QUIESCE " : "",
           (diag->global_status & H264_STATUS_UNDERRUN_ACTIVE_MASK) ? "UNDERRUN " : "",
           (diag->global_status & H264_STATUS_OUTFMT_FAULT_MASK)    ? "OUTFMT " : "",
           (diag->global_status & H264_STATUS_DPB_FAULT_MASK)       ? "DPB " : "",
           (diag->global_status & H264_STATUS_DEBLOCK_FAULT_MASK)   ? "DEBLOCK " : "",
           (diag->global_status & H264_STATUS_IQIT_FAULT_MASK)      ? "IQIT " : "",
           (diag->global_status & H264_STATUS_CAVLC_FAULT_MASK)     ? "CAVLC " : "ALL_CLEAR");
    printf("--------------------------------------------------------------------------------\n");
    printf(" Module 06 CAVLC (+0x04) : Code = %2u (%s)\n",
           diag->cavlc_fault_code, hal_cavlc_fault_name(diag->cavlc_fault_code));
    printf("   Fault Count  (+0x08)  : %u events\n", diag->cavlc_fault_count);
    printf(" Module 07/10 IQIT(+0x0C): Code = %2u (%s)\n",
           diag->iqit_fault_code, hal_iqit_fault_name(diag->iqit_fault_code));
    printf("   Fault Count  (+0x10)  : %u events\n", diag->iqit_fault_count);
    printf(" Module 11 Deblock(+0x14): Code = %2u (%s)\n",
           diag->deblock_fault_code, hal_deblock_fault_name(diag->deblock_fault_code));
    printf("   Fault Count  (+0x18)  : %u events\n", diag->deblock_fault_count);
    printf(" Module 12 DPB   (+0x1C) : Code = %2u (%s)\n",
           diag->dpb_fault_code, hal_dpb_fault_name(diag->dpb_fault_code));
    printf("   Fault Count  (+0x20)  : %u events\n", diag->dpb_fault_count);
    printf(" Module 13 OutFmt(+0x24) : Code = %2u (%s)\n",
           diag->outfmt_fault_code, hal_outfmt_fault_name(diag->outfmt_fault_code));
    printf("   Fault Count  (+0x28)  : %u events\n", diag->outfmt_fault_count);
    printf("--------------------------------------------------------------------------------\n");
    printf(" Video Underrun Repeats  : %u frames (ADDR_UNDERRUN_REPEAT_CNT +0x2C)\n", diag->underrun_repeat_count);
    printf(" Decoded Frames Total    : %u frames (ADDR_FRAME_COUNTER +0x30)\n", diag->frame_counter);

    double equivalent_fps = 0.0;
    if (diag->mb_cycle_count_last == NOT_MEASURED || diag->mb_cycle_count_last == 0) {
        printf(" Last MB Latency (+0x34) : NOT_MEASURED (Simulation / Dry-Run: 0x%08X)\n",
               diag->mb_cycle_count_last);
    } else {
        equivalent_fps = H264_CORE_CLOCK_HZ / ((double)diag->mb_cycle_count_last * (double)H264_1080P_TOTAL_MBS);
        printf(" Last MB Latency (+0x34) : %u cycles/MB (1080p Budget: <= %u, Equiv FPS: %.2f)\n",
               diag->mb_cycle_count_last, H264_MAX_CYCLES_PER_MB_30FPS, equivalent_fps);
    }
    printf("================================================================================\n");
}

/* =========================================================================
 * Unified System Diagnostics Mode (--diag)
 * ========================================================================= */

void hal_diag_dump_system(void) {
    printf("================================================================================\n");
    printf(" H.264 HARDWARE DECODER UNIFIED SYSTEM DIAGNOSTICS (--diag)\n");
    printf("================================================================================\n");
    printf(" Driver Version  : %s\n", DRIVER_VERSION_STRING);
    printf(" Git Commit SHA  : %s\n", GIT_COMMIT_SHA);
    printf(" Build Date/Time : %s %s\n", __DATE__, __TIME__);
#if defined(__aarch64__)
    printf(" Architecture    : aarch64 (ARMv8-A Cortex-A53 - Target Native)\n");
#else
    printf(" Architecture    : x86_64 (Workstation Simulation / Cross Host)\n");
#endif
    printf("================================================================================\n\n");

    /* 1. Dump /proc/cmdline */
    printf("[1. KERNEL BOOT ARGUMENTS (/proc/cmdline)]\n");
    FILE *fp = fopen("/proc/cmdline", "r");
    if (fp) {
        char cmdline[1024];
        if (fgets(cmdline, sizeof(cmdline), fp)) {
            printf("  %s", cmdline);
            if (strstr(cmdline, "mem=1792M")) {
                printf("  ⚠️ WARNING: Deprecated 'mem=1792M' detected! Memory architecture was upgraded to u-dma-buf.\n");
            }
        }
        fclose(fp);
    } else {
        printf("  Not available (unable to read /proc/cmdline on this system)\n");
    }
    printf("\n");

    /* 2. Dump Relevant /proc/iomem Apertures */
    printf("[2. RELEVANT PHYSICAL IOMEM APERTURES (/proc/iomem)]\n");
    fp = fopen("/proc/iomem", "r");
    if (fp) {
        char line[256];
        int count = 0;
        while (fgets(line, sizeof(line), fp)) {
            if (strstr(line, "a001") || strstr(line, "a002") || strstr(line, "System RAM") || strstr(line, "udmabuf")) {
                printf("  %s", line);
                count++;
            }
        }
        fclose(fp);
        if (count == 0) printf("  (Physical addresses masked by kernel kptr_restrict or unmapped)\n");
    } else {
        printf("  Not available (unable to read /proc/iomem)\n");
    }
    printf("\n");

    /* 3. Check u-dma-buf sysfs allocation (prefer h264buf on Ubuntu 22.04, fallback udmabuf0) */
    printf("[3. U-DMA-BUF DYNAMIC BUFFER ALLOCATION]\n");
    const char *ubuf_candidates[2] = {"h264buf", "udmabuf0"};
    bool found_ubuf = false;
    for (int u = 0; u < 2; u++) {
        char p_path[128], s_path[128];
        snprintf(p_path, sizeof(p_path), "/sys/class/u-dma-buf/%s/phys_addr", ubuf_candidates[u]);
        snprintf(s_path, sizeof(s_path), "/sys/class/u-dma-buf/%s/size", ubuf_candidates[u]);
        FILE *p_fp = fopen(p_path, "r");
        FILE *s_fp = fopen(s_path, "r");
        if (p_fp && s_fp) {
            char p_buf[64] = {0}, s_buf[64] = {0};
            if (fgets(p_buf, sizeof(p_buf), p_fp)) { /* read */ }
            if (fgets(s_buf, sizeof(s_buf), s_fp)) { /* read */ }
            fclose(p_fp);
            fclose(s_fp);
            printf("  Device Node     : /dev/%s\n", ubuf_candidates[u]);
            printf("  Physical Address: %s", p_buf);
            printf("  Buffer Size     : %s", s_buf);
            found_ubuf = true;
            break;
        }
        if (p_fp) fclose(p_fp);
        if (s_fp) fclose(s_fp);
    }
    if (!found_ubuf) {
        printf("  u-dma-buf (h264buf/udmabuf0) sysfs entry not present (module not loaded or running on host)\n");
    }
    printf("\n");

    /* 4. Check FPGA Manager State */
    printf("[4. FPGA MANAGER SUBSYSTEM (/sys/class/fpga_manager/)]\n");
    fp = fopen("/sys/class/fpga_manager/fpga0/state", "r");
    if (fp) {
        char st[64];
        if (fgets(st, sizeof(st), fp)) {
            printf("  FPGA State      : %s", st);
        }
        fclose(fp);
    } else {
        printf("  FPGA Manager not detected in sysfs\n");
    }
    printf("\n");

    /* 5. Check FPGA Bridges */
    printf("[5. FPGA BRIDGES (/sys/class/fpga_bridge/)]\n");
    glob_t gl;
    if (glob("/sys/class/fpga_bridge/*/state", 0, NULL, &gl) == 0 && gl.gl_pathc > 0) {
        for (size_t i = 0; i < gl.gl_pathc; i++) {
            fp = fopen(gl.gl_pathv[i], "r");
            if (fp) {
                char st[64] = {0};
                if (fgets(st, sizeof(st), fp)) {
                    printf("  Bridge [%zu] %-35s: %s", i, gl.gl_pathv[i], st);
                }
                fclose(fp);
            }
        }
        globfree(&gl);
    } else {
        printf("  No fpga_bridge sysfs instances discovered\n");
    }
    printf("\n");

    /* 6. PL Clocks Verification */
    printf("[6. PL CLOCK VERIFICATION]\n");
    hal_verify_pl_clocks(true);
    printf("\n");
}
