/**
 * @file zcu102_mmio.h
 * @brief Shared C99 Linux MMIO Helper (Generic-UIO Discovery + /dev/mem Fallback)
 * Target: AMD Zynq UltraScale+ MPSoC ZCU102 (Linux 5.15.0)
 *
 * Supports --backend auto|uio|devmem:
 *   - auto (default): probes $UIO_SYSFS_ROOT (default /sys/class/uio) for a
 *     map0/addr == phys_addr && map0/size >= size, opens $UIO_DEV_ROOT/uioN
 *     and mmaps map0 at offset 0. Falls back to /dev/mem ($ZCU102_DEVMEM_PATH)
 *     if no matching UIO device is bound.
 *   - uio: requires a matching UIO node (fails cleanly if absent).
 *   - devmem: bypasses UIO and uses /dev/mem directly.
 */

#ifndef ZCU102_MMIO_H_
#define ZCU102_MMIO_H_

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

typedef enum {
    ZCU102_MMIO_AUTO = 0,
    ZCU102_MMIO_UIO  = 1,
    ZCU102_MMIO_DEVMEM = 2
} zcu102_mmio_backend_t;

typedef struct {
    uint64_t       phys_addr;
    size_t         size;
    size_t         page_offset;
    volatile void *virt;
    int            fd;
    bool           owns_fd;
    bool           is_uio;
    char           source[300];
} zcu102_mmio_region_t;

static inline const char *zcu102_mmio_backend_name(zcu102_mmio_backend_t b) {
    switch (b) {
        case ZCU102_MMIO_UIO:    return "uio";
        case ZCU102_MMIO_DEVMEM: return "devmem";
        default:                 return "auto";
    }
}

static inline int zcu102_mmio_parse_backend(const char *s, zcu102_mmio_backend_t *out) {
    if (!s || !out) return -1;
    if (strcmp(s, "auto") == 0) { *out = ZCU102_MMIO_AUTO; return 0; }
    if (strcmp(s, "uio") == 0)  { *out = ZCU102_MMIO_UIO;  return 0; }
    if (strcmp(s, "devmem") == 0) { *out = ZCU102_MMIO_DEVMEM; return 0; }
    return -1;
}

static inline zcu102_mmio_backend_t zcu102_mmio_env_backend(zcu102_mmio_backend_t cur) {
    const char *env = getenv("ZCU102_MMIO_BACKEND");
    zcu102_mmio_backend_t parsed = cur;
    if (env && env[0] && zcu102_mmio_parse_backend(env, &parsed) == 0) {
        return parsed;
    }
    return cur;
}

static inline int zcu102_mmio_read_u64_file(const char *path, uint64_t *val_out) {
    FILE *fp = fopen(path, "r");
    char buf[64];
    char *end = NULL;
    uint64_t v;
    if (!fp) return -1;
    if (!fgets(buf, sizeof(buf), fp)) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    errno = 0;
    v = (uint64_t)strtoull(buf, &end, 0);
    if (errno != 0 || end == buf) return -1;
    *val_out = v;
    return 0;
}

static inline int zcu102_uio_find_device(uint64_t phys_addr,
                                         size_t min_size,
                                         char *uio_name_out,
                                         size_t name_cap,
                                         uint64_t *map_size_out) {
    const char *sys_root = getenv("UIO_SYSFS_ROOT");
    DIR *dir;
    struct dirent *de;
    if (!sys_root || !sys_root[0]) sys_root = "/sys/class/uio";

    dir = opendir(sys_root);
    if (!dir) return -1;

    while ((de = readdir(dir)) != NULL) {
        char p_addr[512], p_size[512];
        uint64_t m_addr = 0, m_size = 0;
        if (strncmp(de->d_name, "uio", 3) != 0) continue;
        snprintf(p_addr, sizeof(p_addr), "%s/%s/maps/map0/addr", sys_root, de->d_name);
        snprintf(p_size, sizeof(p_size), "%s/%s/maps/map0/size", sys_root, de->d_name);
        if (zcu102_mmio_read_u64_file(p_addr, &m_addr) != 0) continue;
        if (zcu102_mmio_read_u64_file(p_size, &m_size) != 0) continue;
        if (m_addr == phys_addr && m_size >= (uint64_t)min_size) {
            if (strlen(de->d_name) >= name_cap) continue;
            memcpy(uio_name_out, de->d_name, strlen(de->d_name) + 1);
            if (map_size_out) *map_size_out = m_size;
            closedir(dir);
            return 0;
        }
    }
    closedir(dir);
    return -1;
}

static inline void zcu102_mmio_unmap(zcu102_mmio_region_t *r) {
    if (!r) return;
    if (r->virt && r->size > 0) {
        void *page_base = (void *)((uint8_t *)(uintptr_t)r->virt - r->page_offset);
        munmap(page_base, r->page_offset + r->size);
    }
    if (r->owns_fd && r->fd >= 0) {
        close(r->fd);
    }
    memset(r, 0, sizeof(*r));
    r->fd = -1;
}

static inline int zcu102_mmio_map(zcu102_mmio_region_t *r,
                                  const char *label,
                                  uint64_t phys_addr,
                                  size_t size,
                                  zcu102_mmio_backend_t backend,
                                  int *shared_devmem_fd,
                                  bool read_only) {
    char uio_name[260] = "";
    uint64_t uio_map_sz = 0;
    const char *sys_root = getenv("UIO_SYSFS_ROOT");
    const char *dev_root = getenv("UIO_DEV_ROOT");
    const char *devmem_path = getenv("ZCU102_DEVMEM_PATH");
    int prot = read_only ? PROT_READ : (PROT_READ | PROT_WRITE);
    int oflags = (read_only ? O_RDONLY : O_RDWR) | O_SYNC;

    if (!r || size == 0) return -1;
    memset(r, 0, sizeof(*r));
    r->fd = -1;
    r->phys_addr = phys_addr;
    r->size = size;

    if (!sys_root || !sys_root[0]) sys_root = "/sys/class/uio";
    if (!dev_root || !dev_root[0]) dev_root = "/dev";
    if (!devmem_path || !devmem_path[0]) devmem_path = "/dev/mem";

    if (backend == ZCU102_MMIO_AUTO || backend == ZCU102_MMIO_UIO) {
        if (zcu102_uio_find_device(phys_addr, size, uio_name, sizeof(uio_name), &uio_map_sz) == 0) {
            char dev_path[512];
            int fd;
            void *p;
            snprintf(dev_path, sizeof(dev_path), "%s/%s", dev_root, uio_name);
            fd = open(dev_path, oflags);
            if (fd < 0) {
                fprintf(stderr, "ERROR: [MMIO:%s] Found %s/%s for 0x%010" PRIX64 ", open(%s) failed: %s\n",
                        label, sys_root, uio_name, phys_addr, dev_path, strerror(errno));
                if (backend == ZCU102_MMIO_UIO) return -1;
            } else {
                /* Linux UIO map0 always lives at mmap offset 0 */
                p = mmap(NULL, size, prot, MAP_SHARED, fd, (off_t)0);
                if (p == MAP_FAILED) {
                    fprintf(stderr, "ERROR: [MMIO:%s] mmap(%s, offset=0, size=%zu) failed: %s\n",
                            label, dev_path, size, strerror(errno));
                    close(fd);
                    if (backend == ZCU102_MMIO_UIO) return -1;
                } else {
                    r->virt = (volatile void *)p;
                    r->fd = fd;
                    r->owns_fd = true;
                    r->is_uio = true;
                    r->page_offset = 0;
                    snprintf(r->source, sizeof(r->source), "uio:/dev/%.280s", uio_name);
                    return 0;
                }
            }
        } else if (backend == ZCU102_MMIO_UIO) {
            fprintf(stderr,
                    "ERROR: [MMIO:%s] --backend uio requested for 0x%010" PRIX64 " (size 0x%zX), "
                    "but no matching UIO node exists under %s.\n"
                    "Hint: Load h264_uio_overlay.dtbo + 'modprobe uio_pdrv_genirq', or pass --backend auto.\n",
                    label, phys_addr, size, sys_root);
            return -1;
        }
    }

    /* /dev/mem backend or AUTO fallback */
    {
        int dm_fd = (shared_devmem_fd && *shared_devmem_fd >= 0) ? *shared_devmem_fd : -1;
        bool opened_here = false;
        long page_size;
        uint64_t page_base;
        size_t page_offset;
        void *p;

        if (dm_fd < 0) {
            dm_fd = open(devmem_path, oflags);
            if (dm_fd < 0) {
                int err = errno;
                fprintf(stderr, "ERROR: [MMIO:%s] open(%s) failed: %s\n",
                        label, devmem_path, strerror(err));
                if (err == EPERM || err == EACCES) {
                    fprintf(stderr,
                            "Hint: CONFIG_STRICT_DEVMEM=y or non-root %s restriction detected; "
                            "retry with sudo or load h264_uio_overlay.dtbo and use --backend uio.\n",
                            devmem_path);
                }
                return -1;
            }
            opened_here = true;
            if (shared_devmem_fd) *shared_devmem_fd = dm_fd;
        }

        page_size = sysconf(_SC_PAGE_SIZE);
        if (page_size <= 0) page_size = 4096;
        page_base = phys_addr & ~((uint64_t)(page_size - 1));
        page_offset = (size_t)(phys_addr - page_base);
        p = mmap(NULL, page_offset + size, prot, MAP_SHARED, dm_fd, (off_t)page_base);
        if (p == MAP_FAILED) {
            int err = errno;
            fprintf(stderr, "ERROR: [MMIO:%s] mmap(%s, phys=0x%010" PRIX64 ") failed: %s\n",
                    label, devmem_path, phys_addr, strerror(err));
            if (err == EPERM || err == EACCES) {
                fprintf(stderr,
                        "Hint: CONFIG_STRICT_DEVMEM=y blocked %s access to 0x%010" PRIX64 "; "
                        "load h264_uio_overlay.dtbo and pass --backend uio.\n",
                        devmem_path, phys_addr);
            }
            if (opened_here && !shared_devmem_fd) close(dm_fd);
            return -1;
        }

        r->virt = (volatile void *)((uint8_t *)p + page_offset);
        r->page_offset = page_offset;
        r->fd = dm_fd;
        r->owns_fd = (opened_here && !shared_devmem_fd);
        r->is_uio = false;
        snprintf(r->source, sizeof(r->source), "%s", devmem_path);
        return 0;
    }
}

#endif /* ZCU102_MMIO_H_ */
