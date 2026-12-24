# Makefile for Workstream W4 Vivado Full Integration Build
VIVADO ?= vivado
SETTINGS ?= $(XILINX_VIVADO)/settings64.sh

.PHONY: all clean build

all: build

build:
	bash -c "source $(SETTINGS) && $(VIVADO) -mode batch -notrace -source build_hdmi_tx.tcl -log build.log -journal build.jou"

clean:
	rm -rf work_hdmi_tx NA .Xil *.log *.jou timing_summary.rpt drc.rpt *.xsa
