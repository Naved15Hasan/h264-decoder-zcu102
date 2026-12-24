# =============================================================================
# Full-System Physical Implementation Constraints for AMD ZCU102
# Design: h264_system_top (Non-OOC Full Chip)
# Target Part: xczu9eg-ffvb1156-2-e
# Used by: hw/vivado/scripts/run_bitstream.tcl
# =============================================================================

# -----------------------------------------------------------------------------
# 1. Asynchronous Clock Domain Groups
# Applied in full_system_clock_groups.xdc (PROCESSING_ORDER LATE, impl-only) and
# reinforced post-synth in run_bitstream.tcl after VPHY derived clocks exist.
# -----------------------------------------------------------------------------

# Si5324 148.500 MHz MGT Reference Clock to GTH Quad 128 (declared early for VPHY XDCs)
set_property PACKAGE_PIN R27 [get_ports mgtrefclk0_pad_p_in]
set_property PACKAGE_PIN R28 [get_ports mgtrefclk0_pad_n_in]
create_clock -period 6.734 -name mgtrefclk0 [get_ports mgtrefclk0_pad_p_in]

# -----------------------------------------------------------------------------
# 2. False Path Constraints
# -----------------------------------------------------------------------------
# VSYNC CDC Synchronizer (cuts all paths arriving at synchronizer register chain)
set_false_path -to [get_cells -hierarchical *vtc_vsync_sync_reg*]

# Physical System Reset
set_false_path -through [get_ports sys_rst]

# -----------------------------------------------------------------------------
# 3. Physical Package Pin & IOSTANDARD Assignments (ZCU102 Bank 44, 65, 49, 50, GTH)
# -----------------------------------------------------------------------------
# Official ZCU102 UG1182 CPU_RESET (SW20, Bank 44 VCC3V3, Active-HIGH)
set_property PACKAGE_PIN AM13     [get_ports sys_rst]
set_property IOSTANDARD  LVCMOS33 [get_ports sys_rst]

# TMDS Serial Data Lanes (GTHE4 Channels X0Y4, X0Y5, X0Y6)
set_property PACKAGE_PIN T29 [get_ports {phy_txp_out[0]}]
set_property PACKAGE_PIN T30 [get_ports {phy_txn_out[0]}]
set_property PACKAGE_PIN R31 [get_ports {phy_txp_out[1]}]
set_property PACKAGE_PIN R32 [get_ports {phy_txn_out[1]}]
set_property PACKAGE_PIN P29 [get_ports {phy_txp_out[2]}]
set_property PACKAGE_PIN P30 [get_ports {phy_txn_out[2]}]

# Differential TMDS Clock Output Pair (Bank 65 HP, 1.8V VCCO)
set_property PACKAGE_PIN AF6 [get_ports tx_tmds_clk_p]
set_property PACKAGE_PIN AG6 [get_ports tx_tmds_clk_n]
set_property IOSTANDARD LVDS [get_ports tx_tmds_clk_p]
set_property IOSTANDARD LVDS [get_ports tx_tmds_clk_n]

# HDMI Control I2C Bus (Bank 49 HD, 3.3V VCCO)
set_property PACKAGE_PIN F15 [get_ports hdmi_ctl_iic_scl_io]
set_property IOSTANDARD LVCMOS33 [get_ports hdmi_ctl_iic_scl_io]
set_property PACKAGE_PIN F16 [get_ports hdmi_ctl_iic_sda_io]
set_property IOSTANDARD LVCMOS33 [get_ports hdmi_ctl_iic_sda_io]

# HDMI TX Retimer / Clock Generator / HPD Control Signals (Bank 49 HD, 3.3V)
set_property PACKAGE_PIN B15 [get_ports hdmi_tx_en]
set_property IOSTANDARD LVCMOS33 [get_ports hdmi_tx_en]
set_property PACKAGE_PIN J12 [get_ports si5324_rst_b]
set_property IOSTANDARD LVCMOS33 [get_ports si5324_rst_b]
set_property PACKAGE_PIN B16 [get_ports hdmi_tx_hpd]
set_property IOSTANDARD LVCMOS33 [get_ports hdmi_tx_hpd]
set_property PACKAGE_PIN H12 [get_ports si5324_lol]
set_property IOSTANDARD LVCMOS33 [get_ports si5324_lol]

# -----------------------------------------------------------------------------
# 4. DRC Waiver Configuration & Clock Modes
# Note: DRC check waivers (REQP-1670, NSTD-1, UCIO-1) are applied via TCL in
# scripts/run_bitstream.tcl to avoid XDC [Vivado 12-4430] Critical Warnings.
# -----------------------------------------------------------------------------
set_property PHASESHIFT_MODE LATENCY [get_cells -hierarchical *adv*]





