# Static aarch64 build of h264_bench against the deploy-kit HAL (no copy of it).
KIT      := ../../../sw/board_deploy_kit/src
CROSS_CC ?= $(shell which aarch64-linux-gnu-gcc 2>/dev/null || ls $(XILINX_VITIS)/gnu/aarch64/lin/aarch64-linux/bin/aarch64-linux-gnu-gcc 2>/dev/null | tail -n 1)
CFLAGS   := -O2 -Wall -Wextra -std=gnu11 -D_FILE_OFFSET_BITS=64 -I$(KIT) -I$(KIT)/hal/include
SRCS     := h264_bench.c $(KIT)/hal/src/hal_hw.c $(KIT)/hal/src/h264_dma.c $(KIT)/hal/src/h264_diag.c

all: bin/h264_bench

bin/h264_bench: $(SRCS)
	@mkdir -p bin
	$(CROSS_CC) $(CFLAGS) -static -o $@ $(SRCS) -lm -lpthread

# host build: compiles and runs `rails` / `power` against an empty sysfs (smoke test only)
host: $(SRCS)
	@mkdir -p bin
	gcc $(CFLAGS) -o bin/h264_bench_host $(SRCS) -lm -lpthread

clean:
	rm -rf bin
.PHONY: all host clean
