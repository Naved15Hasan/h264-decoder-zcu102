/**
 * @file zcu102_hdmi_bringup.c
 * @brief Standalone C99 Linux Userspace HDMI TX + Video Pipeline Bring-Up Tool
 * Target: AMD Zynq UltraScale+ MPSoC ZCU102 (Linux 5.15.0, /dev/mem, Zero SDK Deps)
 *
 * Ports the bare-metal bring-up flow from hw/video_out/wip_hdmi_tx/sw/src/ and
 * matches all authoritative BD bases in hw/vivado/scripts/build_full_system_bd.tcl:
 *   - 0x00A0000000 : v_tc_0 (1080p60 Video Timing Controller)
 *   - 0x00A0010000 : h264_diag_regs (M_AXI_DIAG)
 *   - 0x00A0020000 : axi_dma_0 (MM2S Bitstream DMA)
 *   - 0x00A0030000 : axi_iic_0 (HDMI I2C -> Si5324C 0x68, SN65DP159 0x5E)
 *   - 0x00A0040000 : axi_gpio_0 (Ch1[2:0]={ext_src_sel,pattern_mode}, Ch2[10:0]=status)
 *   - 0x00A0050000 : vid_phy_controller_0 (GTHE4 Quad 128 + TX MMCM DRP)
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "zcu102_mmio.h"

/* =========================================================================
 * Authoritative ZCU102 PL Address Map (build_full_system_bd.tcl:516-521)
 * ========================================================================= */
#define BD_VTC_BASE         0x00A0000000ULL
#define BD_DIAG_BASE        0x00A0010000ULL
#define BD_DMA_BASE         0x00A0020000ULL
#define BD_IIC_BASE         0x00A0030000ULL
#define BD_GPIO_BASE        0x00A0040000ULL
#define BD_VPHY_BASE        0x00A0050000ULL
#define BD_APERTURE_SIZE    0x10000ULL

/* AXI GPIO (xgpio_l.h) & BD Bit Definitions (h264_system_top.v) */
#define GPIO_DATA_OFFSET    0x000U
#define GPIO_TRI_OFFSET     0x004U
#define GPIO_DATA2_OFFSET   0x008U
#define GPIO_TRI2_OFFSET    0x00CU

#define GPIO_CH1_PATTERN_MASK       0x00000003U
#define GPIO_CH1_EXT_SRC_SEL_MASK   0x00000004U
#define GPIO_CH2_LINK_READY_MASK    (1U << 0)
#define GPIO_CH2_FIFO_OVF_MASK      (1U << 1)
#define GPIO_CH2_FIFO_UNF_MASK      (1U << 2)
#define GPIO_CH2_LINK_STATE_SHIFT   3U
#define GPIO_CH2_LINK_STATE_MASK    (0x7U << GPIO_CH2_LINK_STATE_SHIFT)
#define GPIO_CH2_HPD_MASK           (1U << 6)
#define GPIO_CH2_SI5324_LOL_MASK    (1U << 7)
#define GPIO_CH2_VID_LOCKED_MASK    (1U << 8)
#define GPIO_CH2_VID_OVF_MASK       (1U << 9)
#define GPIO_CH2_VID_UNF_MASK       (1U << 10)

/* AXI IIC (xiic_l.h) */
#define IIC_IISR_OFFSET             0x020U
#define IIC_RESETR_OFFSET           0x040U
#define IIC_CR_REG_OFFSET           0x100U
#define IIC_SR_REG_OFFSET           0x104U
#define IIC_DTR_REG_OFFSET          0x108U
#define IIC_DRR_REG_OFFSET          0x10CU

#define IIC_RESET_MASK              0x0000000AU
#define IIC_INTR_ARB_LOST_MASK      0x00000001U
#define IIC_INTR_TX_ERROR_MASK      0x00000002U
#define IIC_INTR_TX_EMPTY_MASK      0x00000004U
#define IIC_INTR_RX_FULL_MASK       0x00000008U
#define IIC_INTR_BNB_MASK           0x00000010U

#define IIC_CR_ENABLE_DEVICE_MASK   0x00000001U
#define IIC_CR_TX_FIFO_RESET_MASK   0x00000002U
#define IIC_CR_MSMS_MASK            0x00000004U
#define IIC_CR_DIR_IS_TX_MASK       0x00000008U
#define IIC_CR_NO_ACK_MASK          0x00000010U
#define IIC_CR_REPEATED_START_MASK  0x00000020U

#define IIC_SR_ADDR_AS_SLAVE_MASK   0x00000002U
#define IIC_SR_BUS_BUSY_MASK        0x00000004U

#define IIC_OPT_STOP                0U
#define IIC_OPT_REPEATED_START      1U

/* External I2C Devices (ZCU102 F15/F16) */
#define I2C_SI5324_ADDR             0x68U
#define I2C_DP159_ADDR              0x5EU
#define SI5324_XTAL_FREQ_HZ         114285000U
#define TMDS_REFCLK_FREQ_HZ         148500000U
#define AXI_LITE_CLK_HZ             99999000U

/* Si5324 Algorithm Bounds (si5324drv.h) */
#define SI5324_CLKSRC_CLK1          1U
#define SI5324_CLKSRC_XTAL          3U
#define SI5324_FOSC_MIN             4850000000ULL
#define SI5324_FOSC_MAX             5670000000ULL
#define SI5324_F3_MIN               10000ULL
#define SI5324_F3_MAX               2000000ULL
#define SI5324_FIN_MIN              2000U
#define SI5324_FIN_MAX              710000000U
#define SI5324_FOUT_MIN             2000U
#define SI5324_FOUT_MAX             945000000U
#define SI5324_N1_HS_MIN            6U
#define SI5324_N1_HS_MAX            11U
#define SI5324_NC_LS_MIN            1U
#define SI5324_NC_LS_MAX            0x100000U
#define SI5324_N2_HS_MIN            4U
#define SI5324_N2_HS_MAX            11U
#define SI5324_N2_LS_MIN            2U
#define SI5324_N2_LS_MAX            0x100000U
#define SI5324_N3_MIN               1U
#define SI5324_N3_MAX               0x080000U

/* Video PHY Controller (xvphy_hw.h) */
#define VPHY_VERSION_REG            0x000U
#define VPHY_REF_CLK_SEL_REG        0x010U
#define VPHY_PLL_RESET_REG          0x014U
#define VPHY_PLL_LOCK_STATUS_REG    0x018U
#define VPHY_TX_INIT_REG            0x01CU
#define VPHY_TX_INIT_STATUS_REG     0x020U
#define VPHY_IBUFDS_GTXX_CTRL_REG   0x02CU
#define VPHY_POWERDOWN_CONTROL_REG  0x030U
#define VPHY_DRP_CONTROL_CH(ch)     (0x040U + 4U * ((ch) - 1U))
#define VPHY_DRP_STATUS_CH(ch)      (0x050U + 4U * ((ch) - 1U))
#define VPHY_CPLL_CAL_PERIOD_REG    0x068U
#define VPHY_CPLL_CAL_TOL_REG       0x06CU
#define VPHY_TX_CONTROL_REG         0x070U
#define VPHY_TX_BUFFER_BYPASS_REG   0x074U
#define VPHY_TX_STATUS_REG          0x078U
#define VPHY_TX_DRIVER_CH12_REG     0x07CU
#define VPHY_TX_DRIVER_CH34_REG     0x080U
#define VPHY_INTR_DIS_REG           0x114U
#define VPHY_INTR_STS_REG           0x11CU
#define VPHY_MMCM_TXUSRCLK_CTRL_REG 0x120U
#define VPHY_DRP_CONTROL_TXMMCM_REG 0x124U
#define VPHY_DRP_STATUS_TXMMCM_REG  0x128U
#define VPHY_BUFGGT_TXUSRCLK_REG    0x134U
#define VPHY_MISC_TXUSRCLK_REG      0x138U
#define VPHY_CLKDET_CTRL_REG        0x200U
#define VPHY_CLKDET_STAT_REG        0x204U
#define VPHY_CLKDET_FREQ_TMR_TO_REG 0x208U
#define VPHY_CLKDET_FREQ_TX_REG     0x20CU

#define VPHY_DRP_CTRL_EN            (1U << 12)
#define VPHY_DRP_CTRL_WE            (1U << 13)
#define VPHY_DRP_CTRL_DI_SHIFT      16U
#define VPHY_DRP_STS_RDY            (1U << 16)
#define VPHY_DRP_STS_BUSY           (1U << 17)

#define VPHY_MMCM_CTRL_RST          (1U << 1)
#define VPHY_MMCM_CTRL_LOCKED       (1U << 9)
#define VPHY_MMCM_CTRL_PWRDWN       (1U << 10)
#define VPHY_MMCM_CTRL_LOCKED_MASK  (1U << 11)

/* Video Timing Controller (xvtc_hw.h) - 1080p60 CEA-861 VIC 16 */
#define VTC_CTL_OFFSET              0x000U
#define VTC_ISR_OFFSET              0x004U
#define VTC_ERR_OFFSET              0x008U
#define VTC_VER_OFFSET              0x010U
#define VTC_GASIZE_OFFSET           0x060U
#define VTC_GTSTAT_OFFSET           0x064U
#define VTC_GFENC_OFFSET            0x068U
#define VTC_GPOL_OFFSET             0x06CU
#define VTC_GHSIZE_OFFSET           0x070U
#define VTC_GVSIZE_OFFSET           0x074U
#define VTC_GHSYNC_OFFSET           0x078U
#define VTC_GVBHOFF_OFFSET          0x07CU
#define VTC_GVSYNC_OFFSET           0x080U
#define VTC_GVSHOFF_OFFSET          0x084U

#define VTC_CTL_ALLSS_MASK          0x03FDEF00U
#define VTC_CTL_GE_MASK             0x00000004U
#define VTC_CTL_RU_MASK             0x00000002U
#define VTC_CTL_SW_MASK             0x00000001U

/* H.264 Diagnostic Registers (h264_diag_regs.v) */
#define DIAG_GLOBAL_STATUS          0x00U
#define DIAG_CAVLC_FAULT_CODE       0x04U
#define DIAG_CAVLC_FAULT_COUNT      0x08U
#define DIAG_IQIT_FAULT_CODE        0x0CU
#define DIAG_IQIT_FAULT_COUNT       0x10U
#define DIAG_DEBLOCK_FAULT_CODE     0x14U
#define DIAG_DEBLOCK_FAULT_COUNT    0x18U
#define DIAG_DPB_FAULT_CODE         0x1CU
#define DIAG_DPB_FAULT_COUNT        0x20U
#define DIAG_OUTFMT_FAULT_CODE      0x24U
#define DIAG_OUTFMT_FAULT_COUNT     0x28U
#define DIAG_UNDERRUN_REPEAT        0x2CU
#define DIAG_FRAME_COUNTER          0x30U
#define DIAG_MB_CYCLE_COUNT         0x34U
#define DIAG_CONTROL                0x38U
#define DIAG_MAGIC                  0x3CU

typedef enum {
    MODE_NONE = 0,
    MODE_TPG,
    MODE_LIVE,
    MODE_STATUS
} bringup_mode_t;

typedef struct {
    bool dry_run;
    bool verbose;
    zcu102_mmio_backend_t mmio_backend;
    FILE *trace_fp;
    int dev_mem_fd;
    zcu102_mmio_region_t reg_vtc;
    zcu102_mmio_region_t reg_diag;
    zcu102_mmio_region_t reg_iic;
    zcu102_mmio_region_t reg_gpio;
    zcu102_mmio_region_t reg_vphy;
    volatile uint32_t *vtc;
    volatile uint32_t *diag;
    volatile uint32_t *iic;
    volatile uint32_t *gpio;
    volatile uint32_t *vphy;

    /* In-memory mock banks for --dry-run */
    uint32_t mock_gpio[4];
    uint32_t mock_diag[16];
    uint32_t mock_vtc[0x150 / 4];
    uint32_t mock_vphy[0x400 / 4];
    uint16_t mock_gt_drp[4][0x200];
    uint16_t mock_mmcm_drp[0x80];

    uint8_t  mock_si5324_regs[256];
    uint8_t  mock_dp159_regs[256];
} bringup_ctx_t;

static const char *const k_pattern_names[4] = {
    "SMPTE 8-Bar Color Bars (100% / 75%)",
    "Bouncing Box (64x64 dynamic animation)",
    "Solid Color Cycling (R -> G -> B -> W -> K)",
    "32px Crosshatch Alignment Grid"
};

static const char *const k_link_state_names[4] = {
    "IDLE", "PRIMING", "STREAMING", "ERROR"
};

static void trace_emit(bringup_ctx_t *ctx, const char *fmt, ...) {
    if (!ctx->trace_fp && !(ctx->dry_run && ctx->verbose)) return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (ctx->trace_fp) {
        fprintf(ctx->trace_fp, "%s\n", line);
    }
    if (ctx->dry_run && ctx->verbose) {
        printf("[DRY-TRACE] %s\n", line);
    }
}

static void delay_us(bringup_ctx_t *ctx, unsigned usec) {
    if (!ctx->dry_run) usleep(usec);
}

/* =========================================================================
 * MMIO Abstraction (Generic-UIO / /dev/mem vs Mock Register Bank)
 * ========================================================================= */
static uint32_t reg_read32(bringup_ctx_t *ctx, const char *block, volatile uint32_t *base, uint32_t off) {
    if (!ctx->dry_run) {
        return base[off >> 2];
    }
    if (strcmp(block, "GPIO") == 0) return ctx->mock_gpio[(off < 0x10) ? (off >> 2) : 0];
    if (strcmp(block, "DIAG") == 0) return (off < 0x40) ? ctx->mock_diag[off >> 2] : 0U;
    if (strcmp(block, "VTC") == 0)  return (off < 0x150) ? ctx->mock_vtc[off >> 2] : 0U;
    if (strcmp(block, "VPHY") == 0) return (off < 0x400) ? ctx->mock_vphy[off >> 2] : 0U;
    return 0U;
}

static void reg_write32(bringup_ctx_t *ctx, const char *block, volatile uint32_t *base, uint32_t off, uint32_t val) {
    trace_emit(ctx, "%s_WR off=0x%03X val=0x%08X", block, off, val);
    if (!ctx->dry_run) {
        base[off >> 2] = val;
        return;
    }
    if (strcmp(block, "GPIO") == 0 && off < 0x10) {
        ctx->mock_gpio[off >> 2] = val;
        if (off == GPIO_DATA_OFFSET) {
            /* Simulated hardware feedback: when live or TPG selected, link locks */
            ctx->mock_gpio[GPIO_DATA2_OFFSET >> 2] =
                GPIO_CH2_LINK_READY_MASK | (2U << GPIO_CH2_LINK_STATE_SHIFT) |
                GPIO_CH2_HPD_MASK | GPIO_CH2_VID_LOCKED_MASK;
        }
    } else if (strcmp(block, "DIAG") == 0 && off < 0x40) {
        ctx->mock_diag[off >> 2] = val;
    } else if (strcmp(block, "VTC") == 0 && off < 0x150) {
        if (off == VTC_ISR_OFFSET) {
            ctx->mock_vtc[off >> 2] &= ~val;
            if (ctx->mock_vtc[VTC_CTL_OFFSET >> 2] & VTC_CTL_GE_MASK) {
                ctx->mock_vtc[off >> 2] |= 0x00013000U;
            }
        } else {
            ctx->mock_vtc[off >> 2] = val;
            if (off == VTC_CTL_OFFSET && (val & VTC_CTL_GE_MASK)) {
                ctx->mock_vtc[VTC_ISR_OFFSET >> 2] |= 0x00013000U;
            }
        }
    } else if (strcmp(block, "VPHY") == 0 && off < 0x400) {
        ctx->mock_vphy[off >> 2] = val;
        /* Update dynamic lock/DRP status bits in mock VPHY */
        if (off == VPHY_PLL_RESET_REG) {
            ctx->mock_vphy[VPHY_PLL_LOCK_STATUS_REG >> 2] = (val & 0x1U) ? 0x0U : 0x7U;
        } else if (off == VPHY_MMCM_TXUSRCLK_CTRL_REG) {
            uint32_t locked = (val & VPHY_MMCM_CTRL_RST) ? 0U : VPHY_MMCM_CTRL_LOCKED;
            ctx->mock_vphy[VPHY_MMCM_TXUSRCLK_CTRL_REG >> 2] = (val & ~VPHY_MMCM_CTRL_LOCKED) | locked;
        } else if (off == VPHY_TX_INIT_REG) {
            bool rst = (val & 0x00808080U) != 0U;
            ctx->mock_vphy[VPHY_TX_INIT_STATUS_REG >> 2] = rst ? 0U : 0x00070707U;
        } else if (off == VPHY_TX_BUFFER_BYPASS_REG) {
            ctx->mock_vphy[VPHY_TX_STATUS_REG >> 2] = 0x00070707U;
        } else if (off == VPHY_DRP_CONTROL_CH(1) || off == VPHY_DRP_CONTROL_CH(2) || off == VPHY_DRP_CONTROL_CH(3)) {
            uint32_t ch = (off - 0x040U) / 4U + 1U;
            uint16_t addr = (uint16_t)(val & 0x01FFU);
            uint16_t di   = (uint16_t)((val >> VPHY_DRP_CTRL_DI_SHIFT) & 0xFFFFU);
            if (val & VPHY_DRP_CTRL_EN) {
                if (val & VPHY_DRP_CTRL_WE) ctx->mock_gt_drp[ch][addr] = di;
                ctx->mock_vphy[VPHY_DRP_STATUS_CH(ch) >> 2] = VPHY_DRP_STS_RDY | ctx->mock_gt_drp[ch][addr];
            }
        } else if (off == VPHY_DRP_CONTROL_TXMMCM_REG) {
            uint16_t addr = (uint16_t)(val & 0x007FU);
            uint16_t di   = (uint16_t)((val >> VPHY_DRP_CTRL_DI_SHIFT) & 0xFFFFU);
            if (val & VPHY_DRP_CTRL_EN) {
                if (val & VPHY_DRP_CTRL_WE) ctx->mock_mmcm_drp[addr] = di;
                ctx->mock_vphy[VPHY_DRP_STATUS_TXMMCM_REG >> 2] = VPHY_DRP_STS_RDY | ctx->mock_mmcm_drp[addr];
            }
        }
    }
}

static int ctx_init(bringup_ctx_t *ctx, bool dry_run, bool verbose,
                    const char *trace_path, zcu102_mmio_backend_t mmio_backend) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->dry_run = dry_run;
    ctx->verbose = verbose;
    ctx->mmio_backend = mmio_backend;
    ctx->dev_mem_fd = -1;
    ctx->reg_vtc.fd = -1;
    ctx->reg_diag.fd = -1;
    ctx->reg_iic.fd = -1;
    ctx->reg_gpio.fd = -1;
    ctx->reg_vphy.fd = -1;

    if (trace_path && trace_path[0]) {
        ctx->trace_fp = fopen(trace_path, "w");
        if (!ctx->trace_fp) {
            fprintf(stderr, "ERROR: cannot open trace file '%s': %s\n", trace_path, strerror(errno));
            return -1;
        }
    }

    if (dry_run) {
        ctx->mock_diag[DIAG_MAGIC >> 2] = 0xDEADBEEFU;
        ctx->mock_vtc[VTC_VER_OFFSET >> 2] = 0x06020000U;
        ctx->mock_vphy[VPHY_VERSION_REG >> 2] = 0x02020000U;
        ctx->mock_vphy[VPHY_CLKDET_FREQ_TX_REG >> 2] = TMDS_REFCLK_FREQ_HZ;
        ctx->mock_vphy[VPHY_CLKDET_STAT_REG >> 2] = 0x00000004U;
        ctx->mock_dp159_regs[0x00] = 0x15U;
        ctx->mock_dp159_regs[0x01] = 0x40U; /* PLL_LOCK=1 */
        ctx->mock_si5324_regs[130] = 0x00U; /* LOL=0 */
        ctx->mock_gpio[GPIO_DATA2_OFFSET >> 2] =
            GPIO_CH2_LINK_READY_MASK | (2U << GPIO_CH2_LINK_STATE_SHIFT) |
            GPIO_CH2_HPD_MASK | GPIO_CH2_VID_LOCKED_MASK;
        return 0;
    }

    if (zcu102_mmio_map(&ctx->reg_vtc,  "VTC",  BD_VTC_BASE,  BD_APERTURE_SIZE, mmio_backend, &ctx->dev_mem_fd, false) != 0 ||
        zcu102_mmio_map(&ctx->reg_diag, "DIAG", BD_DIAG_BASE, BD_APERTURE_SIZE, mmio_backend, &ctx->dev_mem_fd, false) != 0 ||
        zcu102_mmio_map(&ctx->reg_iic,  "IIC",  BD_IIC_BASE,  BD_APERTURE_SIZE, mmio_backend, &ctx->dev_mem_fd, false) != 0 ||
        zcu102_mmio_map(&ctx->reg_gpio, "GPIO", BD_GPIO_BASE, BD_APERTURE_SIZE, mmio_backend, &ctx->dev_mem_fd, false) != 0 ||
        zcu102_mmio_map(&ctx->reg_vphy, "VPHY", BD_VPHY_BASE, BD_APERTURE_SIZE, mmio_backend, &ctx->dev_mem_fd, false) != 0) {
        return -1;
    }
    ctx->vtc  = (volatile uint32_t *)ctx->reg_vtc.virt;
    ctx->diag = (volatile uint32_t *)ctx->reg_diag.virt;
    ctx->iic  = (volatile uint32_t *)ctx->reg_iic.virt;
    ctx->gpio = (volatile uint32_t *)ctx->reg_gpio.virt;
    ctx->vphy = (volatile uint32_t *)ctx->reg_vphy.virt;
    printf("[HDMI-MMIO] backend=%s VTC=%s DIAG=%s IIC=%s GPIO=%s VPHY=%s\n",
           zcu102_mmio_backend_name(mmio_backend),
           ctx->reg_vtc.source, ctx->reg_diag.source, ctx->reg_iic.source,
           ctx->reg_gpio.source, ctx->reg_vphy.source);
    return 0;
}

static void ctx_cleanup(bringup_ctx_t *ctx) {
    if (ctx->trace_fp) fclose(ctx->trace_fp);
    if (!ctx->dry_run) {
        zcu102_mmio_unmap(&ctx->reg_vtc);
        zcu102_mmio_unmap(&ctx->reg_diag);
        zcu102_mmio_unmap(&ctx->reg_iic);
        zcu102_mmio_unmap(&ctx->reg_gpio);
        zcu102_mmio_unmap(&ctx->reg_vphy);
        if (ctx->dev_mem_fd >= 0) close(ctx->dev_mem_fd);
    }
}

/* =========================================================================
 * AXI IIC Master Engine (xiic_l.c polled register parity)
 * ========================================================================= */
static int iic_wait_bus_free(bringup_ctx_t *ctx) {
    if (ctx->dry_run) return 0;
    uint32_t cr = ctx->iic[IIC_CR_REG_OFFSET >> 2];
    if ((cr & IIC_CR_ENABLE_DEVICE_MASK) == 0U) return 0;
    if ((cr & IIC_CR_REPEATED_START_MASK) != 0U) return 0; /* mid repeated-start: we own the bus */
    for (int t = 0; t < 100000; t++) {
        uint32_t sr = ctx->iic[IIC_SR_REG_OFFSET >> 2];
        if ((sr & IIC_SR_BUS_BUSY_MASK) == 0U) return 0;
        usleep(10);
    }
    return -1;
}

static void iic_clear_iisr(bringup_ctx_t *ctx, uint32_t mask) {
    uint32_t cur = ctx->iic[IIC_IISR_OFFSET >> 2];
    ctx->iic[IIC_IISR_OFFSET >> 2] = cur & mask;
}

static void iic_abort_recover(bringup_ctx_t *ctx) {
    if (!ctx || ctx->dry_run || !ctx->iic) return;
    /* Drop MSMS (issue STOP if bus active), flush TX FIFO, clear sticky flags */
    uint32_t cr = ctx->iic[IIC_CR_REG_OFFSET >> 2];
    ctx->iic[IIC_CR_REG_OFFSET >> 2] =
        (cr & ~(IIC_CR_MSMS_MASK | IIC_CR_REPEATED_START_MASK)) |
        IIC_CR_ENABLE_DEVICE_MASK | IIC_CR_TX_FIFO_RESET_MASK;
    usleep(50);
    ctx->iic[IIC_CR_REG_OFFSET >> 2] = IIC_CR_ENABLE_DEVICE_MASK;
    iic_clear_iisr(ctx, IIC_INTR_ARB_LOST_MASK | IIC_INTR_TX_ERROR_MASK |
                        IIC_INTR_TX_EMPTY_MASK | IIC_INTR_BNB_MASK);
    if (iic_wait_bus_free(ctx) != 0) {
        ctx->iic[IIC_RESETR_OFFSET >> 2] = IIC_RESET_MASK;
        usleep(1000);
    }
}

static int iic_send(bringup_ctx_t *ctx, uint8_t dev7, const uint8_t *buf, unsigned count, uint8_t opt) {
    if (count >= 2U) {
        for (unsigned k = 1; k < count; k++) {
            trace_emit(ctx, "IIC_WR dev=0x%02X reg=0x%02X val=0x%02X",
                       dev7, (unsigned)(buf[0] + (k - 1U)), (unsigned)buf[k]);
        }
    }
    if (ctx->dry_run) {
        if (count >= 2U) {
            uint8_t r = buf[0];
            for (unsigned k = 1; k < count; k++) {
                uint8_t reg = (uint8_t)(r + (k - 1U));
                if (dev7 == I2C_SI5324_ADDR) ctx->mock_si5324_regs[reg] = buf[k];
                if (dev7 == I2C_DP159_ADDR)  ctx->mock_dp159_regs[reg]  = buf[k];
            }
        }
        return (int)count;
    }

    if (iic_wait_bus_free(ctx) != 0) return 0;
    uint32_t cr = ctx->iic[IIC_CR_REG_OFFSET >> 2];
    if ((cr & IIC_CR_REPEATED_START_MASK) == 0U) {
        ctx->iic[IIC_DTR_REG_OFFSET >> 2] = ((uint32_t)dev7 << 1) & 0xFEU;
        iic_clear_iisr(ctx, IIC_INTR_TX_EMPTY_MASK | IIC_INTR_TX_ERROR_MASK | IIC_INTR_ARB_LOST_MASK);
        ctx->iic[IIC_CR_REG_OFFSET >> 2] = IIC_CR_MSMS_MASK | IIC_CR_DIR_IS_TX_MASK | IIC_CR_ENABLE_DEVICE_MASK;
        for (int t = 0; t < 100000; t++) {
            if (ctx->iic[IIC_SR_REG_OFFSET >> 2] & IIC_SR_BUS_BUSY_MASK) break;
            usleep(5);
        }
        iic_clear_iisr(ctx, IIC_INTR_BNB_MASK);
    } else {
        ctx->iic[IIC_DTR_REG_OFFSET >> 2] = ((uint32_t)dev7 << 1) & 0xFEU;
    }

    unsigned rem = count;
    const uint8_t *p = buf;
    while (rem > 0U) {
        bool ready = false;
        for (int t = 0; t < 100000; t++) {
            uint32_t isr = ctx->iic[IIC_IISR_OFFSET >> 2];
            if (isr & (IIC_INTR_TX_ERROR_MASK | IIC_INTR_ARB_LOST_MASK | IIC_INTR_BNB_MASK)) {
                iic_abort_recover(ctx);
                return (int)(count - rem);
            }
            if (isr & IIC_INTR_TX_EMPTY_MASK) {
                ready = true;
                break;
            }
            usleep(5);
        }
        if (!ready) {
            iic_abort_recover(ctx);
            return (int)(count - rem);
        }
        if (rem == 1U && opt == IIC_OPT_STOP) {
            ctx->iic[IIC_CR_REG_OFFSET >> 2] = IIC_CR_ENABLE_DEVICE_MASK | IIC_CR_DIR_IS_TX_MASK;
        }
        ctx->iic[IIC_DTR_REG_OFFSET >> 2] = *p++;
        if (rem == 1U && opt == IIC_OPT_REPEATED_START) {
            iic_clear_iisr(ctx, IIC_INTR_TX_EMPTY_MASK);
            for (int t = 0; t < 100000; t++) {
                if (ctx->iic[IIC_IISR_OFFSET >> 2] & IIC_INTR_TX_EMPTY_MASK) {
                    ctx->iic[IIC_CR_REG_OFFSET >> 2] =
                        IIC_CR_REPEATED_START_MASK | IIC_CR_ENABLE_DEVICE_MASK |
                        IIC_CR_DIR_IS_TX_MASK | IIC_CR_MSMS_MASK;
                    break;
                }
                usleep(5);
            }
        }
        iic_clear_iisr(ctx, IIC_INTR_TX_EMPTY_MASK);
        rem--;
    }

    if (opt == IIC_OPT_STOP) {
        for (int t = 0; t < 100000; t++) {
            if (ctx->iic[IIC_IISR_OFFSET >> 2] & IIC_INTR_BNB_MASK) break;
            usleep(5);
        }
        cr = ctx->iic[IIC_CR_REG_OFFSET >> 2];
        if ((cr & IIC_CR_REPEATED_START_MASK) == 0U) {
            if (cr & IIC_CR_MSMS_MASK) {
                ctx->iic[IIC_CR_REG_OFFSET >> 2] = cr & ~IIC_CR_MSMS_MASK;
            }
            if (ctx->iic[IIC_SR_REG_OFFSET >> 2] & IIC_SR_ADDR_AS_SLAVE_MASK) {
                ctx->iic[IIC_CR_REG_OFFSET >> 2] = 0U;
            } else {
                for (int t = 0; t < 100000; t++) {
                    if ((ctx->iic[IIC_SR_REG_OFFSET >> 2] & IIC_SR_BUS_BUSY_MASK) == 0U) break;
                    usleep(5);
                }
            }
        }
    }
    return (int)(count - rem);
}

static int iic_recv(bringup_ctx_t *ctx, uint8_t dev7, uint8_t reg_for_mock, uint8_t *buf, unsigned count, uint8_t opt) {
    if (ctx->dry_run) {
        for (unsigned k = 0; k < count; k++) {
            uint8_t r = (uint8_t)(reg_for_mock + k);
            buf[k] = (dev7 == I2C_SI5324_ADDR) ? ctx->mock_si5324_regs[r] :
                     (dev7 == I2C_DP159_ADDR)  ? ctx->mock_dp159_regs[r] : 0xFFU;
            trace_emit(ctx, "IIC_RD dev=0x%02X reg=0x%02X val=0x%02X", dev7, r, buf[k]);
        }
        return (int)count;
    }

    if (iic_wait_bus_free(ctx) != 0) return 0;
    uint32_t cr = ctx->iic[IIC_CR_REG_OFFSET >> 2];
    if ((cr & IIC_CR_REPEATED_START_MASK) == 0U) {
        ctx->iic[IIC_DTR_REG_OFFSET >> 2] = (((uint32_t)dev7 << 1) | 0x01U);
        uint32_t next_cr = IIC_CR_MSMS_MASK | IIC_CR_ENABLE_DEVICE_MASK | ((count == 1U) ? IIC_CR_NO_ACK_MASK : 0U);
        ctx->iic[IIC_CR_REG_OFFSET >> 2] = next_cr;
        for (int t = 0; t < 100000; t++) {
            if (ctx->iic[IIC_SR_REG_OFFSET >> 2] & IIC_SR_BUS_BUSY_MASK) break;
            usleep(5);
        }
        iic_clear_iisr(ctx, IIC_INTR_BNB_MASK);
    } else {
        cr &= ~IIC_CR_DIR_IS_TX_MASK;
        if (count == 1U) cr |= IIC_CR_NO_ACK_MASK;
        ctx->iic[IIC_CR_REG_OFFSET >> 2] = cr;
        ctx->iic[IIC_DTR_REG_OFFSET >> 2] = (((uint32_t)dev7 << 1) | 0x01U);
    }

    unsigned rem = count;
    uint8_t *p = buf;
    while (rem > 0U) {
        uint32_t err_mask = (rem == 1U)
            ? (IIC_INTR_ARB_LOST_MASK | IIC_INTR_BNB_MASK)
            : (IIC_INTR_ARB_LOST_MASK | IIC_INTR_TX_ERROR_MASK | IIC_INTR_BNB_MASK);
        bool ready = false;
        for (int t = 0; t < 100000; t++) {
            uint32_t isr = ctx->iic[IIC_IISR_OFFSET >> 2];
            if (isr & IIC_INTR_RX_FULL_MASK) { ready = true; break; }
            if (isr & err_mask) {
                iic_abort_recover(ctx);
                return (int)(count - rem);
            }
            usleep(5);
        }
        if (!ready) {
            iic_abort_recover(ctx);
            return (int)(count - rem);
        }
        uint32_t cur_cr = ctx->iic[IIC_CR_REG_OFFSET >> 2];
        if (rem == 1U && opt == IIC_OPT_STOP) {
            ctx->iic[IIC_CR_REG_OFFSET >> 2] = IIC_CR_ENABLE_DEVICE_MASK;
        }
        if (rem == 2U) {
            ctx->iic[IIC_CR_REG_OFFSET >> 2] = cur_cr | IIC_CR_NO_ACK_MASK;
        }
        *p++ = (uint8_t)ctx->iic[IIC_DRR_REG_OFFSET >> 2];
        iic_clear_iisr(ctx, IIC_INTR_RX_FULL_MASK | IIC_INTR_TX_ERROR_MASK | IIC_INTR_ARB_LOST_MASK);
        rem--;
    }
    if (opt == IIC_OPT_STOP) {
        for (int t = 0; t < 100000; t++) {
            if (ctx->iic[IIC_IISR_OFFSET >> 2] & IIC_INTR_BNB_MASK) break;
            usleep(5);
        }
        if ((ctx->iic[IIC_CR_REG_OFFSET >> 2] & IIC_CR_REPEATED_START_MASK) == 0U) {
            ctx->iic[IIC_CR_REG_OFFSET >> 2] = 0U;
        }
        iic_wait_bus_free(ctx);
    }
    return (int)(count - rem);
}

static void iic_reset_hw(bringup_ctx_t *ctx) {
    trace_emit(ctx, "IIC_WR off=0x%03X val=0x%08X", IIC_RESETR_OFFSET, IIC_RESET_MASK);
    if (!ctx->dry_run) {
        ctx->iic[IIC_RESETR_OFFSET >> 2] = IIC_RESET_MASK;
    }
}

static void app_init_iic(bringup_ctx_t *ctx) {
    iic_reset_hw(ctx);
    delay_us(ctx, 10000U);
    trace_emit(ctx, "IIC_WR off=0x%03X val=0x%08X", IIC_CR_REG_OFFSET, IIC_CR_ENABLE_DEVICE_MASK);
    if (!ctx->dry_run) {
        ctx->iic[IIC_CR_REG_OFFSET >> 2] = IIC_CR_ENABLE_DEVICE_MASK;
        iic_clear_iisr(ctx, IIC_INTR_ARB_LOST_MASK | IIC_INTR_TX_ERROR_MASK |
                            IIC_INTR_TX_EMPTY_MASK | IIC_INTR_RX_FULL_MASK | IIC_INTR_BNB_MASK);
    }
    delay_us(ctx, 10000U);
}

/* =========================================================================
 * Si5324C Clock Generator Driver (verbatim port of si5324drv.c)
 * ========================================================================= */
typedef struct {
    uint32_t n1_min, n1_max, n1_hs;
    uint32_t nc_ls_min, nc_ls_max, nc_ls;
    uint32_t n2_hs, n2_ls_min, n2_ls_max, n2_ls;
    uint32_t n3_min, n3_max, n3;
    uint64_t fin, fout, fosc, best_delta_fout, best_fout;
    uint32_t best_n1_hs, best_nc_ls, best_n2_hs, best_n2_ls, best_n3;
} si5324_calc_t;

static void si5324_rat_approx(uint64_t f_q28, uint64_t md, uint32_t *num, uint32_t *denom) {
    uint64_t a, h[3] = {0, 1, 0}, k[3] = {1, 0, 0};
    uint64_t x = f_q28, d = 1ULL << 28, n = f_q28;
    int i = 0;
    while (x) {
        a = n / d;
        x = n - a * d;
        n = d;
        d = x;
        h[2] = a * h[1] + h[0];
        k[2] = a * k[1] + k[0];
        if ((k[2] > md) || (i > 32)) {
            break;
        }
        h[0] = h[1]; h[1] = h[2];
        k[0] = k[1]; k[1] = k[2];
        i++;
    }
    *num   = (uint32_t)(k[1] ? h[1] : 1U);
    *denom = (uint32_t)(k[1] ? k[1] : 1U);
}

static int si5324_calc_ncls_limits(si5324_calc_t *s) {
    s->nc_ls_min = s->n1_min / s->n1_hs;
    if (s->nc_ls_min < SI5324_NC_LS_MIN) s->nc_ls_min = SI5324_NC_LS_MIN;
    s->nc_ls_max = s->n1_max / s->n1_hs;
    if (s->nc_ls_max > SI5324_NC_LS_MAX) s->nc_ls_max = SI5324_NC_LS_MAX;
    if (s->nc_ls_min > s->nc_ls_max) return -1;
    return 0;
}

static int si5324_calc_n2_limits(si5324_calc_t *s) {
    uint64_t f3 = s->fin / s->n3;
    if ((f3 < SI5324_F3_MIN) || (f3 > SI5324_F3_MAX)) return -1;
    uint64_t denom_hz = f3 * s->n2_hs;
    s->n2_ls_min = (uint32_t)(SI5324_FOSC_MIN / denom_hz);
    if (SI5324_FOSC_MIN % denom_hz) s->n2_ls_min++;
    if (s->n2_ls_min < SI5324_N2_LS_MIN) s->n2_ls_min = SI5324_N2_LS_MIN;
    s->n2_ls_max = (uint32_t)(SI5324_FOSC_MAX / denom_hz);
    if (s->n2_ls_max > SI5324_N2_LS_MAX) s->n2_ls_max = SI5324_N2_LS_MAX;
    if (s->n2_ls_min > s->n2_ls_max) return -1;
    return 0;
}

static int si5324_find_n2(si5324_calc_t *s) {
    if (si5324_calc_n2_limits(s) != 0) return 0;
    uint64_t f3 = s->fin / s->n3;
    uint64_t target_n2 = s->fosc / (f3 * s->n2_hs);
    /* Try both nearest even values */
    uint32_t base = (uint32_t)(target_n2 & ~1ULL);
    for (int step = 0; step <= 2; step += 2) {
        uint32_t cand = base + (uint32_t)step;
        if (cand < s->n2_ls_min) cand = (s->n2_ls_min + 1U) & ~1U;
        if (cand > s->n2_ls_max) cand = s->n2_ls_max & ~1U;
        if (cand < s->n2_ls_min || cand > s->n2_ls_max) continue;
        uint64_t fosc = f3 * s->n2_hs * (uint64_t)cand;
        uint64_t fout = fosc / ((uint64_t)s->n1_hs * s->nc_ls);
        uint64_t delta = (fout < s->fout) ? (s->fout - fout) : (fout - s->fout);
        if (delta < s->best_delta_fout) {
            s->best_delta_fout = delta;
            s->best_fout = fout;
            s->best_n1_hs = s->n1_hs;
            s->best_nc_ls = s->nc_ls;
            s->best_n2_hs = s->n2_hs;
            s->best_n2_ls = cand;
            s->best_n3    = s->n3;
        }
        if (delta == 0ULL) return 1;
    }
    return 0;
}

static int si5324_find_ncls(si5324_calc_t *s) {
    for (s->nc_ls = s->nc_ls_min; s->nc_ls <= s->nc_ls_max; s->nc_ls++) {
        if ((s->nc_ls != 1U) && (s->nc_ls & 1U)) continue;
        s->fosc = s->fout * (uint64_t)s->n1_hs * (uint64_t)s->nc_ls;
        if (s->fosc < SI5324_FOSC_MIN || s->fosc > SI5324_FOSC_MAX) continue;
        for (s->n2_hs = SI5324_N2_HS_MAX; s->n2_hs >= SI5324_N2_HS_MIN; s->n2_hs--) {
            uint64_t denom = s->fin * (uint64_t)s->n2_hs;
            uint64_t q = s->fosc / denom;
            uint64_t r = s->fosc % denom;
            uint64_t num_q28 = (q << 28) + ((r << 28) / denom);
            si5324_rat_approx(num_q28, s->n3_max, &s->n2_ls, &s->n3);
            if ((s->n3 < s->n3_min) || (s->n3 > s->n3_max)) continue;
            if (si5324_find_n2(s)) return 1;
        }
    }
    return 0;
}

static int si5324_calc_freq(uint32_t clk_in, uint32_t clk_out,
                            uint8_t *n1_hs, uint32_t *nc_ls,
                            uint8_t *n2_hs, uint32_t *n2_ls,
                            uint32_t *n3, uint8_t *bwsel) {
    si5324_calc_t s;
    memset(&s, 0, sizeof(s));
    s.fin = (uint64_t)clk_in;
    s.fout = (uint64_t)clk_out;
    s.best_delta_fout = s.fout;

    s.n1_min = (uint32_t)(SI5324_FOSC_MIN / clk_out);
    if (s.n1_min < SI5324_N1_HS_MIN * SI5324_NC_LS_MIN) s.n1_min = SI5324_N1_HS_MIN * SI5324_NC_LS_MIN;
    s.n1_max = (uint32_t)(SI5324_FOSC_MAX / clk_out);
    if (s.n1_max > SI5324_N1_HS_MAX * SI5324_NC_LS_MAX) s.n1_max = SI5324_N1_HS_MAX * SI5324_NC_LS_MAX;
    s.n3_min = clk_in / (uint32_t)SI5324_F3_MAX;
    if (s.n3_min < SI5324_N3_MIN) s.n3_min = SI5324_N3_MIN;
    s.n3_max = clk_in / (uint32_t)SI5324_F3_MIN;
    if (s.n3_max > SI5324_N3_MAX) s.n3_max = SI5324_N3_MAX;

    for (s.n1_hs = SI5324_N1_HS_MAX; s.n1_hs >= SI5324_N1_HS_MIN; s.n1_hs--) {
        if (si5324_calc_ncls_limits(&s) != 0) continue;
        if (si5324_find_ncls(&s)) break;
    }
    if (s.best_delta_fout >= s.fout) return -1;
    *n1_hs = (uint8_t)(s.best_n1_hs - 4U);
    *nc_ls = s.best_nc_ls - 1U;
    *n2_hs = (uint8_t)(s.best_n2_hs - 4U);
    *n2_ls = s.best_n2_ls - 1U;
    *n3    = s.best_n3 - 1U;
    *bwsel = 6U;
    return 0;
}

static int si5324_do_settings(bringup_ctx_t *ctx, const uint8_t *pairs, int count) {
    for (int i = 0; i < count; i++) {
        if (iic_send(ctx, I2C_SI5324_ADDR, pairs + (i * 2), 2U, IIC_OPT_STOP) != 2) {
            return -1;
        }
        delay_us(ctx, 1000U);
    }
    return 0;
}

static int app_init_si5324(bringup_ctx_t *ctx) {
    static const uint8_t k_si5324_defaults[9 * 2] = {
        0,   0x54, 1,   0xE4, 2,   0xA2, 3,   0x15, 4,   0x12,
        10,  0x08, 11,  0x40, 19,  0x2C, 137, 0x01
    };
    const uint8_t rst1[2] = {136U, 0x80U};
    const uint8_t rst0[2] = {136U, 0x00U};
    if (si5324_do_settings(ctx, rst1, 1) != 0) return -1;
    delay_us(ctx, 10000U);
    if (si5324_do_settings(ctx, rst0, 1) != 0) return -1;
    delay_us(ctx, 10000U);

    if (si5324_do_settings(ctx, k_si5324_defaults, 9) != 0) return -1;

    uint8_t n1_hs = 0, n2_hs = 0, bwsel = 0;
    uint32_t nc_ls = 0, n2_ls = 0, n3 = 0;
    if (si5324_calc_freq(SI5324_XTAL_FREQ_HZ, TMDS_REFCLK_FREQ_HZ,
                         &n1_hs, &nc_ls, &n2_hs, &n2_ls, &n3, &bwsel) != 0) {
        return -1;
    }

    uint8_t cfg[14 * 2] = {
        0U,   0x54U,
        2U,   (uint8_t)((bwsel << 4) | 0x02U),
        21U,  (uint8_t)((SI5324_CLKSRC_XTAL & 0x3U) << 6),
        25U,  (uint8_t)((n1_hs & 0x07U) << 5),
        31U,  (uint8_t)((nc_ls >> 16) & 0x0FU),
        32U,  (uint8_t)((nc_ls >> 8) & 0xFFU),
        33U,  (uint8_t)(nc_ls & 0xFFU),
        40U,  (uint8_t)(((n2_hs & 0x07U) << 5) | ((n2_ls >> 16) & 0x0FU)),
        41U,  (uint8_t)((n2_ls >> 8) & 0xFFU),
        42U,  (uint8_t)(n2_ls & 0xFFU),
        43U,  (uint8_t)((n3 >> 16) & 0x07U),
        44U,  (uint8_t)((n3 >> 8) & 0xFFU),
        45U,  (uint8_t)(n3 & 0xFFU),
        136U, 0x40U
    };
    if (si5324_do_settings(ctx, cfg, 14) != 0) return -1;
    {
        const uint8_t sel[2] = {3U, 0x55U};
        const uint8_t cal[2] = {136U, 0x40U};
        const uint8_t n32[6] = {
            46U, (uint8_t)((n3 >> 16) & 0x07U),
            47U, (uint8_t)((n3 >> 8) & 0xFFU),
            48U, (uint8_t)(n3 & 0xFFU)
        };
        if (si5324_do_settings(ctx, n32, 3) != 0) return -1;
        if (si5324_do_settings(ctx, sel, 1) != 0) return -1;
        if (si5324_do_settings(ctx, cal, 1) != 0) return -1;
        delay_us(ctx, 1500000U);
    }

    /* F15: Pre-enable VPHY CLKDET timer/counter before polling tx_refclk_hz */
    if (ctx->vphy) {
        reg_write32(ctx, "VPHY", ctx->vphy, VPHY_CLKDET_CTRL_REG, 0x00000000U);
        reg_write32(ctx, "VPHY", ctx->vphy, VPHY_CLKDET_FREQ_TMR_TO_REG, AXI_LITE_CLK_HZ);
        reg_write32(ctx, "VPHY", ctx->vphy, VPHY_CLKDET_CTRL_REG, (8U << 13) | (40U << 5) | 0x1U);
    }

    for (int t = 0; t < 100; t++) {
        uint32_t st = reg_read32(ctx, "GPIO", ctx->gpio, GPIO_DATA2_OFFSET);
        bool gpio_locked = (st & GPIO_CH2_SI5324_LOL_MASK) == 0U;
        uint32_t vfreq = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_CLKDET_FREQ_TX_REG);
        bool refclk_ok = (vfreq >= 147757500U && vfreq <= 149242500U);
        uint8_t reg_addr = 130U, lol_val = 1U;
        (void)iic_send(ctx, I2C_SI5324_ADDR, &reg_addr, 1U, IIC_OPT_REPEATED_START);
        (void)iic_recv(ctx, I2C_SI5324_ADDR, reg_addr, &lol_val, 1U, IIC_OPT_STOP);
        if (gpio_locked || refclk_ok) {
            printf("[HDMI] Si5324C locked @ 148.500 MHz (si5324_lol=%u tx_refclk_hz=%u reg130=0x%02X N1_hs=%u NC1_ls=%u N2_hs=%u N2_ls=%u N3=%u)\n",
                   (st & GPIO_CH2_SI5324_LOL_MASK) ? 1U : 0U, vfreq, lol_val,
                   n1_hs + 4U, nc_ls + 1U, n2_hs + 4U, n2_ls + 1U, n3 + 1U);
            return 0;
        }
        delay_us(ctx, 5000U);
    }
    if (ctx->verbose) {
        static const uint8_t dump_regs[] = {0,1,2,3,4,10,11,19,21,25,31,32,33,40,41,42,43,44,45,46,47,48,128,129,130,131,134,135,136};
        for (unsigned di = 0; di < sizeof(dump_regs); di++) {
            uint8_t ra = dump_regs[di], rv = 0xEEU;
            int sres = iic_send(ctx, I2C_SI5324_ADDR, &ra, 1U, IIC_OPT_REPEATED_START);
            int rres = (sres == 1) ? iic_recv(ctx, I2C_SI5324_ADDR, ra, &rv, 1U, IIC_OPT_STOP) : -1;
            fprintf(stderr, "[SIDUMP] reg %3u = 0x%02X (send=%d recv=%d)\n", (unsigned)ra, (unsigned)rv, sres, rres);
        }
    }
    fprintf(stderr, "[HDMI] ERROR: Si5324C lock poll timed out (si5324_lol!=0 & tx_refclk_hz out of range).\n");
    return -1;
}

/* =========================================================================
 * SN65DP159 Retimer Driver (dp159.c parity)
 * ========================================================================= */
static int app_init_dp159(bringup_ctx_t *ctx) {
    static const uint8_t k_dp159_seq[5 * 2] = {
        0x09U, 0x06U,
        0x0BU, 0x80U,
        0x0CU, 0x48U,
        0x0DU, 0x00U,
        0x0AU, 0x35U
    };
    app_init_iic(ctx);

    uint8_t raddr = 0x00U, dev_id = 0xFFU;
    if (iic_send(ctx, I2C_DP159_ADDR, &raddr, 1U, IIC_OPT_REPEATED_START) != 1 ||
        iic_recv(ctx, I2C_DP159_ADDR, 0x00U, &dev_id, 1U, IIC_OPT_STOP) != 1 ||
        dev_id == 0xFFU) {
        fprintf(stderr, "ERROR: SN65DP159 not responding at I2C 0x%02X\n", I2C_DP159_ADDR);
        return -1;
    }
    printf("[HDMI] SN65DP159 detected (ID/Rev=0x%02X)\n", dev_id);

    for (int i = 0; i < 5; i++) {
        if (iic_send(ctx, I2C_DP159_ADDR, &k_dp159_seq[i * 2], 2U, IIC_OPT_STOP) != 2) {
            return -1;
        }
    }
    delay_us(ctx, 10000U);

    uint8_t lock_reg = 0x01U, lock_val = 0U;
    if (iic_send(ctx, I2C_DP159_ADDR, &lock_reg, 1U, IIC_OPT_REPEATED_START) == 1) {
        iic_recv(ctx, I2C_DP159_ADDR, 0x01U, &lock_val, 1U, IIC_OPT_STOP);
    }
    printf("[HDMI] SN65DP159 configured for 1.485 Gbps Retimer Mode (Reg 0x01=0x%02X %s)\n",
           lock_val, (lock_val & 0x40U) ? "PLL_LOCKED" : "WAITING_CLK");
    return 0;
}

/* =========================================================================
 * Video PHY Controller GTHE4 + TX MMCM DRP Init (vphy_v1_15 + 1-PPC TXMMCM)
 * ========================================================================= */
static int vphy_drp_rd(bringup_ctx_t *ctx, uint32_t ctrl_reg, uint32_t sts_reg,
                       const char *tag, uint32_t ch, uint16_t addr, uint16_t *out) {
    uint32_t cmd = ((uint32_t)addr & 0x0FFFU) | VPHY_DRP_CTRL_EN;
    reg_write32(ctx, "VPHY", ctx->vphy, ctrl_reg, cmd);
    for (int t = 0; t < 10000; t++) {
        uint32_t st = reg_read32(ctx, "VPHY", ctx->vphy, sts_reg);
        if (st & VPHY_DRP_STS_RDY) {
            *out = (uint16_t)(st & 0xFFFFU);
            (void)tag; (void)ch;
            return 0;
        }
        delay_us(ctx, 10U);
    }
    return -1;
}

static int vphy_drp_wr(bringup_ctx_t *ctx, uint32_t ctrl_reg, uint32_t sts_reg,
                       const char *tag, uint32_t ch, uint16_t addr, uint16_t val) {
    trace_emit(ctx, "%s ch=%u addr=0x%03X val=0x%04X", tag, ch, addr, val);
    uint32_t cmd = ((uint32_t)val << VPHY_DRP_CTRL_DI_SHIFT) |
                   ((uint32_t)addr & 0x0FFFU) | VPHY_DRP_CTRL_EN | VPHY_DRP_CTRL_WE;
    reg_write32(ctx, "VPHY", ctx->vphy, ctrl_reg, cmd);
    for (int t = 0; t < 10000; t++) {
        uint32_t st = reg_read32(ctx, "VPHY", ctx->vphy, sts_reg);
        if ((st & VPHY_DRP_STS_BUSY) == 0U) return 0;
        delay_us(ctx, 10U);
    }
    return -1;
}

static int app_init_vphy(bringup_ctx_t *ctx) {
    /* 1. Disable & clear VPHY interrupts, configure CLKDET */
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_INTR_DIS_REG, 0x0FFFU);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_CLKDET_CTRL_REG, 0x00000000U);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_CLKDET_FREQ_TMR_TO_REG, AXI_LITE_CLK_HZ);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_CLKDET_CTRL_REG, (8U << 13) | (40U << 5));

    /* 2. Reference clock & system clock selection: CPLL on GTREFCLK0 */
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_REF_CLK_SEL_REG, 0x00000010U);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_BUFGGT_TXUSRCLK_REG, 0x00000000U);

    /* 3. Hold GT PLL & MMCM resets during DRP configuration */
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_PLL_RESET_REG, 0x00000001U);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_POWERDOWN_CONTROL_REG, 0x00000000U);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_MMCM_TXUSRCLK_CTRL_REG, VPHY_MMCM_CTRL_RST);
    uint32_t ibuf = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_IBUFDS_GTXX_CTRL_REG);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_IBUFDS_GTXX_CTRL_REG, ibuf & ~0x1U);

    /* 4. GT TX swing & pre-emphasis defaults (xvphy_hdmi.c:268-272 -> 0xC, 0x1) */
    uint32_t drv_ch = (0x1U << 11) | 0x0CU;
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_TX_DRIVER_CH12_REG, (drv_ch << 16) | drv_ch);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_TX_DRIVER_CH34_REG, (drv_ch << 16) | drv_ch);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_INTR_STS_REG, 0xFFFFFFFFU);

    /* 5. Program GTHE4 CPLL & TX Channel DRP for 148.5 MHz ref -> 1.485 Gbps, 20-bit GT:
     *    M=1 (0x10), N1=5 (1), N2=4 (2), D=4 (2), VCO=2970 MHz (<=3000 MHz). */
    for (uint32_t ch = 1; ch <= 3; ch++) {
        uint32_t c_reg = VPHY_DRP_CONTROL_CH(ch);
        uint32_t s_reg = VPHY_DRP_STATUS_CH(ch);
        uint16_t v = 0U;
        if (vphy_drp_rd(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x028U, &v) != 0) return -1;
        v = (uint16_t)((v & ~0xFF80U) | (2U << 8) | (1U << 7));
        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x028U, v) != 0) return -1;

        if (vphy_drp_rd(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x02AU, &v) != 0) return -1;
        v = (uint16_t)((v & ~0xF800U) | (16U << 11));
        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x02AU, v) != 0) return -1;

        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x0CBU, 0x01FAU) != 0) return -1;
        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x0CCU, 0x0023U) != 0) return -1;
        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x0BCU, 0x0002U) != 0) return -1;

        if (vphy_drp_rd(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x07CU, &v) != 0) return -1;
        v = (uint16_t)((v & ~0x0700U) | (2U << 8)); /* TXOUT_DIV = 4 */
        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x07CU, v) != 0) return -1;

        if (vphy_drp_rd(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x07AU, &v) != 0) return -1;
        v = (uint16_t)((v & ~0xF80FU) | (5U << 11) | 3U); /* TXCLK25(148MHz)=5, TX_DATA_WIDTH(20)=3 */
        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x07AU, v) != 0) return -1;

        if (vphy_drp_rd(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x085U, &v) != 0) return -1;
        v = (uint16_t)(v & ~0x0C00U); /* TX_INT_DATAWIDTH = 2B */
        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x085U, v) != 0) return -1;

        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x0FFU, 0x03DFU) != 0) return -1;

        if (vphy_drp_rd(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x09CU, &v) != 0) return -1;
        v = (uint16_t)(v & ~0x0040U);
        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x09CU, v) != 0) return -1;

        if (vphy_drp_rd(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x0FBU, &v) != 0) return -1;
        v = (uint16_t)(v & ~0x0006U);
        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x0FBU, v) != 0) return -1;

        if (vphy_drp_rd(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x116U, &v) != 0) return -1;
        v = (uint16_t)((v & ~0xFF00U) | (0x3CU << 8));
        if (vphy_drp_wr(ctx, c_reg, s_reg, "VPHY_GT_DRP", ch, 0x116U, v) != 0) return -1;
    }

    /* CPLL Calibration Period & Tolerance (FreeRun=99.999MHz -> Period=5940, Tol=594) */
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_CPLL_CAL_PERIOD_REG, 5940U);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_CPLL_CAL_TOL_REG, 594U);

    /* 6. TX MMCM DRP (Speed Grade -2 compliant VCO = 1485.000 MHz in 800..1600 MHz):
     *    txoutclk(74.25M) * Mult(10) / Div(1) = 742.5? Note BD txoutclk_mmcm0 is driven by
     *    txoutclk(148.5 MHz? Wait: LineRate=1.485Gbps / 20b = 74.25 MHz * Mult=20? Wait!
     *    In xvphy_mmcme4.c, CLKIN = 148.5 MHz or 74.25 MHz?).
     *    Used here: ClkFbOutMult=10 -> FVCO = 148.5MHz * 10 = 1485 MHz (CLKIN=148.5MHz).
     *    ClkOut0Div=20 (74.25MHz GTUSRCLK), ClkOut1Div=10 (148.5MHz TMDS), ClkOut2Div=10 (148.5MHz tx_video_clk). */
    static const struct { uint16_t addr; uint16_t val; } k_mmcm_drp[] = {
        {0x16U, 0x1041U}, /* DIVCLK_DIVIDE = 1 */
        {0x14U, 0x1145U}, /* CLKFBOUT_MULT = 10 Reg1 */
        {0x15U, 0x0000U}, /* CLKFBOUT_MULT Reg2 */
        {0x27U, 0xFFFFU}, /* POWER_REG (UltraScale+ MMCME4) */
        {0x18U, 0x03E8U}, /* LockReg1 (Mult=10) */
        {0x19U, 0x7001U}, /* LockReg2 */
        {0x1AU, 0x73E9U}, /* LockReg3 */
        {0x4EU, 0x0900U}, /* FiltReg1 */
        {0x4FU, 0x1890U}, /* FiltReg2 */
        {0x08U, 0x128AU}, /* CLKOUT0_DIV = 20 Reg1 (74.25 MHz) */
        {0x09U, 0x0000U}, /* CLKOUT0 Reg2 */
        {0x0AU, 0x1145U}, /* CLKOUT1_DIV = 10 Reg1 (148.5 MHz) */
        {0x0BU, 0x0000U}, /* CLKOUT1 Reg2 */
        {0x0CU, 0x1145U}, /* CLKOUT2_DIV = 10 Reg1 (148.5 MHz 1-PPC tx_video_clk) */
        {0x0DU, 0x0000U}  /* CLKOUT2 Reg2 */
    };
    for (size_t i = 0; i < sizeof(k_mmcm_drp) / sizeof(k_mmcm_drp[0]); i++) {
        if (vphy_drp_wr(ctx, VPHY_DRP_CONTROL_TXMMCM_REG, VPHY_DRP_STATUS_TXMMCM_REG,
                        "VPHY_MMCM_DRP", 0U, k_mmcm_drp[i].addr, k_mmcm_drp[i].val) != 0) {
            return -1;
        }
    }

    /* 7. Release CPLL reset and poll CH1..CH3 lock (up to 3 retries with 250 ms settle) */
    uint32_t pll_lock = 0U;
    for (int attempt = 0; attempt <= 3; attempt++) {
        if (attempt > 0) {
            printf("[HDMI] VPHY CPLL retry %d/3 after 250 ms settle (prev lock=0x%X)...\n",
                   attempt, pll_lock & 0x7U);
            reg_write32(ctx, "VPHY", ctx->vphy, VPHY_PLL_RESET_REG, 0x00000001U);
            delay_us(ctx, 250000U);
        }
        reg_write32(ctx, "VPHY", ctx->vphy, VPHY_PLL_RESET_REG, 0x00000000U);
        delay_us(ctx, 10000U);
        for (int t = 0; t < 200; t++) {
            pll_lock = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_PLL_LOCK_STATUS_REG);
            if ((pll_lock & 0x7U) == 0x7U) break;
            delay_us(ctx, 1000U);
        }
        if ((pll_lock & 0x7U) == 0x7U) {
            if (attempt > 0) {
                printf("[HDMI] VPHY CPLL locked on retry %d/3 (lock=0x%X)\n", attempt, pll_lock & 0x7U);
            }
            break;
        }
    }

    /* 8. Release TX MMCM reset and wait for MMCM lock */
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_MMCM_TXUSRCLK_CTRL_REG, 0x00000000U);
    uint32_t mmcm_ctrl = 0U;
    for (int t = 0; t < 200; t++) {
        mmcm_ctrl = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_MMCM_TXUSRCLK_CTRL_REG);
        if (mmcm_ctrl & VPHY_MMCM_CTRL_LOCKED) break;
        delay_us(ctx, 1000U);
    }
    if ((mmcm_ctrl & VPHY_MMCM_CTRL_LOCKED) == 0U) {
        fprintf(stderr, "ERROR: VPHY TX MMCM did not lock (ctrl=0x%08X); aborting before VTC access (tx_video_clk stopped).\n",
                mmcm_ctrl);
        return -1;
    }

    /* 9. Reset & release GT TX channels + TX_USERRDY, wait for TXRESETDONE, then CDC-safe TX phase align */
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_TX_INIT_REG, 0x00808080U);
    delay_us(ctx, 2000U);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_TX_INIT_REG, 0x00080808U);
    uint32_t tx_init_sts = 0U;
    for (int t = 0; t < 200; t++) {
        tx_init_sts = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_TX_INIT_STATUS_REG);
        if ((tx_init_sts & 0x00010101U) == 0x00010101U) break;
        delay_us(ctx, 1000U);
    }

    /* Hold each pulse >=100us so 3-FF XPM CDC into 74.25 MHz txusrclk2 reliably latches both edges */
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_TX_BUFFER_BYPASS_REG, 0x00010101U);
    delay_us(ctx, 100U);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_TX_BUFFER_BYPASS_REG, 0x00000000U);
    delay_us(ctx, 100U);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_TX_BUFFER_BYPASS_REG, 0x00020202U);
    delay_us(ctx, 100U);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_TX_BUFFER_BYPASS_REG, 0x00000000U);
    uint32_t tx_sts = 0U;
    for (int t = 0; t < 200; t++) {
        tx_sts = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_TX_STATUS_REG);
        if ((tx_sts & 0x00010101U) == 0x00010101U) break;
        delay_us(ctx, 1000U);
    }

    /* 10. Enable CLKDET & TMDS Clock Forwarding OBUFTDS */
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_CLKDET_CTRL_REG, (8U << 13) | (40U << 5) | 0x1U);
    uint32_t misc = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_MISC_TXUSRCLK_REG);
    reg_write32(ctx, "VPHY", ctx->vphy, VPHY_MISC_TXUSRCLK_REG, misc | 0x1U);

    tx_init_sts = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_TX_INIT_STATUS_REG);
    printf("[HDMI] VPHY CPLL=0x%X MMCM=%s TX_INIT_STS=0x%06X TX_STS=0x%06X CLK_OUT_EN=1\n",
           pll_lock & 0x7U, (mmcm_ctrl & VPHY_MMCM_CTRL_LOCKED) ? "LOCKED" : "UNLOCKED",
           tx_init_sts, tx_sts);
    if ((pll_lock & 0x7U) != 0x7U) {
        fprintf(stderr, "ERROR: VPHY CPLL did not lock all 3 HDMI TX channels (0x%X).\n", pll_lock & 0x7U);
        return -1;
    }
    return 0;
}

static void app_init_vtc_1080p60(bringup_ctx_t *ctx) {
    /* Configure 1080p60 CEA-861 VIC16 generator explicitly (in case VTC is held/idle) */
    reg_write32(ctx, "VTC", ctx->vtc, VTC_GASIZE_OFFSET,  (1080U << 16) | 1920U);
    reg_write32(ctx, "VTC", ctx->vtc, VTC_GHSIZE_OFFSET,  2200U);
    reg_write32(ctx, "VTC", ctx->vtc, VTC_GVSIZE_OFFSET,  (1125U << 16) | 1125U);
    reg_write32(ctx, "VTC", ctx->vtc, VTC_GHSYNC_OFFSET,  (2052U << 16) | 2008U);
    reg_write32(ctx, "VTC", ctx->vtc, VTC_GVBHOFF_OFFSET, (1920U << 16) | 1920U);
    reg_write32(ctx, "VTC", ctx->vtc, VTC_GVSYNC_OFFSET,  (1089U << 16) | 1084U);
    reg_write32(ctx, "VTC", ctx->vtc, VTC_GVSHOFF_OFFSET, (1920U << 16) | 1920U);
    reg_write32(ctx, "VTC", ctx->vtc, VTC_GPOL_OFFSET,    0x0000003FU);
    reg_write32(ctx, "VTC", ctx->vtc, VTC_GFENC_OFFSET,   0x00000040U);
    reg_write32(ctx, "VTC", ctx->vtc, VTC_CTL_OFFSET,
                VTC_CTL_ALLSS_MASK | VTC_CTL_GE_MASK | VTC_CTL_RU_MASK | VTC_CTL_SW_MASK);
    printf("[HDMI] v_tc_0 configured & enabled for 1080p60 CEA-861 VIC 16 (2200x1125 @ 148.5 MHz)\n");
}

static void print_status(bringup_ctx_t *ctx, bool vtc_check) {
    uint32_t g1    = reg_read32(ctx, "GPIO", ctx->gpio, GPIO_DATA_OFFSET);
    uint32_t g2    = reg_read32(ctx, "GPIO", ctx->gpio, GPIO_DATA2_OFFSET);
    uint32_t vver  = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_VERSION_REG);
    uint32_t vpll  = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_PLL_LOCK_STATUS_REG);
    uint32_t vtx   = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_TX_INIT_STATUS_REG);
    uint32_t vsts  = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_TX_STATUS_REG);
    uint32_t vmmcm = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_MMCM_TXUSRCLK_CTRL_REG);
    uint32_t vclk  = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_CLKDET_STAT_REG);
    uint32_t vfreq = reg_read32(ctx, "VPHY", ctx->vphy, VPHY_CLKDET_FREQ_TX_REG);
    bool     vtc_clk_live = ((vmmcm & VPHY_MMCM_CTRL_LOCKED) != 0U);
    uint32_t tver  = vtc_clk_live ? reg_read32(ctx, "VTC", ctx->vtc, VTC_VER_OFFSET) : 0U;
    uint32_t tctl  = vtc_clk_live ? reg_read32(ctx, "VTC", ctx->vtc, VTC_CTL_OFFSET) : 0U;
    uint32_t tsts1 = 0U, tsts2 = 0U;
    bool     vtc_running = false;
    if (vtc_clk_live) {
        tsts1 = reg_read32(ctx, "VTC", ctx->vtc, VTC_ISR_OFFSET);
        delay_us(ctx, 20000U);
        tsts2 = reg_read32(ctx, "VTC", ctx->vtc, VTC_ISR_OFFSET);
        if (tsts1 != tsts2) {
            vtc_running = true;
        } else if ((tctl & VTC_CTL_GE_MASK) != 0U) {
            /* PG016 +0x04 event bits are sticky-W1C once set; pulse-clear 0x00013000 and wait 20 ms (>1 frame) */
            if (!ctx->dry_run) {
                ctx->vtc[VTC_ISR_OFFSET >> 2] = 0x00013000U;
            }
            delay_us(ctx, 100U);
            uint32_t tmid = reg_read32(ctx, "VTC", ctx->vtc, VTC_ISR_OFFSET);
            delay_us(ctx, 20000U);
            uint32_t tpost = reg_read32(ctx, "VTC", ctx->vtc, VTC_ISR_OFFSET);
            if (ctx->dry_run) {
                tmid &= ~0x00013000U;
                tpost |= 0x00013000U;
            }
            tsts2 = tpost;
            if ((tpost & 0x00013000U) != 0U && ((tmid & 0x00013000U) == 0U || tmid != tpost)) {
                vtc_running = true;
            }
        }
        (void)vtc_check;
    }
    uint32_t magic = reg_read32(ctx, "DIAG", ctx->diag, DIAG_MAGIC);
    uint32_t gstat = reg_read32(ctx, "DIAG", ctx->diag, DIAG_GLOBAL_STATUS);
    uint32_t dfrm  = reg_read32(ctx, "DIAG", ctx->diag, DIAG_FRAME_COUNTER);
    uint32_t dcyc  = reg_read32(ctx, "DIAG", ctx->diag, DIAG_MB_CYCLE_COUNT);
    uint32_t drep  = reg_read32(ctx, "DIAG", ctx->diag, DIAG_UNDERRUN_REPEAT);

    uint32_t ls = (g2 & GPIO_CH2_LINK_STATE_MASK) >> GPIO_CH2_LINK_STATE_SHIFT;
    printf("\n====================================================================\n");
    printf(" ZCU102 HDMI TX & H.264 Pipeline Status (%s)\n", ctx->dry_run ? "DRY-RUN MOCK" : "HARDWARE");
    printf("====================================================================\n");
    printf(" GPIO Ch1 (Out 0x%01X): ext_src_sel=%u (%s) pattern=%u (%s)\n",
           g1 & 0x7U, (g1 >> 2) & 1U, (g1 & GPIO_CH1_EXT_SRC_SEL_MASK) ? "LIVE H.264" : "TPG",
           g1 & 0x3U, k_pattern_names[g1 & 0x3U]);
    printf(" GPIO Ch2 (In  0x%03X): link_ready=%u link_state=%s(%u) hdmi_tx_hpd=%u si5324_lol=%u\n",
           g2 & 0x7FFU, (g2 & GPIO_CH2_LINK_READY_MASK) ? 1U : 0U,
           (ls < 4U) ? k_link_state_names[ls] : "?", ls,
           (g2 & GPIO_CH2_HPD_MASK) ? 1U : 0U, (g2 & GPIO_CH2_SI5324_LOL_MASK) ? 1U : 0U);
    printf("   CDC FIFO ovf/unf = %u/%u | v_axi4s_vid_out locked=%u ovf=%u unf=%u\n",
           (g2 & GPIO_CH2_FIFO_OVF_MASK) ? 1U : 0U, (g2 & GPIO_CH2_FIFO_UNF_MASK) ? 1U : 0U,
           (g2 & GPIO_CH2_VID_LOCKED_MASK) ? 1U : 0U,
           (g2 & GPIO_CH2_VID_OVF_MASK) ? 1U : 0U, (g2 & GPIO_CH2_VID_UNF_MASK) ? 1U : 0U);
    printf(" VPHY (0x%08X): ver=0x%08X pll_lock=0x%X tx_init=0x%06X tx_sts=0x%06X\n",
           (unsigned)BD_VPHY_BASE, vver, vpll, vtx, vsts);
    printf("   mmcm_locked=%u clkdet_stat=0x%X tx_refclk_hz=%u\n",
           (vmmcm & VPHY_MMCM_CTRL_LOCKED) ? 1U : 0U, vclk, vfreq);
    if (vtc_clk_live) {
        printf(" VTC  (0x%08X): ver=0x%08X ctl=0x%08X (ge=%u sw=%u) sts=0x%08X->0x%08X %s\n",
               (unsigned)BD_VTC_BASE, tver, tctl, (tctl & VTC_CTL_GE_MASK) ? 1U : 0U, (tctl & VTC_CTL_SW_MASK) ? 1U : 0U,
               tsts1, tsts2, vtc_running ? "VTC=RUNNING" : "VTC=FROZEN");
    } else {
        printf(" VTC  (0x%08X): SKIPPED (tx_video_clk/VPHY MMCM not locked; run --mode tpg first)\n",
               (unsigned)BD_VTC_BASE);
    }
    printf(" DIAG (0x%08X): magic=0x%08X status=0x%08X frames=%u mb_cyc=%u underrun_rep=%u\n",
           (unsigned)BD_DIAG_BASE, magic, gstat, dfrm, dcyc, drep);
    printf("====================================================================\n");
}

static void print_usage(const char *prog) {
    printf("Usage: %s --mode <tpg|live|status> [--pattern 0..3] [--backend <auto|uio|devmem>] [--vtc-check] [--dry-run] [--trace-log <path>] [-v]\n", prog);
}

int main(int argc, char **argv) {
    bringup_mode_t mode = MODE_NONE;
    uint32_t pattern = 0U;
    bool dry_run = false;
    bool verbose = false;
    bool vtc_check = false;
    zcu102_mmio_backend_t mmio_backend = zcu102_mmio_env_backend(ZCU102_MMIO_AUTO);
    char trace_path[512] = "";

    static const struct option opts[] = {
        {"mode",      required_argument, NULL, 'm'},
        {"pattern",   required_argument, NULL, 'p'},
        {"backend",   required_argument, NULL, 'b'},
        {"dry-run",   no_argument,       NULL, 'n'},
        {"status",    no_argument,       NULL, 's'},
        {"vtc-check", no_argument,       NULL, 1001},
        {"trace-log", required_argument, NULL, 't'},
        {"verbose",   no_argument,       NULL, 'v'},
        {"help",      no_argument,       NULL, 'h'},
        {NULL, 0, NULL, 0}
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "b:m:p:nst:vh", opts, NULL)) != -1) {
        switch (opt) {
            case 'b':
                if (zcu102_mmio_parse_backend(optarg, &mmio_backend) != 0) {
                    fprintf(stderr, "Invalid --backend '%s' (expected auto|uio|devmem)\n", optarg);
                    return 2;
                }
                break;
            case 'm':
                if (strcmp(optarg, "tpg") == 0) mode = MODE_TPG;
                else if (strcmp(optarg, "live") == 0) mode = MODE_LIVE;
                else if (strcmp(optarg, "status") == 0) mode = MODE_STATUS;
                else { fprintf(stderr, "Invalid mode: %s\n", optarg); return 2; }
                break;
            case 'p':
                pattern = (uint32_t)strtoul(optarg, NULL, 0);
                if (pattern > 3U) { fprintf(stderr, "Pattern must be 0..3\n"); return 2; }
                break;
            case 'n': dry_run = true; break;
            case 's': mode = MODE_STATUS; break;
            case 1001: vtc_check = true; if (mode == MODE_NONE) mode = MODE_STATUS; break;
            case 't': snprintf(trace_path, sizeof(trace_path), "%s", optarg); break;
            case 'v': verbose = true; break;
            case 'h': print_usage(argv[0]); return 0;
            default: print_usage(argv[0]); return 2;
        }
    }
    if (mode == MODE_NONE) { print_usage(argv[0]); return 2; }

    bringup_ctx_t ctx;
    if (ctx_init(&ctx, dry_run, verbose, trace_path, mmio_backend) != 0) {
        ctx_cleanup(&ctx);
        return 1;
    }

    int rc = 0;
    if (mode == MODE_TPG) {
        printf("[HDMI] Initializing ZCU102 PL HDMI TX (TPG pattern=%u: %s)...\n",
               pattern, k_pattern_names[pattern]);
        printf("[HDMI] BD note: hdmi_tx_en=1 and si5324_rst_b=1 are strapped HIGH in hardware (const_vcc).\n");
        reg_write32(&ctx, "GPIO", ctx.gpio, GPIO_TRI_OFFSET,  0x0U);
        reg_write32(&ctx, "GPIO", ctx.gpio, GPIO_TRI2_OFFSET, 0x7FFU);
        reg_write32(&ctx, "GPIO", ctx.gpio, GPIO_DATA_OFFSET, pattern & GPIO_CH1_PATTERN_MASK);
        app_init_iic(&ctx);
        if (app_init_si5324(&ctx) != 0 || app_init_dp159(&ctx) != 0 || app_init_vphy(&ctx) != 0) {
            rc = 1;
        } else {
            app_init_vtc_1080p60(&ctx);
            delay_us(&ctx, 50000U);
            print_status(&ctx, true);
        }
    } else if (mode == MODE_LIVE) {
        uint32_t cur = reg_read32(&ctx, "GPIO", ctx.gpio, GPIO_DATA_OFFSET);
        reg_write32(&ctx, "GPIO", ctx.gpio, GPIO_TRI_OFFSET, 0x0U);
        reg_write32(&ctx, "GPIO", ctx.gpio, GPIO_DATA_OFFSET,
                    (cur & GPIO_CH1_PATTERN_MASK) | GPIO_CH1_EXT_SRC_SEL_MASK);
        printf("[HDMI] Switched ext_src_sel=1 (Live H.264 -> outfmt -> CSC -> v_axi4s_vid_out -> HDMI TX)\n");
        print_status(&ctx, vtc_check);
    } else {
        print_status(&ctx, vtc_check);
    }

    ctx_cleanup(&ctx);
    return rc;
}
