# Builds the static aarch64 rca_probe used by the board RCA suite.
# Cross-compiler: system aarch64-linux-gnu-gcc, else the Vitis-bundled one.
CROSS_CC ?= $(shell which aarch64-linux-gnu-gcc 2>/dev/null || ls $(XILINX_VITIS)/gnu/aarch64/lin/aarch64-linux/bin/aarch64-linux-gnu-gcc 2>/dev/null | tail -n 1)
CFLAGS   := -O2 -Wall -Wextra -std=gnu11

all: bin/rca_probe

bin/rca_probe: rca_probe.c
	@mkdir -p bin
	$(CROSS_CC) $(CFLAGS) -static -o $@ $<

host-check: rca_probe.c
	gcc $(CFLAGS) -fsyntax-only $<

# On the ZCU102 itself (if gcc is installed) you can rebuild natively:
native: rca_probe.c
	@mkdir -p bin
	gcc $(CFLAGS) -o bin/rca_probe $<

clean:
	rm -f bin/rca_probe

.PHONY: all host-check native clean
