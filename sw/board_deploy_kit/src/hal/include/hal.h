/**
 * @file hal.h
 * @brief Public Hardware Abstraction Layer (HAL) Interface for H.264 Decoder
 * Target: AMD Zynq UltraScale+ MPSoC ZCU102
 */

#ifndef HAL_H_
#define HAL_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "h264_regs.h"
#include "h264_dma.h"

/* Return Codes */
#define HAL_SUCCESS                 (0)
#define HAL_ERR_INVALID_PARAM       (-1)
#define HAL_ERR_OPEN                (-2)
#define HAL_ERR_MMAP                (-3)
#define HAL_ERR_TIMEOUT             (-4)
#define HAL_ERR_DMA                 (-5)
#define HAL_ERR_PROBE               (-6)
#define HAL_ERR_SYSFS               (-7)
#define HAL_ERR_NOT_INIT            (-8)

/* Active Backend Identification */
typedef enum {
    HAL_BACKEND_NONE = 0,
    HAL_BACKEND_HW   = 1,
    HAL_BACKEND_SIM  = 2
} hal_backend_t;

/* Telemetry & Diagnostic Snapshot */
typedef struct {
    uint32_t global_status;
    uint32_t cavlc_fault_code;
    uint32_t cavlc_fault_count;
    uint32_t iqit_fault_code;
    uint32_t iqit_fault_count;
    uint32_t deblock_fault_code;
    uint32_t deblock_fault_count;
    uint32_t dpb_fault_code;
    uint32_t dpb_fault_count;
    uint32_t outfmt_fault_code;
    uint32_t outfmt_fault_count;
    uint32_t underrun_repeat_count;
    uint32_t frame_counter;
    uint32_t mb_cycle_count_last;
    uint32_t magic_probe;
} hal_diag_snapshot_t;

/* Unified HAL Context */
typedef struct hal_context {
    hal_backend_t backend;
    uintptr_t     diag_base_phys;   /* 0x00A0010000 */
    uintptr_t     dma_base_phys;    /* 0x00A0020000 */
    volatile void *diag_vaddr;      /* Mapped or mock diagnostic aperture */
    volatile void *dma_vaddr;       /* Mapped or mock DMA aperture */
    uint64_t      buf_phys_addr;    /* Dynamically discovered or mock address */
    void         *buf_virt_addr;    /* Mapped or heap memory pointer */
    size_t        buf_size;         /* Discovered or allocated buffer size */
    int           udmabuf_fd;       /* /dev/udmabuf* fd (or -1 in SIM) */
    int           mem_fd;           /* /dev/mem fd (or -1 in SIM) */
    char          udmabuf_name[64]; /* Resolved u-dma-buf sysfs entry name */
    bool          phys_fallback;    /* True when /dev/mem --phys-addr fallback used */
    void         *priv;             /* Backend private state */
} hal_context_t;

/* Lifecycle Management */
int         hal_init(hal_context_t *ctx, hal_backend_t backend, const char *udmabuf_dev);
int         hal_init_hw_opts(hal_context_t *ctx, const char *udmabuf_dev,
                             uint64_t phys_addr_fallback, size_t fallback_size);
int         hal_init_hw_backend(hal_context_t *ctx, const char *udmabuf_dev,
                                uint64_t phys_addr_fallback, size_t fallback_size,
                                const char *mmio_backend_str);
int         hal_dma_buf_sync(hal_context_t *ctx, size_t offset, size_t size, int to_device);
void        hal_cleanup(hal_context_t *ctx);
void        hal_print_banner(const hal_context_t *ctx);
const char *hal_backend_name(hal_backend_t backend);

/* Register Access (Diagnostic Aperture 0x00A0010000) */
uint32_t    hal_reg_read(hal_context_t *ctx, uint32_t offset);
void        hal_reg_write(hal_context_t *ctx, uint32_t offset, uint32_t val);

/* Register Access (AXI DMA Aperture 0x00A0020000) */
uint32_t    hal_dma_reg_read(hal_context_t *ctx, uint32_t offset);
void        hal_dma_reg_write(hal_context_t *ctx, uint32_t offset, uint32_t val);

/* Hardware Operations */
int         hal_probe_magic(hal_context_t *ctx, uint32_t *magic_out);
int         hal_decoder_reset(hal_context_t *ctx);
int         hal_clear_counters(hal_context_t *ctx);
int         hal_dma_reset(hal_context_t *ctx);
int         hal_dma_transfer(hal_context_t *ctx, uint64_t phys_addr, size_t length, uint32_t timeout_ms);

/* Telemetry & Diagnostics */
int         hal_read_diag(hal_context_t *ctx, hal_diag_snapshot_t *diag);
void        hal_print_diag(const hal_diag_snapshot_t *diag);

/* System Diagnostics & Utilities (h264_diag.c) */
void        hal_diag_dump_system(void);
void        hal_diag_dump_decoded_registers(const hal_diag_snapshot_t *diag);
int         hal_verify_pl_clocks(bool verbose);
int         hal_unisolate_fpga_bridges(bool verbose);
int         hal_diag_install_sigbus_handler(void);
void        hal_diag_set_bus_context(void *diag_vaddr, void *dma_vaddr, void *buf_vaddr,
                                     uintptr_t buf_phys, size_t buf_size);
void        hal_diag_set_last_op(const char *op);

/* Fault Name Helpers */
const char *hal_cavlc_fault_name(uint32_t code);
const char *hal_iqit_fault_name(uint32_t code);
const char *hal_deblock_fault_name(uint32_t code);
const char *hal_dpb_fault_name(uint32_t code);
const char *hal_outfmt_fault_name(uint32_t code);

#ifdef __cplusplus
}
#endif

#endif /* HAL_H_ */
