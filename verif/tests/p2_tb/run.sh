#!/usr/bin/env bash
# Compile, elaborate and run the full-decoder XSim testbench (P2_tb).
# usage: run.sh <stream.264> [frames] [out.yuv]
# Needs the HLS-exported Verilog and .dat files in hw/vivado/ip_repo/*/verilog/.
set -Eeuo pipefail
: "${XILINX_VIVADO:?set XILINX_VIVADO to the Vivado 2024.1 install folder}"
STREAM="$(readlink -f "${1:?usage: $0 <stream.264> [frames] [out.yuv]}")"
FRAMES="${2:-1}"
YUV="$(readlink -m "${3:-dut.yuv}")"
cd "$(dirname "${BASH_SOURCE[0]}")"
IP=../../../hw/vivado/ip_repo
source "${XILINX_VIVADO}/settings64.sh"
mkdir -p ../../artifacts/dumps          # P2_tb.v writes its memory dump here
cp -f "${IP}"/*/verilog/*.dat .
cp -f "${XILINX_VIVADO}/data/verilog/src/glbl.v" .
INC=(); for d in "${IP}"/*/verilog; do INC+=(-i "$d"); done
xvlog --incr --relax -L uvm "${INC[@]}" -prj P2_tb_vlog.prj -log compile.log
xelab --incr --debug off --O3 --relax --mt 16 \
    -L xil_defaultlib -L uvm -L unisims_ver -L unimacro_ver -L secureip \
    --snapshot P2_tb_behav xil_defaultlib.P2_tb xil_defaultlib.glbl -log elaborate.log
xsim P2_tb_behav -tclbatch run_all.tcl -log simulate.log \
    -testplusarg "BITSTREAM=${STREAM}" -testplusarg "TARGET_FRAMES=${FRAMES}" \
    -testplusarg "YUV_OUT=${YUV}"
