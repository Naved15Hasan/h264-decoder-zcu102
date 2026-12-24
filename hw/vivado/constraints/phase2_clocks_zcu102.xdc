# =============================================================================
# Timing Constraints for H.264 Phase 2 Decoder Subsystem on ZCU102 (OOC Mode)
# Target Board: AMD Zynq UltraScale+ ZCU102 (xczu9eg-ffvb1156-2-e)
# OOC-only target; the full-system build runs the core at 200 MHz.
# Operating Point: Core Clock = 180.0 MHz (Period: 5.556 ns)
# Throughput: 552 cycles/MB @ 180 MHz = 39.9 fps (Exceeds 30 fps target by +33.0%)
# =============================================================================

# 1. Pipeline Core Clock: 180.0 MHz (Period: 5.556 ns)
create_clock -period 5.556 -name clk_core [get_ports clk_core]

# 2. PL DDR4 Native Memory UI Clock: 300.0 MHz (Period: 3.333 ns)
create_clock -period 3.333 -name clk_mem [get_ports clk_mem]

# 3. Asynchronous Clock Domain Crossing (CDC) Grouping
set_clock_groups -asynchronous \
    -group [get_clocks clk_core] \
    -group [get_clocks clk_mem]

# 4. False Paths on Asynchronous Reset Inputs
set_false_path -through [get_ports aresetn_core]
set_false_path -through [get_ports aresetn_mem]
