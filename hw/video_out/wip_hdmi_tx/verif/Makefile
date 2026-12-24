SHELL := /bin/bash
VIVADO_SETTINGS ?= $(XILINX_VIVADO)/settings64.sh
ROOT_CLEAN ?= $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../../../..)
RTL_HDMI := ../rtl
CSC_RTL  := $(ROOT_CLEAN)/hw/rtl/csc_ycbcr444_to_rgb888/src/csc_ycbcr444_to_rgb888.v

.PHONY: vectors xsim lint clean

vectors: vectors/stream1_ycbcr444_1080p.bin vectors/stream1_exp_rgb888_1080p.bin

vectors/stream1_ycbcr444_1080p.bin vectors/stream1_exp_rgb888_1080p.bin: gen_csc_hdmi_vectors.py
	python3 gen_csc_hdmi_vectors.py --out-dir vectors

lint:
	verilator --lint-only -Wall --top-module hdmi_tx_pipeline \
		-Wno-WIDTH -Wno-UNUSED -Wno-UNOPTFLAT \
		$(RTL_HDMI)/vtiming/vtiming_gen.sv \
		$(RTL_HDMI)/patterns/pattern_gen.sv \
		$(RTL_HDMI)/vtiming/vtiming_top.sv \
		$(RTL_HDMI)/hdmi_tx_link/tmds_encoder.sv \
		$(RTL_HDMI)/hdmi_tx_link/link_gearbox_cdc.sv \
		$(RTL_HDMI)/hdmi_tx_link/hdmi_tx_link_top.sv \
		$(RTL_HDMI)/hdmi_tx_pipeline.v

xsim: vectors
	source $(VIVADO_SETTINGS) && \
	xvlog $(CSC_RTL) $(RTL_HDMI)/hdmi_tx_pipeline.v && \
	xvlog -sv $(RTL_HDMI)/vtiming/vtiming_gen.sv \
	          $(RTL_HDMI)/patterns/pattern_gen.sv \
	          $(RTL_HDMI)/vtiming/vtiming_top.sv \
	          $(RTL_HDMI)/hdmi_tx_link/tmds_encoder.sv \
	          $(RTL_HDMI)/hdmi_tx_link/link_gearbox_cdc.sv \
	          $(RTL_HDMI)/hdmi_tx_link/hdmi_tx_link_top.sv \
	          tb_hdmi_e2e.sv && \
	xelab -top tb_hdmi_e2e -snapshot tb_hdmi_e2e_snap -timescale 1ns/1ps && \
	xsim tb_hdmi_e2e_snap -R

clean:
	rm -rf xsim.dir *.log *.jou *.pb *.wdb .Xil vectors/*.bin
