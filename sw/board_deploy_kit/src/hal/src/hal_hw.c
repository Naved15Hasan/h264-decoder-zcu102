/**
 * @file hal_hw.c
 * @brief Hardware Backend Implementation for H.264 HAL
 * Target: AMD Zynq UltraScale+ MPSoC ZCU102 (XCZU9EG)
 *
 * NOTE: This file is compiled EXCLUSIVELY into hardware targets.
 * It contains ZERO simulation code, mock engines, or simulation symbols.
 */

#define _GNU_SOURCE
#include "hal.h"
#include "../../zcu102_mmio.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>

typedef struct {
    zcu102_mmio_backend_t backend_mode;
    zcu102_mmio_region_t  diag_reg;
    zcu102_mmio_region_t  dma_reg;
    zcu102_mmio_region_t  buf_reg;
} hal_hw_priv_t;

const char *hal_backend_name(hal_backend_t backend) {
    switch (backend) {
        case HAL_BACKEND_HW:  return "HARDWARE (ZCU102 MPSoC)";
        case HAL_BACKEND_SIM: return "SIMULATION (POSIX Mock)";
        default:              return "NONE";
    }
}

static const char *get_udmabuf_sysfs_root(void) {
    const char *env = getenv("U_DMABUF_SYSFS_ROOT");
    return (env && env[0]) ? env : "/sys/class/u-dma-buf";
}

static int write_sysfs_str(const char *path, const char *val) {
    FILE *fp = fopen(path, "w");
    if (!fp) return -1;
    int rc = (fputs(val, fp) >= 0) ? 0 : -1;
    if (fclose(fp) != 0) rc = -1;
    return rc;
}

int hal_dma_buf_sync(hal_context_t *ctx, size_t offset, size_t size, int to_device) {
    if (!ctx || ctx->backend != HAL_BACKEND_HW) return HAL_ERR_INVALID_PARAM;
    if (ctx->phys_fallback || ctx->udmabuf_name[0] == '\0') return HAL_SUCCESS;
    if (size == 0 || offset + size > ctx->buf_size) return HAL_ERR_INVALID_PARAM;

    const char *root = get_udmabuf_sysfs_root();
    char path[320], buf[64];
    snprintf(path, sizeof(path), "%s/%s/sync_offset", root, ctx->udmabuf_name);
    snprintf(buf, sizeof(buf), "%zu", offset);
    if (write_sysfs_str(path, buf) != 0) return HAL_SUCCESS; /* Kernel driver without sync attrs */

    snprintf(path, sizeof(path), "%s/%s/sync_size", root, ctx->udmabuf_name);
    snprintf(buf, sizeof(buf), "%zu", size);
    (void)write_sysfs_str(path, buf);

    snprintf(path, sizeof(path), "%s/%s/sync_direction", root, ctx->udmabuf_name);
    (void)write_sysfs_str(path, to_device ? "1" : "2");

    snprintf(path, sizeof(path), "%s/%s/%s", root, ctx->udmabuf_name,
             to_device ? "sync_for_device" : "sync_for_cpu");
    if (write_sysfs_str(path, "1") != 0) return HAL_ERR_SYSFS;
    return HAL_SUCCESS;
}

int hal_init_hw_backend(hal_context_t *ctx, const char *udmabuf_dev,
                        uint64_t phys_addr_fallback, size_t fallback_size,
                        const char *mmio_backend_str) {
    hal_hw_priv_t *priv;
    zcu102_mmio_backend_t mmio_mode = zcu102_mmio_env_backend(ZCU102_MMIO_AUTO);

    if (!ctx) return HAL_ERR_INVALID_PARAM;
    if (mmio_backend_str && mmio_backend_str[0]) {
        if (zcu102_mmio_parse_backend(mmio_backend_str, &mmio_mode) != 0) {
            fprintf(stderr, "[HAL_HW] Invalid MMIO backend '%s' (expected auto|uio|devmem)\n",
                    mmio_backend_str);
            return HAL_ERR_INVALID_PARAM;
        }
    }

    memset(ctx, 0, sizeof(*ctx));
    ctx->backend = HAL_BACKEND_HW;
    ctx->diag_base_phys = H264_DIAG_BASE_PHYS;
    ctx->dma_base_phys  = H264_DMA_BASE_PHYS;
    ctx->udmabuf_fd     = -1;
    ctx->mem_fd         = -1;

    priv = (hal_hw_priv_t *)calloc(1, sizeof(hal_hw_priv_t));
    if (!priv) return HAL_ERR_MMAP;
    priv->backend_mode = mmio_mode;
    priv->diag_reg.fd = -1;
    priv->dma_reg.fd  = -1;
    priv->buf_reg.fd  = -1;
    ctx->priv = priv;

    hal_diag_set_last_op("INSTALL_SIGBUS_HANDLER");
    if (hal_diag_install_sigbus_handler() < 0) {
        fprintf(stderr, "[HAL_HW] Warning: Could not install SIGBUS handler (%s)\n", strerror(errno));
    }

    /* 1. Discover and Map u-dma-buf (or explicit --phys-addr /dev/mem fallback) */
    hal_diag_set_last_op("DISCOVER_UDMABUF");
    const char *dev_name = (udmabuf_dev && udmabuf_dev[0]) ? udmabuf_dev : "udmabuf0";
    snprintf(ctx->udmabuf_name, sizeof(ctx->udmabuf_name), "%s", dev_name);
    const char *sysfs_root = get_udmabuf_sysfs_root();
    const char *dev_root = getenv("U_DMABUF_DEV_ROOT");
    char sysfs_p_path[320], sysfs_s_path[320], dev_node[256];
    if (!dev_root || !dev_root[0]) dev_root = "/dev";
    snprintf(sysfs_p_path, sizeof(sysfs_p_path), "%s/%s/phys_addr", sysfs_root, dev_name);
    snprintf(sysfs_s_path, sizeof(sysfs_s_path), "%s/%s/size", sysfs_root, dev_name);
    snprintf(dev_node, sizeof(dev_node), "%s/%s", dev_root, dev_name);

    FILE *p_fp = fopen(sysfs_p_path, "r");
    FILE *s_fp = fopen(sysfs_s_path, "r");
    if (p_fp && s_fp) {
        char p_buf[64] = {0}, s_buf[64] = {0};
        bool read_ok = (fgets(p_buf, sizeof(p_buf), p_fp) != NULL) &&
                       (fgets(s_buf, sizeof(s_buf), s_fp) != NULL);
        fclose(p_fp);
        fclose(s_fp);
        if (!read_ok) { hal_cleanup(ctx); return HAL_ERR_SYSFS; }

        ctx->buf_phys_addr = strtoull(p_buf, NULL, 0);
        ctx->buf_size      = (size_t)strtoull(s_buf, NULL, 0);
        if (ctx->buf_phys_addr == 0 || ctx->buf_size == 0) {
            fprintf(stderr, "[HAL_HW] Invalid u-dma-buf parameters (phys=0x%016llX, size=%zu)\n",
                    (unsigned long long)ctx->buf_phys_addr, ctx->buf_size);
            hal_cleanup(ctx);
            return HAL_ERR_SYSFS;
        }

        ctx->udmabuf_fd = open(dev_node, O_RDWR | O_SYNC);
        if (ctx->udmabuf_fd < 0) {
            fprintf(stderr, "[HAL_HW] Failed to open %s (errno %d: %s)\n", dev_node, errno, strerror(errno));
            hal_cleanup(ctx);
            return HAL_ERR_OPEN;
        }

        ctx->buf_virt_addr = mmap(NULL, ctx->buf_size, PROT_READ | PROT_WRITE, MAP_SHARED, ctx->udmabuf_fd, 0);
        if (ctx->buf_virt_addr == MAP_FAILED || !ctx->buf_virt_addr) {
            fprintf(stderr, "[HAL_HW] Failed to mmap %s of size %zu (errno %d: %s)\n",
                    dev_node, ctx->buf_size, errno, strerror(errno));
            ctx->buf_virt_addr = NULL;
            hal_cleanup(ctx);
            return HAL_ERR_MMAP;
        }
    } else {
        if (p_fp) fclose(p_fp);
        if (s_fp) fclose(s_fp);
        if (phys_addr_fallback == 0ULL) {
            fprintf(stderr, "[HAL_HW] Failed to discover u-dma-buf attributes via sysfs (%s, %s)\n",
                    sysfs_p_path, sysfs_s_path);
            fprintf(stderr, "Hint: Load u-dma-buf overlay/module or pass explicit --phys-addr <hex> (never 0x70000000 hardcode).\n");
            hal_cleanup(ctx);
            return HAL_ERR_SYSFS;
        }
        ctx->phys_fallback = true;
        ctx->buf_phys_addr = phys_addr_fallback;
        ctx->buf_size      = (fallback_size > 0) ? fallback_size : (4U * 1024U * 1024U);
        hal_diag_set_last_op("MMAP_PHYS_FALLBACK");
        if (zcu102_mmio_map(&priv->buf_reg, "DDR_BUF", ctx->buf_phys_addr, ctx->buf_size,
                            ZCU102_MMIO_DEVMEM, &ctx->mem_fd, false) != 0) {
            hal_cleanup(ctx);
            return HAL_ERR_MMAP;
        }
        ctx->buf_virt_addr = (void *)(uintptr_t)priv->buf_reg.virt;
    }

    /* 2. Map Diagnostic Aperture (0x00A0010000) via UIO or /dev/mem */
    hal_diag_set_last_op("MMAP_DIAG_REGS");
    if (zcu102_mmio_map(&priv->diag_reg, "DIAG", ctx->diag_base_phys, H264_DIAG_SPAN,
                        priv->backend_mode, &ctx->mem_fd, false) != 0) {
        fprintf(stderr, "[HAL_HW] Failed to map Diagnostics aperture at 0x%08lX\n",
                (unsigned long)ctx->diag_base_phys);
        hal_cleanup(ctx);
        return HAL_ERR_MMAP;
    }
    ctx->diag_vaddr = priv->diag_reg.virt;

    /* 3. Map AXI DMA MM2S Aperture (0x00A0020000) via UIO or /dev/mem */
    hal_diag_set_last_op("MMAP_DMA_REGS");
    if (zcu102_mmio_map(&priv->dma_reg, "DMA", ctx->dma_base_phys, H264_DMA_SPAN,
                        priv->backend_mode, &ctx->mem_fd, false) != 0) {
        fprintf(stderr, "[HAL_HW] Failed to map AXI DMA aperture at 0x%08lX\n",
                (unsigned long)ctx->dma_base_phys);
        hal_cleanup(ctx);
        return HAL_ERR_MMAP;
    }
    ctx->dma_vaddr = priv->dma_reg.virt;

    /* Register context with SIGBUS handler */
    hal_diag_set_bus_context((void *)ctx->diag_vaddr, (void *)ctx->dma_vaddr,
                             ctx->buf_virt_addr, (uintptr_t)ctx->buf_phys_addr, ctx->buf_size);

    /* 4. Un-isolate FPGA Bridges */
    hal_diag_set_last_op("UNISOLATE_BRIDGES");
    hal_unisolate_fpga_bridges(false);

    /* 5. Verify PL Clocks */
    hal_diag_set_last_op("VERIFY_PL_CLOCKS");
    if (hal_verify_pl_clocks(false) != 0) {
        fprintf(stderr, "[HAL_HW] Warning: PL clock check did not clear tolerance.\n");
    }

    hal_diag_set_last_op("READY");
    return HAL_SUCCESS;
}

int hal_init_hw_opts(hal_context_t *ctx, const char *udmabuf_dev,
                     uint64_t phys_addr_fallback, size_t fallback_size) {
    return hal_init_hw_backend(ctx, udmabuf_dev, phys_addr_fallback, fallback_size, NULL);
}

int hal_init(hal_context_t *ctx, hal_backend_t backend, const char *udmabuf_dev) {
    if (backend != HAL_BACKEND_HW) return HAL_ERR_INVALID_PARAM;
    return hal_init_hw_opts(ctx, udmabuf_dev, 0ULL, 0);
}

void hal_cleanup(hal_context_t *ctx) {
    hal_hw_priv_t *priv;
    if (!ctx || ctx->backend != HAL_BACKEND_HW) return;

    priv = (hal_hw_priv_t *)ctx->priv;
    hal_diag_set_last_op("CLEANUP");
    if (ctx->dma_vaddr) {
        h264_dma_stop(ctx->dma_vaddr);
        ctx->dma_vaddr = NULL;
    }
    ctx->diag_vaddr = NULL;

    if (priv) {
        zcu102_mmio_unmap(&priv->dma_reg);
        zcu102_mmio_unmap(&priv->diag_reg);
        if (ctx->phys_fallback) {
            zcu102_mmio_unmap(&priv->buf_reg);
            ctx->buf_virt_addr = NULL;
        }
        free(priv);
        ctx->priv = NULL;
    }

    if (ctx->mem_fd >= 0) {
        close(ctx->mem_fd);
        ctx->mem_fd = -1;
    }

    if (ctx->buf_virt_addr) {
        munmap(ctx->buf_virt_addr, ctx->buf_size);
        ctx->buf_virt_addr = NULL;
    }

    if (ctx->udmabuf_fd >= 0) {
        close(ctx->udmabuf_fd);
        ctx->udmabuf_fd = -1;
    }

    hal_diag_set_bus_context(NULL, NULL, NULL, 0, 0);
    ctx->backend = HAL_BACKEND_NONE;
}

void hal_print_banner(const hal_context_t *ctx) {
    const hal_hw_priv_t *priv = ctx ? (const hal_hw_priv_t *)ctx->priv : NULL;
    const char *diag_src = (priv && priv->diag_reg.source[0]) ? priv->diag_reg.source : "/dev/mem";
    const char *dma_src  = (priv && priv->dma_reg.source[0])  ? priv->dma_reg.source  : "/dev/mem";
    printf("================================================================================\n");
    printf("[HAL] ACTIVE BACKEND: HARDWARE (ZCU102 MPSoC)\n");
    printf("[HAL] Register Access  : mode=%s (DIAG=%s, DMA=%s)\n",
           priv ? zcu102_mmio_backend_name(priv->backend_mode) : "auto", diag_src, dma_src);
    printf("[HAL]   - Diagnostics  : Phys 0x%010lX -> Virt %p via %s (Span: 64 KB)\n",
           (unsigned long)ctx->diag_base_phys, (void *)ctx->diag_vaddr, diag_src);
    printf("[HAL]   - AXI DMA MM2S : Phys 0x%010lX -> Virt %p via %s (Span: 64 KB)\n",
           (unsigned long)ctx->dma_base_phys, (void *)ctx->dma_vaddr, dma_src);
    printf("[HAL] Buffer Subsystem : %s (/dev/%s)\n",
           ctx->phys_fallback ? "phys_addr fallback" : "u-dma-buf",
           ctx->udmabuf_name[0] ? ctx->udmabuf_name : "udmabuf0");
    printf("[HAL]   - Buffer Phys  : 0x%016llX\n", (unsigned long long)ctx->buf_phys_addr);
    printf("[HAL]   - Buffer Virt  : %p (Size: %zu MB, Write-Combine / Normal-NC)\n",
           ctx->buf_virt_addr, ctx->buf_size / (1024 * 1024));
    printf("================================================================================\n");
}

uint32_t hal_reg_read(hal_context_t *ctx, uint32_t offset) {
    if (!ctx || !ctx->diag_vaddr) return 0xFFFFFFFFU;
    hal_diag_set_last_op("REG_READ");
    return h264_reg_read32(ctx->diag_vaddr, offset);
}

void hal_reg_write(hal_context_t *ctx, uint32_t offset, uint32_t val) {
    if (!ctx || !ctx->diag_vaddr) return;
    hal_diag_set_last_op("REG_WRITE");
    h264_reg_write32(ctx->diag_vaddr, offset, val);
}

uint32_t hal_dma_reg_read(hal_context_t *ctx, uint32_t offset) {
    if (!ctx || !ctx->dma_vaddr) return 0xFFFFFFFFU;
    hal_diag_set_last_op("DMA_REG_READ");
    return h264_reg_read32(ctx->dma_vaddr, offset);
}

void hal_dma_reg_write(hal_context_t *ctx, uint32_t offset, uint32_t val) {
    if (!ctx || !ctx->dma_vaddr) return;
    hal_diag_set_last_op("DMA_REG_WRITE");
    h264_reg_write32(ctx->dma_vaddr, offset, val);
}

int hal_probe_magic(hal_context_t *ctx, uint32_t *magic_out) {
    if (!ctx || !ctx->diag_vaddr) return HAL_ERR_NOT_INIT;
    hal_diag_set_last_op("PROBE_MAGIC_0x3C");
    uint32_t val = h264_reg_read32(ctx->diag_vaddr, H264_REG_UNMAPPED_TEST);
    if (magic_out) *magic_out = val;
    return (val == H264_MAGIC_PRESENCE) ? HAL_SUCCESS : HAL_ERR_PROBE;
}

int hal_decoder_reset(hal_context_t *ctx) {
    if (!ctx || !ctx->diag_vaddr) return HAL_ERR_NOT_INIT;
    hal_diag_set_last_op("DECODER_SOFT_RESET");
    /* F11: Write soft-reset request and wait for PL quiesce engine (bit 2)
     * to drain all in-flight AXI DPB/OutFmt transactions before deasserting. */
    h264_reg_write32(ctx->diag_vaddr, H264_REG_CONTROL, H264_CTRL_SOFT_RESET_MASK);
    for (int poll = 0; poll < 500; poll++) {
        usleep(100);
        uint32_t ctrl = h264_reg_read32(ctx->diag_vaddr, H264_REG_CONTROL);
        if ((ctrl & H264_CTRL_QUIESCE_BUSY_MASK) == 0U) break;
    }
    h264_reg_write32(ctx->diag_vaddr, H264_REG_CONTROL, 0);
    usleep(100);
    return HAL_SUCCESS;
}

int hal_clear_counters(hal_context_t *ctx) {
    if (!ctx || !ctx->diag_vaddr) return HAL_ERR_NOT_INIT;
    hal_diag_set_last_op("CLEAR_COUNTERS");
    h264_reg_write32(ctx->diag_vaddr, H264_REG_CONTROL, H264_CTRL_CLEAR_COUNTERS_MASK);
    usleep(100);
    h264_reg_write32(ctx->diag_vaddr, H264_REG_CONTROL, 0);
    usleep(100);
    return HAL_SUCCESS;
}

static void log_dma_failure(volatile void *dma_vaddr, const char *phase, uint32_t sr, bool timed_out) {
    if (sr == 0 && dma_vaddr) {
        sr = h264_reg_read32(dma_vaddr, AXI_DMA_REG_MM2S_DMASR);
    }
    char decoded[256];
    h264_dma_decode_dmasr(sr, decoded, sizeof(decoded));
    fprintf(stderr,
            "[HAL_DMA] %s failed | %s | Halted=%u Idle=%u DMAIntErr=%u DMASlvErr=%u DMADecErr=%u Timeout=%u\n",
            phase, decoded,
            (sr & AXI_DMA_DMASR_HALTED)       ? 1U : 0U,
            (sr & AXI_DMA_DMASR_IDLE)         ? 1U : 0U,
            (sr & AXI_DMA_DMASR_ERR_INTERNAL) ? 1U : 0U,
            (sr & AXI_DMA_DMASR_ERR_SLAVE)    ? 1U : 0U,
            (sr & AXI_DMA_DMASR_ERR_DECODE)   ? 1U : 0U,
            timed_out ? 1U : 0U);
}

int hal_dma_reset(hal_context_t *ctx) {
    if (!ctx || !ctx->dma_vaddr) return HAL_ERR_NOT_INIT;
    hal_diag_set_last_op("DMA_RESET");
    int rc = h264_dma_soft_reset(ctx->dma_vaddr);
    if (rc != DMA_SUCCESS) {
        log_dma_failure(ctx->dma_vaddr, "soft_reset", 0U, rc == DMA_ERR_RESET_TIMEOUT);
        return HAL_ERR_DMA;
    }
    rc = h264_dma_start(ctx->dma_vaddr);
    if (rc != DMA_SUCCESS) {
        log_dma_failure(ctx->dma_vaddr, "start", 0U, rc == DMA_ERR_START_TIMEOUT);
        return HAL_ERR_DMA;
    }
    return HAL_SUCCESS;
}

int hal_dma_transfer(hal_context_t *ctx, uint64_t phys_addr, size_t length, uint32_t timeout_ms) {
    if (!ctx || !ctx->dma_vaddr) return HAL_ERR_NOT_INIT;
    if (length == 0 || length > AXI_DMA_MAX_TRANSFER_LEN) return HAL_ERR_INVALID_PARAM;
    hal_diag_set_last_op("DMA_TRANSFER");
    int rc = h264_dma_submit_transfer(ctx->dma_vaddr, phys_addr, length);
    if (rc == DMA_ERR_LENGTH_EXCEEDED) return HAL_ERR_INVALID_PARAM;
    if (rc != DMA_SUCCESS) {
        log_dma_failure(ctx->dma_vaddr, "submit_transfer", 0U, rc == DMA_ERR_START_TIMEOUT);
        return HAL_ERR_DMA;
    }

    uint32_t final_sr = 0;
    rc = h264_dma_wait_completion(ctx->dma_vaddr, timeout_ms, &final_sr);
    if (rc == DMA_ERR_TRANSFER_TIMEOUT) {
        log_dma_failure(ctx->dma_vaddr, "wait_completion", final_sr, true);
        return HAL_ERR_TIMEOUT;
    }
    if (rc != DMA_SUCCESS) {
        log_dma_failure(ctx->dma_vaddr, "wait_completion", final_sr, false);
        return HAL_ERR_DMA;
    }
    return HAL_SUCCESS;
}

int hal_read_diag(hal_context_t *ctx, hal_diag_snapshot_t *diag) {
    if (!ctx || !ctx->diag_vaddr || !diag) return HAL_ERR_NOT_INIT;
    hal_diag_set_last_op("READ_DIAG_SNAPSHOT");

    diag->global_status        = h264_reg_read32(ctx->diag_vaddr, H264_REG_GLOBAL_STATUS);
    diag->cavlc_fault_code     = h264_reg_read32(ctx->diag_vaddr, H264_REG_CAVLC_FAULT_CODE) & 0x0FU;
    diag->cavlc_fault_count    = h264_reg_read32(ctx->diag_vaddr, H264_REG_CAVLC_FAULT_COUNT);
    diag->iqit_fault_code      = h264_reg_read32(ctx->diag_vaddr, H264_REG_IQIT_FAULT_CODE) & 0x03U;
    diag->iqit_fault_count     = h264_reg_read32(ctx->diag_vaddr, H264_REG_IQIT_FAULT_COUNT);
    diag->deblock_fault_code   = h264_reg_read32(ctx->diag_vaddr, H264_REG_DEBLOCK_FAULT_CODE) & 0x07U;
    diag->deblock_fault_count  = h264_reg_read32(ctx->diag_vaddr, H264_REG_DEBLOCK_FAULT_COUNT);
    diag->dpb_fault_code       = h264_reg_read32(ctx->diag_vaddr, H264_REG_DPB_FAULT_CODE) & 0x07U;
    diag->dpb_fault_count      = h264_reg_read32(ctx->diag_vaddr, H264_REG_DPB_FAULT_COUNT);
    diag->outfmt_fault_code    = h264_reg_read32(ctx->diag_vaddr, H264_REG_OUTFMT_FAULT_CODE) & 0x07U;
    diag->outfmt_fault_count   = h264_reg_read32(ctx->diag_vaddr, H264_REG_OUTFMT_FAULT_COUNT);
    diag->underrun_repeat_count= h264_reg_read32(ctx->diag_vaddr, H264_REG_UNDERRUN_REPEAT_CNT);
    diag->frame_counter        = h264_reg_read32(ctx->diag_vaddr, H264_REG_FRAME_COUNTER);
    diag->mb_cycle_count_last  = h264_reg_read32(ctx->diag_vaddr, H264_REG_MB_CYCLE_COUNT_LAST);
    diag->magic_probe          = h264_reg_read32(ctx->diag_vaddr, H264_REG_UNMAPPED_TEST);

    return HAL_SUCCESS;
}

void hal_print_diag(const hal_diag_snapshot_t *diag) {
    hal_diag_dump_decoded_registers(diag);
}
