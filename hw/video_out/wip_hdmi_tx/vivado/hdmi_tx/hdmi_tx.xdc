# hdmi_tx.xdc - Complete Physical and Timing Constraints for ZCU102 HDMI TX
# Target Part: xczu9eg-ffvb1156-2-e (ZCU102 Evaluation Board, Rev 1.0)
# Standard: 1080p60 RGB 8-bit (148.5 MHz Reference Clock / Pixel Clock)

# ------------------------------------------------------------------------------
# 1. Reference Clock: Silicon Labs Si5324 Output to GTH Quad 128 (148.500 MHz)
# ------------------------------------------------------------------------------
set_property PACKAGE_PIN R27 [get_ports mgtrefclk0_pad_p_in]
set_property PACKAGE_PIN R28 [get_ports mgtrefclk0_pad_n_in]
create_clock -period 6.734 -name mgtrefclk0 [get_ports mgtrefclk0_pad_p_in]

# ------------------------------------------------------------------------------
# 2. TMDS Serial Data Lanes (GTH Quad 128 Channels 0, 1, 2)
# ------------------------------------------------------------------------------
# Channel 0 (Blue / Sync): GTHE4_CHANNEL_X0Y4
set_property PACKAGE_PIN T29 [get_ports {phy_txp_out[0]}]
set_property PACKAGE_PIN T30 [get_ports {phy_txn_out[0]}]

# Channel 1 (Green): GTHE4_CHANNEL_X0Y5
set_property PACKAGE_PIN R31 [get_ports {phy_txp_out[1]}]
set_property PACKAGE_PIN R32 [get_ports {phy_txn_out[1]}]

# Channel 2 (Red): GTHE4_CHANNEL_X0Y6
set_property PACKAGE_PIN P29 [get_ports {phy_txp_out[2]}]
set_property PACKAGE_PIN P30 [get_ports {phy_txn_out[2]}]

# ------------------------------------------------------------------------------
# 3. TMDS Clock Pair (Bank 65 HP Bank, 1.8V VCCO, IOSTANDARD LVDS)
# ------------------------------------------------------------------------------
set_property PACKAGE_PIN AF6 [get_ports tx_tmds_clk_p]
set_property PACKAGE_PIN AG6 [get_ports tx_tmds_clk_n]
set_property IOSTANDARD LVDS [get_ports tx_tmds_clk_p]
set_property IOSTANDARD LVDS [get_ports tx_tmds_clk_n]

# ------------------------------------------------------------------------------
# 4. HDMI Control I2C Bus (Bank 49 HD Bank, 3.3V VCCO, IOSTANDARD LVCMOS33)
# ------------------------------------------------------------------------------
set_property PACKAGE_PIN F15 [get_ports hdmi_ctl_iic_scl_io]
set_property IOSTANDARD LVCMOS33 [get_ports hdmi_ctl_iic_scl_io]
set_property PACKAGE_PIN F16 [get_ports hdmi_ctl_iic_sda_io]
set_property IOSTANDARD LVCMOS33 [get_ports hdmi_ctl_iic_sda_io]

# ------------------------------------------------------------------------------
# 5. Board Control Signals (Bank 49 HD Bank, IOSTANDARD LVCMOS33)
# ------------------------------------------------------------------------------
# SN65DP159 Retimer Output Enable (U94 Pin 42 OE - Active High)
set_property PACKAGE_PIN B15 [get_ports hdmi_tx_en]
set_property IOSTANDARD LVCMOS33 [get_ports hdmi_tx_en]

# Si5324 Clock Generator Reset (U108 Pin 1 RST_B - Active Low, Drive High to run)
set_property PACKAGE_PIN J12 [get_ports si5324_rst_b]
set_property IOSTANDARD LVCMOS33 [get_ports si5324_rst_b]

# HDMI TX Hot Plug Detect (U110 Level Shifter output - Input to FPGA)
set_property PACKAGE_PIN B16 [get_ports hdmi_tx_hpd]
set_property IOSTANDARD LVCMOS33 [get_ports hdmi_tx_hpd]

# Si5324 Loss of Lock (U108 Pin 18 LOL - Input to FPGA)
set_property PACKAGE_PIN H12 [get_ports si5324_lol]
set_property IOSTANDARD LVCMOS33 [get_ports si5324_lol]

# ------------------------------------------------------------------------------
# 6. Asynchronous Clock Domain Crossing (CDC) Timing Constraints
# ------------------------------------------------------------------------------
# The custom link layer contains an asynchronous CDC FIFO with Gray-code pointers
# and dual-stage synchronizers (ASYNC_REG="TRUE") crossing between tx_video_clk
# (148.5 MHz) and txoutclk (74.25 MHz).
set_clock_groups -asynchronous \
    -group [get_clocks -include_generated_clocks -of_objects [get_pins -hierarchical *vid_phy_controller*/*tx_video_clk*]] \
    -group [get_clocks -include_generated_clocks -of_objects [get_pins -hierarchical *vid_phy_controller*/*txoutclk*]] \
    -group [get_clocks -include_generated_clocks -of_objects [get_pins -hierarchical *zynq_ultra_ps_e*/*pl_clk0*]]
