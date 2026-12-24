/**
 * @file h264_regs.h
 * @brief Authoritative Register Map & Architectural Hardware Definitions
 * Target Platform: AMD Zynq UltraScale+ MPSoC ZCU102 (XCZU9EG)
 *
 * Derived strictly from Vivado 0c Ground Facts:
 * - Diagnostic Telemetry Aperture : 0x00A0010000 (Span: 64 KB)
 * - AXI DMA MM2S Control Aperture : 0x00A0020000 (Span: 64 KB)
 * - Video Timing Controller (VTC) : 0x00A0000000 (Span: 64 KB)
 * - Unmapped Diagnostic Offset 0x3C returns 0xDEADBEEF
 */

#ifndef H264_REGS_H_
#define H264_REGS_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>

/* =========================================================================
 * Physical Memory Apertures (Vivado system_bd.bda)
 * ========================================================================= */
#define H264_VTC_BASE_PHYS              0x00A0000000ULL
#define H264_VTC_SPAN                   0x00010000ULL   /* 64 KB */

#define H264_DIAG_BASE_PHYS             0x00A0010000ULL
#define H264_DIAG_SPAN                  0x00010000ULL   /* 64 KB */

#define H264_DMA_BASE_PHYS              0x00A0020000ULL
#define H264_DMA_SPAN                   0x00010000ULL   /* 64 KB */

#define H264_APERTURE_SIZE_DEFAULT      0x00010000ULL   /* 64 KB */

/* =========================================================================
 * Diagnostic & Telemetry Registers (h264_diag_regs.v @ 0x00A0010000)
 * ========================================================================= */
#define H264_REG_GLOBAL_STATUS          0x00U /* [31:0] RO - Fault & Status Bitmask */
#define H264_REG_CAVLC_FAULT_CODE       0x04U /* [3:0]  RO - CAVLC Fault Code */
#define H264_REG_CAVLC_FAULT_COUNT      0x08U /* [31:0] RO - CAVLC Cumulative Fault Count */
#define H264_REG_IQIT_FAULT_CODE        0x0CU /* [1:0]  RO - IQ/IT Fault Code */
#define H264_REG_IQIT_FAULT_COUNT       0x10U /* [31:0] RO - IQ/IT Cumulative Fault Count */
#define H264_REG_DEBLOCK_FAULT_CODE     0x14U /* [2:0]  RO - Deblock Fault Code */
#define H264_REG_DEBLOCK_FAULT_COUNT    0x18U /* [31:0] RO - Deblock Cumulative Fault Count */
#define H264_REG_DPB_FAULT_CODE         0x1CU /* [2:0]  RO - DPB Memory Fault Code */
#define H264_REG_DPB_FAULT_COUNT        0x20U /* [31:0] RO - DPB Cumulative Fault Count */
#define H264_REG_OUTFMT_FAULT_CODE      0x24U /* [2:0]  RO - Output Formatter Fault Code */
#define H264_REG_OUTFMT_FAULT_COUNT     0x28U /* [31:0] RO - Output Formatter Cumulative Count */
#define H264_REG_UNDERRUN_REPEAT_CNT    0x2CU /* [31:0] RO - Underrun Repeat Frame Count */
#define H264_REG_FRAME_COUNTER          0x30U /* [31:0] RO - Committed Frame Count */
#define H264_REG_MB_CYCLE_COUNT_LAST    0x34U /* [31:0] RO - Last MB Latency (Clock Cycles) */
#define H264_REG_CONTROL                0x38U /* [1:0]  RW - Soft Reset & Counter Clear */
#define H264_REG_UNMAPPED_TEST          0x3CU /* [31:0] RO - Presence Probe (0xDEADBEEF) */

#define H264_MAGIC_PRESENCE             0xDEADBEEFU

/* =========================================================================
 * Honest Dry-Run Sentinel Definitions (Decision D8)
 * ========================================================================= */
#define H264_MB_CYCLE_NOT_MEASURED      0xFFFFFFFFU
#define NOT_MEASURED                    H264_MB_CYCLE_NOT_MEASURED


/* Diagnostic Control Bits (Offset 0x38) */
#define H264_CTRL_CLEAR_COUNTERS_SHIFT  0U
#define H264_CTRL_CLEAR_COUNTERS_MASK   (1U << H264_CTRL_CLEAR_COUNTERS_SHIFT)

#define H264_CTRL_SOFT_RESET_SHIFT      1U
#define H264_CTRL_SOFT_RESET_MASK       (1U << H264_CTRL_SOFT_RESET_SHIFT)

#define H264_CTRL_QUIESCE_BUSY_SHIFT    2U
#define H264_CTRL_QUIESCE_BUSY_MASK     (1U << H264_CTRL_QUIESCE_BUSY_SHIFT)

/* Diagnostic Global Status Bits (Offset 0x00) */
#define H264_STATUS_CAVLC_FAULT_SHIFT   0U
#define H264_STATUS_CAVLC_FAULT_MASK    (1U << H264_STATUS_CAVLC_FAULT_SHIFT)

#define H264_STATUS_IQIT_FAULT_SHIFT    1U
#define H264_STATUS_IQIT_FAULT_MASK     (1U << H264_STATUS_IQIT_FAULT_SHIFT)

#define H264_STATUS_DEBLOCK_FAULT_SHIFT 2U
#define H264_STATUS_DEBLOCK_FAULT_MASK  (1U << H264_STATUS_DEBLOCK_FAULT_SHIFT)

#define H264_STATUS_DPB_FAULT_SHIFT     3U
#define H264_STATUS_DPB_FAULT_MASK      (1U << H264_STATUS_DPB_FAULT_SHIFT)

#define H264_STATUS_OUTFMT_FAULT_SHIFT  4U
#define H264_STATUS_OUTFMT_FAULT_MASK   (1U << H264_STATUS_OUTFMT_FAULT_SHIFT)

#define H264_STATUS_UNDERRUN_ACTIVE_SHIFT 5U
#define H264_STATUS_UNDERRUN_ACTIVE_MASK  (1U << H264_STATUS_UNDERRUN_ACTIVE_SHIFT)

#define H264_STATUS_QUIESCE_BUSY_SHIFT  6U
#define H264_STATUS_QUIESCE_BUSY_MASK   (1U << H264_STATUS_QUIESCE_BUSY_SHIFT)

#define H264_STATUS_WDOG_FAULT_SHIFT    7U
#define H264_STATUS_WDOG_FAULT_MASK     (1U << H264_STATUS_WDOG_FAULT_SHIFT)

#define H264_STATUS_ALL_FAULTS_MASK     0x1FU
#define H264_STATUS_ALL_FAULTS_V52_MASK (H264_STATUS_ALL_FAULTS_MASK | H264_STATUS_WDOG_FAULT_MASK)
#define H264_STATUS_ALL_FLAGS_MASK      0xFFU
#define H264_STATUS_UNDERRUN_MASK       (H264_STATUS_OUTFMT_FAULT_MASK | H264_STATUS_UNDERRUN_ACTIVE_MASK) /* 0x30 */

/* =========================================================================
 * AXI DMA MM2S Direct Register Offsets (AMD PG021 @ 0x00A0020000)
 * ========================================================================= */
#define AXI_DMA_REG_MM2S_DMACR          0x00U /* MM2S DMA Control Register */
#define AXI_DMA_REG_MM2S_DMASR          0x04U /* MM2S DMA Status Register */
#define AXI_DMA_REG_MM2S_SA             0x18U /* MM2S Source Physical Address [31:0] */
#define AXI_DMA_REG_MM2S_SA_MSB         0x1CU /* MM2S Source Physical Address [63:32] */
#define AXI_DMA_REG_MM2S_LENGTH         0x28U /* MM2S Transfer Length (Bytes) [25:0] */

/* DMACR Bits */
#define AXI_DMA_DMACR_RS                (1U << 0)  /* Run/Stop: 1=Run, 0=Stop */
#define AXI_DMA_DMACR_RESET             (1U << 2)  /* Soft Reset, self-clearing */
#define AXI_DMA_DMACR_IOC_IRQ_EN        (1U << 12) /* Interrupt On Complete Enable */
#define AXI_DMA_DMACR_ERR_IRQ_EN        (1U << 14) /* Error Interrupt Enable */

/* DMASR Bits (All 12 status bits decoded per PG021) */
#define AXI_DMA_DMASR_HALTED            (1U << 0)  /* 1=Halted, 0=Running */
#define AXI_DMA_DMASR_IDLE              (1U << 1)  /* 1=Idle (no active transfer), 0=Busy */
#define AXI_DMA_DMASR_SG_INCLD          (1U << 3)  /* 0=Direct Register Mode */
#define AXI_DMA_DMASR_ERR_INTERNAL      (1U << 4)  /* Internal DMA Error */
#define AXI_DMA_DMASR_ERR_SLAVE         (1U << 5)  /* Slave Response Error */
#define AXI_DMA_DMASR_ERR_DECODE        (1U << 6)  /* Address Decode Error */
#define AXI_DMA_DMASR_SG_INT_ERR        (1U << 8)  /* Scatter-Gather Internal Error */
#define AXI_DMA_DMASR_SG_SLV_ERR        (1U << 9)  /* Scatter-Gather Slave Error */
#define AXI_DMA_DMASR_SG_DEC_ERR        (1U << 10) /* Scatter-Gather Decode Error */
#define AXI_DMA_DMASR_IOC_IRQ           (1U << 12) /* Interrupt On Complete (W1C) */
#define AXI_DMA_DMASR_DLY_IRQ           (1U << 13) /* Delay Interrupt (W1C) */
#define AXI_DMA_DMASR_ERR_IRQ           (1U << 14) /* Error Interrupt (W1C) */

#define AXI_DMA_DMASR_ERR_ALL           (AXI_DMA_DMASR_ERR_INTERNAL | \
                                         AXI_DMA_DMASR_ERR_SLAVE    | \
                                         AXI_DMA_DMASR_ERR_DECODE   | \
                                         AXI_DMA_DMASR_SG_INT_ERR   | \
                                         AXI_DMA_DMASR_SG_SLV_ERR   | \
                                         AXI_DMA_DMASR_SG_DEC_ERR   | \
                                         AXI_DMA_DMASR_ERR_IRQ)

/* DMA Transfer Limits */
#define AXI_DMA_MAX_TRANSFER_LEN        0x03FFFFFFU /* 26-bit: 67,108,863 bytes = 64 MB - 1 byte */

/* =========================================================================
 * Video Timing Controller (VTC) Registers (AMD PG016 @ 0x00A0000000)
 * ========================================================================= */
#define VTC_REG_CTL                     0x00U /* Control Register */
#define VTC_REG_STATUS                  0x04U /* Status Register */
#define VTC_REG_ERROR                   0x08U /* Error Register */
#define VTC_REG_IRQ_EN                  0x0CU /* IRQ Enable Register */
#define VTC_REG_VERSION                 0x10U /* Version Identification */
#define VTC_REG_ACTIVE_SIZE             0x20U /* Active Video Size */

#define VTC_CTL_SW_ENABLE               (1U << 0)
#define VTC_CTL_GEN_ENABLE              (1U << 1)

/* =========================================================================
 * Clock Frequencies & Geometry
 * ========================================================================= */
#define H264_CORE_CLOCK_HZ              200000000.0  /* 200.000 MHz MMCM clk_core (v5.0) */
#define H264_PL_CLK0_HZ                  99990005.0  /* 99.990 MHz PS pl_clk0 */
#define H264_MEM_CLOCK_HZ               300120000.0  /* 300.120 MHz Si570 MIG UI clock */
#define H264_PIXEL_CLOCK_HZ             148514500.0  /* 148.515 MHz MMCM clk_pixel (1080p60) */

#define H264_1080P_CODED_WIDTH          1920U
#define H264_1080P_CODED_HEIGHT         1088U
#define H264_1080P_TOTAL_MBS            8160U        /* 120 * 68 macroblocks */
#define H264_MAX_CYCLES_PER_MB_30FPS    816U         /* 200MHz / (30fps * 8160MBs) = 816.99 */

/* =========================================================================
 * Strictly Aligned 32-bit Volatile Access Helpers
 * ========================================================================= */

/**
 * @brief Strictly aligned 32-bit volatile register read
 */
static inline uint32_t h264_reg_read32(const volatile void *base, uint32_t offset) {
    const volatile uint32_t *reg_ptr = (const volatile uint32_t *)((const volatile uint8_t *)base + offset);
    return *reg_ptr;
}

/**
 * @brief Strictly aligned 32-bit volatile register write
 */
static inline void h264_reg_write32(volatile void *base, uint32_t offset, uint32_t val) {
    volatile uint32_t *reg_ptr = (volatile uint32_t *)((volatile uint8_t *)base + offset);
    *reg_ptr = val;
}

#define H264_REG_READ32(base, offset)       h264_reg_read32((base), (offset))
#define H264_REG_WRITE32(base, offset, val) h264_reg_write32((base), (offset), (val))

#ifdef __cplusplus
}
#endif

#endif /* H264_REGS_H_ */
