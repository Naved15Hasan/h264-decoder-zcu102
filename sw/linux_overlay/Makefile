# Makefile for H.264 Decoder Device Tree Overlay
# Target: AMD Zynq UltraScale+ ZCU102 (PetaLinux fpgautil compatible)

DTC ?= $(shell which dtc)

TARGETS := h264_decoder_overlay.dtbo h264_overlay.dtbo h264_udmabuf_overlay.dtbo h264_uio_overlay.dtbo

.PHONY: all clean verify check

all: $(TARGETS)

h264_decoder_overlay.dtbo: h264_decoder_overlay.dtsi
	@echo "[DTC] Compiling $@..."
	$(DTC) -@ -I dts -O dtb -o $@ $<

h264_overlay.dtbo: h264_overlay.dtsi
	@echo "[DTC] Compiling $@..."
	$(DTC) -@ -I dts -O dtb -o $@ $<

h264_udmabuf_overlay.dtbo: h264_udmabuf_overlay.dtsi
	@echo "[DTC] Compiling $@..."
	$(DTC) -@ -I dts -O dtb -o $@ $<

h264_uio_overlay.dtbo: h264_uio_overlay.dtsi
	@echo "[DTC] Compiling $@..."
	$(DTC) -@ -I dts -O dtb -o $@ $<

verify: $(TARGETS)
	@echo "=== Decompiling h264_decoder_overlay.dtbo ==="
	$(DTC) -I dtb -O dts h264_decoder_overlay.dtbo
	@echo "=== Decompiling h264_overlay.dtbo ==="
	$(DTC) -I dtb -O dts h264_overlay.dtbo
	@echo "=== Decompiling h264_udmabuf_overlay.dtbo ==="
	$(DTC) -I dtb -O dts h264_udmabuf_overlay.dtbo
	@echo "=== Decompiling h264_uio_overlay.dtbo ==="
	$(DTC) -I dtb -O dts h264_uio_overlay.dtbo

check: $(TARGETS)
	@echo "=== Cryptographic SHA256 Check ==="
	sha256sum $(TARGETS)

clean:
	rm -f $(TARGETS)
