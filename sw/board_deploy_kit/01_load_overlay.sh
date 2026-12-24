#!/usr/bin/env bash
set -euo pipefail

KIT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "${KIT_DIR}"

FORCE_UIO=0
REPROGRAM=0
for arg in "$@"; do
    case "$arg" in
        --uio) FORCE_UIO=1 ;;
        --reprogram) REPROGRAM=1 ;;
        -h|--help)
            echo "Usage: sudo $0 [--uio] [--reprogram]"
            echo "  Default: loads h264_decoder_overlay.dtbo + h264_udmabuf_overlay.dtbo,"
            echo "           auto-detects whether /dev/mem PL access works, and falls back"
            echo "           to h264_uio_overlay.dtbo + uio_pdrv_genirq if blocked."
            echo "  --uio       : directly loads h264_uio_overlay.dtbo (generic-uio + u-dma-buf)."
            echo "  --reprogram : cleanly tears down overlays (h264_udmabuf first), reloads PL bitstream, and verifies fpga0=operating."
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option: $arg" >&2
            exit 2
            ;;
    esac
done

if [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: Run as root (sudo $0 [--uio]) to write /lib/firmware and ConfigFS overlays."
    exit 1
fi

echo "=== [1/5] Verifying Deployment Kit Checksums ==="
sha256sum -c SHA256SUMS

echo "=== [2/5] Staging Firmware Bitstream (.bit.bin) & Overlays to /lib/firmware ==="
mkdir -p /lib/firmware
cp -Lf firmware/RC1_815922d_19aa507e.bit.bin /lib/firmware/RC1_815922d_19aa507e.bit.bin
cp -Lf firmware/RC1_815922d_19aa507e.bit.bin /lib/firmware/h264_system_top.bit.bin
cp -Lf firmware/h264_udmabuf_overlay.dtbo /lib/firmware/h264_udmabuf_overlay.dtbo
cp -Lf firmware/h264_decoder_overlay.dtbo /lib/firmware/h264_decoder_overlay.dtbo
cp -Lf firmware/h264_uio_overlay.dtbo /lib/firmware/h264_uio_overlay.dtbo
[ -f firmware/h264_overlay.dtbo ] && cp -Lf firmware/h264_overlay.dtbo /lib/firmware/h264_overlay.dtbo
sync

OV_BASE="/sys/kernel/config/device-tree/overlays"
if [ ! -d "${OV_BASE}" ]; then
    mount -t configfs none /sys/kernel/config 2>/dev/null || true
fi

bind_uio_driver_override() {
    echo "  [UIO] Binding generic-uio platform devices via driver_override (Ubuntu 22.04 built-in uio_pdrv_genirq fallback)..."
    if [ ! -w /sys/bus/platform/drivers/uio_pdrv_genirq/bind ]; then
        echo "  WARNING: /sys/bus/platform/drivers/uio_pdrv_genirq/bind not writable/present."
        return 1
    fi
    for base_hex in a0000000 a0010000 a0020000 a0030000 a0040000 a0050000; do
        for dev_path in /sys/bus/platform/devices/${base_hex}.*; do
            [ -d "${dev_path}" ] || continue
            dev="$(basename "${dev_path}")"
            if [ -e "${dev_path}/driver/unbind" ]; then
                cur_drv="$(basename "$(readlink -f "${dev_path}/driver")")"
                [ "${cur_drv}" = "uio_pdrv_genirq" ] && continue
                echo "${dev}" > "${dev_path}/driver/unbind" 2>/dev/null || true
            fi
            if [ -w "${dev_path}/driver_override" ]; then
                echo "uio_pdrv_genirq" > "${dev_path}/driver_override"
                echo "${dev}" > /sys/bus/platform/drivers/uio_pdrv_genirq/bind 2>/dev/null || true
            fi
        done
    done
}

pl_uio_all_bound() {
    for base_hex in a0000000 a0010000 a0020000 a0030000 a0040000 a0050000; do
        local found=0
        for dev_path in /sys/bus/platform/devices/${base_hex}.*; do
            [ -d "${dev_path}" ] || continue
            if ls -d "${dev_path}"/uio/uio* >/dev/null 2>&1; then
                found=1
                break
            fi
        done
        if [ "${found}" -eq 0 ]; then
            return 1
        fi
    done
    return 0
}

cleanup_conflicting_overlays() {
    shopt -s nullglob
    # F14: Reverse teardown order (h264_udmabuf -> h264_decoder -> h264_uio -> *cosine*)
    local removed=0
    for ov in "${OV_BASE}"/h264_udmabuf "${OV_BASE}"/h264_decoder "${OV_BASE}"/h264_uio "${OV_BASE}"/*cosine*; do
        if [ -d "${ov}" ]; then
            echo "  [OV] Removing active/conflicting overlay: ${ov}"
            rmdir "${ov}" 2>/dev/null || true
            removed=1
        fi
    done
    if [ "${REPROGRAM}" -eq 1 ] && [ "${removed}" -eq 1 ]; then
        sleep 0.5
        echo "  [OV] --reprogram: overlays cleared; reloading RC1_815922d_19aa507e.bit.bin"
    fi
    shopt -u nullglob
}

load_uio_stack() {
    echo "=== [UIO] Loading uio_pdrv_genirq (of_id=generic-uio) & u-dma-buf + h264_uio_overlay.dtbo (h264buf) ==="
    modprobe uio_pdrv_genirq of_id=generic-uio 2>/dev/null || modprobe uio_pdrv_genirq 2>/dev/null || true
    modprobe u-dma-buf 2>/dev/null || true
    cleanup_conflicting_overlays
    mkdir -p "${OV_BASE}/h264_uio"
    echo "h264_uio_overlay.dtbo" > "${OV_BASE}/h264_uio/path"
    sleep 0.5
    local fpga_st
    fpga_st="$(cat /sys/class/fpga_manager/fpga0/state 2>/dev/null || echo UNKNOWN)"
    echo "  FPGA Manager state: ${fpga_st}"
    if [ "${fpga_st}" != "operating" ]; then
        echo "ERROR: FPGA Manager state is '${fpga_st}' (expected 'operating')!" >&2
        return 1
    fi
    if ! pl_uio_all_bound; then
        bind_uio_driver_override || true
        sleep 0.2
    fi
    ls -d /sys/class/uio/uio* 2>/dev/null || echo "  WARNING: No /sys/class/uio/uio* nodes detected yet."
}

if [ "${FORCE_UIO}" -eq 1 ]; then
    load_uio_stack
else
    echo "=== [3/5] Loading PL Overlay (h264_decoder_overlay.dtbo -> FPGA Manager) ==="
    cleanup_conflicting_overlays
    mkdir -p "${OV_BASE}/h264_decoder"
    echo "h264_decoder_overlay.dtbo" > "${OV_BASE}/h264_decoder/path"
    sleep 0.5
    FPGA_ST="$(cat /sys/class/fpga_manager/fpga0/state 2>/dev/null || echo UNKNOWN)"
    echo "  FPGA Manager state: ${FPGA_ST}"
    if [ "${FPGA_ST}" != "operating" ]; then
        echo "ERROR: FPGA Manager state is '${FPGA_ST}' (expected 'operating')!" >&2
        exit 1
    fi

    echo "=== [4/5] Loading u-dma-buf Kernel Driver & Overlay (h264buf minor=3, 32 MB, sync-mode=2) ==="
    if ! lsmod | grep -q "u_dma_buf"; then
        modprobe u-dma-buf 2>/dev/null || true
    fi
    if [ ! -c /dev/h264buf ]; then
        [ -d "${OV_BASE}/h264_udmabuf" ] && rmdir "${OV_BASE}/h264_udmabuf" 2>/dev/null || true
        mkdir -p "${OV_BASE}/h264_udmabuf"
        echo "h264_udmabuf_overlay.dtbo" > "${OV_BASE}/h264_udmabuf/path"
        sleep 0.5
    fi
fi

if [ -c /dev/h264buf ]; then
    echo "  u-dma-buf device    : /dev/h264buf (minor=3)"
    echo "  u-dma-buf phys_addr : $(cat /sys/class/u-dma-buf/h264buf/phys_addr)"
    echo "  u-dma-buf size      : $(cat /sys/class/u-dma-buf/h264buf/size) bytes (sync_mode=$(cat /sys/class/u-dma-buf/h264buf/sync_mode 2>/dev/null || echo '?'))"
elif [ -c /dev/udmabuf0 ]; then
    echo "  WARNING: /dev/h264buf not present; fallback /dev/udmabuf0 phys_addr=$(cat /sys/class/u-dma-buf/udmabuf0/phys_addr)"
else
    echo "WARNING: Neither /dev/h264buf nor /dev/udmabuf0 present. Check kernel u-dma-buf module."
fi

echo "=== [5/5] Verifying PL Presence Probe (0x00A001003C == 0xDEADBEEF) & MMIO Backend ==="
if ! ./bin/h264_player_hw --diag --backend auto; then
    if [ "${FORCE_UIO}" -eq 0 ]; then
        echo "WARNING: --backend auto probe failed (possible CONFIG_STRICT_DEVMEM=y); switching to generic-uio overlay..."
        load_uio_stack
        ./bin/h264_player_hw --diag --backend uio
    else
        exit 1
    fi
fi
echo "[OK] Overlay, UIO/devmem MMIO, & u-dma-buf staged. Proceed with ./02_bringup_hdmi_tpg.sh"
