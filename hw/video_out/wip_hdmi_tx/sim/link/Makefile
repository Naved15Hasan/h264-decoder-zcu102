# Makefile for Workstream W2 Link Layer Simulation
# Supports both Icarus Verilog (fast) and AMD Vivado xsim (golden)

IVERILOG ?= iverilog
VVP      ?= vvp
XVLOG    ?= xvlog
XELAB    ?= xelab
XSIM     ?= xsim

SETTINGS ?= $(XILINX_VIVADO)/settings64.sh

SRCS = ../../rtl/hdmi_tx_link/tmds_encoder.sv \
       ../../rtl/hdmi_tx_link/link_gearbox_cdc.sv \
       ../../rtl/hdmi_tx_link/hdmi_tx_link_top.sv \
       tb_hdmi_tx_link.sv

INT_SRCS = ../../rtl/vtiming/vtiming_gen.sv \
           ../../rtl/patterns/pattern_gen.sv \
           ../../rtl/vtiming/vtiming_top.sv \
           ../../rtl/hdmi_tx_link/tmds_encoder.sv \
           ../../rtl/hdmi_tx_link/link_gearbox_cdc.sv \
           ../../rtl/hdmi_tx_link/hdmi_tx_link_top.sv \
           tb_link_integration.sv

.PHONY: all sim iverilog xsim int_iverilog int_xsim clean

all: sim int_sim

sim: iverilog

int_sim: int_iverilog

iverilog:
	$(IVERILOG) -g2012 -o tb_hdmi_tx_link.vvp $(SRCS)
	$(VVP) tb_hdmi_tx_link.vvp | tee sim_iverilog.log

int_iverilog:
	$(IVERILOG) -g2012 -o tb_link_integration.vvp $(INT_SRCS)
	$(VVP) tb_link_integration.vvp | tee sim_int_iverilog.log

xsim:
	bash -c "source $(SETTINGS) && \
	$(XVLOG) -sv $(SRCS) && \
	$(XELAB) -top tb_hdmi_tx_link -snapshot tb_hdmi_tx_link_snap -timescale 1ns/1ps && \
	$(XSIM) tb_hdmi_tx_link_snap -R | tee sim_xsim.log"

int_xsim:
	bash -c "source $(SETTINGS) && \
	$(XVLOG) -sv $(INT_SRCS) && \
	$(XELAB) -top tb_link_integration -snapshot tb_link_int_snap -timescale 1ns/1ps && \
	$(XSIM) tb_link_int_snap -R | tee sim_int_xsim.log"

clean:
	rm -rf *.vvp *.vcd *.log *.jou xsim.dir .Xil
