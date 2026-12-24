# Makefile for Workstream W3 Video Timing Simulation
# Supports both Icarus Verilog (fast) and AMD Vivado xsim (golden)

IVERILOG ?= iverilog
VVP      ?= vvp
XVLOG    ?= xvlog
XELAB    ?= xelab
XSIM     ?= xsim

SETTINGS ?= $(XILINX_VIVADO)/settings64.sh

SRCS = ../../rtl/vtiming/vtiming_gen.sv \
       ../../rtl/patterns/pattern_gen.sv \
       ../../rtl/vtiming/vtiming_top.sv \
       tb_vtiming.sv

.PHONY: all sim iverilog xsim clean

all: sim

sim: iverilog

iverilog:
	$(IVERILOG) -g2012 -o tb_vtiming.vvp $(SRCS)
	$(VVP) tb_vtiming.vvp | tee sim_iverilog.log

xsim:
	bash -c "source $(SETTINGS) && \
	$(XVLOG) -sv $(SRCS) && \
	$(XELAB) -top tb_vtiming -snapshot tb_vtiming_snap -timescale 1ns/1ps && \
	$(XSIM) tb_vtiming_snap -R | tee sim_xsim.log"

clean:
	rm -rf *.vvp *.vcd *.log *.jou xsim.dir .Xil
