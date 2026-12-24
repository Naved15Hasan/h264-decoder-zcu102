/**
 * @file h264_dma.c
 * @brief AMD PG021 Compliant AXI DMA MM2S Direct Register Controller Implementation
 * Target: AMD Zynq UltraScale+ MPSoC ZCU102
 */

#include "h264_dma.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

static const uint8_t g_h264_tail_framing[H264_TAIL_FRAMING_LEN] = {
    0x00, 0x00, 0x00, 0x00, /* 4 trailing zeros to flush state.zeros */
    0x01,                   /* Start code prefix byte: forces state.eof = true */
    0x00, 0x00, 0x00,       /* 3 trailing zeros for empty NAL */
    0x01,                   /* Start code prefix byte: hits empty NAL check */
    0x00                    /* Final delimiter byte with TLAST asserted */
};

int h264_dma_soft_reset(volatile void *dma_vaddr) {
    if (!dma_vaddr) return DMA_ERR_NULL_PARAM;

    /* 1. Assert Soft Reset on DMA */
    h264_reg_write32(dma_vaddr, AXI_DMA_REG_MM2S_DMACR, AXI_DMA_DMACR_RESET);

    /* 2. Poll until Reset bit self-clears */
    uint32_t elapsed_us = 0;
    while (elapsed_us < (AXI_DMA_RESET_TIMEOUT_MS * 1000)) {
        uint32_t cr = h264_reg_read32(dma_vaddr, AXI_DMA_REG_MM2S_DMACR);
        if (!(cr & AXI_DMA_DMACR_RESET)) {
            /* Reset complete; Halted bit is expected to be 1 per PG021 */
            return DMA_SUCCESS;
        }
        usleep(10);
        elapsed_us += 10;
    }

    return DMA_ERR_RESET_TIMEOUT;
}

int h264_dma_start(volatile void *dma_vaddr) {
    if (!dma_vaddr) return DMA_ERR_NULL_PARAM;

    /* 1. Set RS = 1 to enter Running state */
    uint32_t cr = h264_reg_read32(dma_vaddr, AXI_DMA_REG_MM2S_DMACR);
    cr |= AXI_DMA_DMACR_RS;
    h264_reg_write32(dma_vaddr, AXI_DMA_REG_MM2S_DMACR, cr);

    /* 2. Verify Halted bit clears to 0 */
    uint32_t elapsed_us = 0;
    while (elapsed_us < (AXI_DMA_RUN_TIMEOUT_MS * 1000)) {
        uint32_t sr = h264_reg_read32(dma_vaddr, AXI_DMA_REG_MM2S_DMASR);
        if (!(sr & AXI_DMA_DMASR_HALTED)) {
            return DMA_SUCCESS;
        }
        usleep(10);
        elapsed_us += 10;
    }

    return DMA_ERR_START_TIMEOUT;
}

int h264_dma_stop(volatile void *dma_vaddr) {
    if (!dma_vaddr) return DMA_ERR_NULL_PARAM;

    uint32_t cr = h264_reg_read32(dma_vaddr, AXI_DMA_REG_MM2S_DMACR);
    cr &= ~AXI_DMA_DMACR_RS;
    h264_reg_write32(dma_vaddr, AXI_DMA_REG_MM2S_DMACR, cr);

    return DMA_SUCCESS;
}

int h264_dma_submit_transfer(volatile void *dma_vaddr, uint64_t phys_addr, size_t length) {
    if (!dma_vaddr) return DMA_ERR_NULL_PARAM;
    if (length == 0 || length > AXI_DMA_MAX_TRANSFER_LEN) return DMA_ERR_LENGTH_EXCEEDED;

    /* 1. Ensure DMA is not halted */
    uint32_t sr = h264_reg_read32(dma_vaddr, AXI_DMA_REG_MM2S_DMASR);
    if (sr & AXI_DMA_DMASR_HALTED) {
        int rc = h264_dma_start(dma_vaddr);
        if (rc != DMA_SUCCESS) return rc;
    }

    /* 2. Program 64-bit Source Address */
    h264_reg_write32(dma_vaddr, AXI_DMA_REG_MM2S_SA, (uint32_t)(phys_addr & 0xFFFFFFFFULL));
    h264_reg_write32(dma_vaddr, AXI_DMA_REG_MM2S_SA_MSB, (uint32_t)((phys_addr >> 32) & 0xFFFFFFFFULL));

    /* 3. Program Transfer Length to start transfer */
    h264_reg_write32(dma_vaddr, AXI_DMA_REG_MM2S_LENGTH, (uint32_t)length);

    return DMA_SUCCESS;
}

int h264_dma_wait_completion(volatile void *dma_vaddr, uint32_t timeout_ms, uint32_t *final_dmasr) {
    if (!dma_vaddr) return DMA_ERR_NULL_PARAM;

    /* Spin-wait briefly (up to 50 us) for transfer to confirm started:
     * Either IOC_IRQ is already set, or the engine transitions out of IDLE (busy state).
     * This avoids prematurely accepting IDLE on cycle 0 before the hardware core
     * has had a chance to clear IDLE after writing MM2S_LENGTH. */
    uint32_t spin_us = 0;
    while (spin_us < 50) {
        uint32_t sr = h264_reg_read32(dma_vaddr, AXI_DMA_REG_MM2S_DMASR);
        if (sr & AXI_DMA_DMASR_IOC_IRQ) break;
        if (!(sr & AXI_DMA_DMASR_IDLE)) break;
        usleep(10);
        spin_us += 10;
    }

    uint32_t elapsed_ms = 0;
    while (elapsed_ms < timeout_ms) {
        uint32_t sr = h264_reg_read32(dma_vaddr, AXI_DMA_REG_MM2S_DMASR);
        if (final_dmasr) *final_dmasr = sr;

        /* Check for Hardware Errors */
        if (sr & AXI_DMA_DMASR_ERR_ALL) {
            return DMA_ERR_HARDWARE_FAULT;
        }

        /* Check for Transfer Completion */
        if ((sr & AXI_DMA_DMASR_IOC_IRQ) || (sr & AXI_DMA_DMASR_IDLE)) {
            /* Clear IOC_IRQ via Write-1-to-Clear */
            if (sr & AXI_DMA_DMASR_IOC_IRQ) {
                h264_reg_write32(dma_vaddr, AXI_DMA_REG_MM2S_DMASR, AXI_DMA_DMASR_IOC_IRQ);
            }
            return DMA_SUCCESS;
        }

        usleep(1000); /* 1 ms poll interval */
        elapsed_ms++;
    }

    return DMA_ERR_TRANSFER_TIMEOUT;
}

void h264_dma_decode_dmasr(uint32_t sr, char *buf, size_t bufsz) {
    if (!buf || bufsz == 0) return;
    snprintf(buf, bufsz,
        "DMASR=0x%08X: [%s] [%s] [%s] [Err: Int=%d Slv=%d Dec=%d SG_Int=%d SG_Slv=%d SG_Dec=%d ErrIrq=%d] [Irq: IOC=%d Dly=%d]",
        sr,
        (sr & AXI_DMA_DMASR_HALTED)     ? "HALTED" : "RUNNING",
        (sr & AXI_DMA_DMASR_IDLE)       ? "IDLE"   : "BUSY",
        (sr & AXI_DMA_DMASR_SG_INCLD)   ? "SG_MODE": "DIRECT_REG",
        (sr & AXI_DMA_DMASR_ERR_INTERNAL) ? 1 : 0,
        (sr & AXI_DMA_DMASR_ERR_SLAVE)    ? 1 : 0,
        (sr & AXI_DMA_DMASR_ERR_DECODE)   ? 1 : 0,
        (sr & AXI_DMA_DMASR_SG_INT_ERR)   ? 1 : 0,
        (sr & AXI_DMA_DMASR_SG_SLV_ERR)   ? 1 : 0,
        (sr & AXI_DMA_DMASR_SG_DEC_ERR)   ? 1 : 0,
        (sr & AXI_DMA_DMASR_ERR_IRQ)      ? 1 : 0,
        (sr & AXI_DMA_DMASR_IOC_IRQ)      ? 1 : 0,
        (sr & AXI_DMA_DMASR_DLY_IRQ)      ? 1 : 0
    );
}

void h264_dma_decode_status(uint32_t sr, char *buf, size_t bufsz) {
    h264_dma_decode_dmasr(sr, buf, bufsz);
}

void h264_dma_print_status(uint32_t sr) {
    char decoded[256];
    h264_dma_decode_dmasr(sr, decoded, sizeof(decoded));
    printf("%s\n", decoded);
}

void *mmio_safe_memcpy(void *dst, const void *src, size_t n) {
    if (!dst || !src || n == 0) return dst;
    volatile uint8_t *d = (volatile uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;

    /* Align destination to 8-byte boundary with byte stores (zero BUS_ADRALN on ARM64 O_SYNC) */
    while (n > 0 && (((uintptr_t)d & 7U) != 0U)) {
        *d++ = *s++;
        n--;
    }

    /* Aligned 64-bit stores for the bulk body */
    while (n >= 8U) {
        uint64_t word = 0ULL;
        memcpy(&word, s, sizeof(word));
        *(volatile uint64_t *)d = word;
        d += 8;
        s += 8;
        n -= 8;
    }

    /* Trailing tail bytes */
    while (n > 0) {
        *d++ = *s++;
        n--;
    }

#if defined(__aarch64__)
    __asm__ volatile("dmb oshst" ::: "memory");
#endif
    return dst;
}

int h264_dma_append_tail_framing(void *buf_virt, size_t file_size, size_t max_buf_size, size_t *out_dma_len) {
    if (!buf_virt || !out_dma_len) return -1;
    if (file_size + H264_TAIL_FRAMING_LEN > max_buf_size) {
        return -2; /* Buffer overflow */
    }

    mmio_safe_memcpy((uint8_t *)buf_virt + file_size, g_h264_tail_framing, H264_TAIL_FRAMING_LEN);
    *out_dma_len = file_size + H264_TAIL_FRAMING_LEN;
    return 0;
}
