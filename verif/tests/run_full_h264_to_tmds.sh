#!/usr/bin/env bash
set -Eeuo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
WDIR="${ROOT}/verif/work_full_h264_tmds"
LOG="${ROOT}/verif/artifacts/logs/int_e2e_h264_to_tmds.log"

mkdir -p "${WDIR}" "${ROOT}/verif/artifacts/logs"
cd "${WDIR}"

source "${XILINX_VIVADO:?set XILINX_VIVADO to the Vivado 2024.1 install folder}/settings64.sh"
cp -f "${ROOT}"/hw/vivado/ip_repo/*/verilog/*.dat .

# Derive Verilog & SystemVerilog file lists cleanly from P2_tb_vlog.prj
ROOT="${ROOT}" python3 - << 'PY' > "${WDIR}/full_sys.prj"
import os
root = os.environ["ROOT"]
v_files, sv_files = [], []
cur = "v"
with open(f"{root}/verif/tests/p2_tb/P2_tb_vlog.prj") as f:
    for raw in f:
        line = raw.strip()
        if not line or line.startswith("#") or "P2_tb.v" in line or "glbl.v" in line or line == "nosort":
            continue
        if line.startswith("verilog "):
            cur = "v"; continue
        if line.startswith("sv "):
            cur = "sv"; continue
        p = line.rstrip(" \\").strip('"')
        abs_p = os.path.normpath(os.path.join(root, "verif/tests/p2_tb", p)) if (p.startswith("./") or p.startswith("../")) else p
        (sv_files if cur == "sv" else v_files).append(abs_p)

v_files.append(f"{root}/hw/rtl/csc_ycbcr444_to_rgb888/src/csc_ycbcr444_to_rgb888.v")
v_files.append(f"{root}/hw/video_out/wip_hdmi_tx/rtl/hdmi_tx_pipeline.v")
sv_files.extend([
    f"{root}/hw/video_out/wip_hdmi_tx/rtl/vtiming/vtiming_gen.sv",
    f"{root}/hw/video_out/wip_hdmi_tx/rtl/patterns/pattern_gen.sv",
    f"{root}/hw/video_out/wip_hdmi_tx/rtl/vtiming/vtiming_top.sv",
    f"{root}/hw/video_out/wip_hdmi_tx/rtl/hdmi_tx_link/tmds_encoder.sv",
    f"{root}/hw/video_out/wip_hdmi_tx/rtl/hdmi_tx_link/link_gearbox_cdc.sv",
    f"{root}/hw/video_out/wip_hdmi_tx/rtl/hdmi_tx_link/hdmi_tx_link_top.sv",
    f"{root}/verif/tests/tb_full_h264_to_tmds.sv",
])

print("verilog xil_defaultlib \\")
for i, p in enumerate(v_files):
    sep = " \\" if i < len(v_files) - 1 else ""
    print(f'"{p}"{sep}')
print("sv xil_defaultlib \\")
for i, p in enumerate(sv_files):
    sep = " \\" if i < len(sv_files) - 1 else ""
    print(f'"{p}"{sep}')
print(f'verilog xil_defaultlib "{os.environ["XILINX_VIVADO"]}/data/verilog/src/glbl.v"')
print("nosort")
PY

python3 "${ROOT}/hw/video_out/wip_hdmi_tx/verif/gen_csc_hdmi_vectors.py" \
    --yuv "${ROOT}/verif/jm_verif/golden_traces/stream1_jm.yuv" \
    --out-dir "${ROOT}/hw/video_out/wip_hdmi_tx/verif/vectors" 2>&1 | tee "${LOG}"

xvlog --incr --relax -L uvm \
    -i "${ROOT}/hw/vivado/ip_repo/dpb_memsys/verilog" \
    -i "${ROOT}/hw/vivado/ip_repo/cavlc/verilog" \
    -i "${ROOT}/hw/vivado/ip_repo/deblock/verilog" \
    -i "${ROOT}/hw/vivado/ip_repo/motioncomp/verilog" \
    -i "${ROOT}/hw/vivado/ip_repo/outfmt_display/verilog" \
    -prj "${WDIR}/full_sys.prj" 2>&1 | tee -a "${LOG}"

xelab --incr --debug off --O3 --relax --mt 16 \
    -L xil_defaultlib -L uvm -L unisims_ver -L unimacro_ver -L secureip \
    --snapshot full_h264_tmds_snap \
    xil_defaultlib.tb_full_h264_to_tmds xil_defaultlib.glbl 2>&1 | tee -a "${LOG}"

xsim full_h264_tmds_snap -R \
    -testplusarg "BITSTREAM=${ROOT}/verif/tests/streams/stream1.264" \
    -testplusarg "RGB_VEC=${ROOT}/hw/video_out/wip_hdmi_tx/verif/vectors/stream1_exp_rgb888_1080p.bin" \
    2>&1 | tee -a "${LOG}"
