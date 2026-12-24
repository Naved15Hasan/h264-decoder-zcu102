/**
 * @file h264_dma.h
 * @brief AMD PG021 Compliant AXI DMA MM2S Direct Register Controller
 * Target: AMD Zynq UltraScale+ MPSoC ZCU102
 */

#ifndef H264_DMA_H_
#define H264_DMA_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "h264_regs.h"

/* Return Codes */
#define DMA_SUCCESS                  0
#define DMA_ERR_NULL_PARAM          -1
#define DMA_ERR_RESET_TIMEOUT       -2
#define DMA_ERR_START_TIMEOUT       -3
#define DMA_ERR_LENGTH_EXCEEDED     -4
#define DMA_ERR_TRANSFER_TIMEOUT    -5
#define DMA_ERR_HARDWARE_FAULT      -6

/* Timeouts */
#define AXI_DMA_RESET_TIMEOUT_MS    10U
#define AXI_DMA_RUN_TIMEOUT_MS      10U
#define AXI_DMA_DEFAULT_TIMEOUT_MS  5000U

/* End-of-Stream Tail Framing */
#define H264_TAIL_FRAMING_LEN       10U
#define H264_DMA_TAIL_FRAMING_LEN   H264_TAIL_FRAMING_LEN

/* Function Prototypes */

/**
 * @brief Perform soft reset of AXI DMA MM2S engine and verify self-clearing.
 */
int  h264_dma_soft_reset(volatile void *dma_vaddr);

/**
 * @brief Bring AXI DMA MM2S out of halted state by setting Run/Stop (RS=1).
 */
int  h264_dma_start(volatile void *dma_vaddr);

/**
 * @brief Stop AXI DMA MM2S engine (RS=0).
 */
int  h264_dma_stop(volatile void *dma_vaddr);

/**
 * @brief Program 64-bit source address and transfer length to initiate DMA MM2S transfer.
 */
int  h264_dma_submit_transfer(volatile void *dma_vaddr, uint64_t phys_addr, size_t length);

/**
 * @brief Poll for transfer completion (IOC_IRQ or IDLE) with timeout in milliseconds.
 */
int  h264_dma_wait_completion(volatile void *dma_vaddr, uint32_t timeout_ms, uint32_t *final_dmasr);

/**
 * @brief Decode all 12 status bits of DMASR into human-readable string buffer.
 */
void h264_dma_decode_dmasr(uint32_t sr, char *buf, size_t bufsz);

/**
 * @brief Alias for h264_dma_decode_dmasr()
 */
void h264_dma_decode_status(uint32_t sr, char *buf, size_t bufsz);

/**
 * @brief Print decoded DMASR to stdout.
 */
void h264_dma_print_status(uint32_t sr);

/**
 * @brief Alignment-safe memory copy targeting MMIO / O_SYNC / Write-Combine regions
 *        (prevents ARM64 SIGBUS BUS_ADRALN caused by SIMD/unaligned libc memcpy).
 */
void *mmio_safe_memcpy(void *dst, const void *src, size_t n);

/**
 * @brief Append the canonical 10-byte EOS tail framing sequence to buffer.
 * Sequence: [0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00]
 */
int  h264_dma_append_tail_framing(void *buf_virt, size_t file_size, size_t max_buf_size, size_t *out_dma_len);

#ifdef __cplusplus
}
#endif

#endif /* H264_DMA_H_ */
