# =============================================================================
# Late Asynchronous Clock Domain Groups (Implementation-Only, PROCESSING_ORDER LATE)
# Parsed after vid_phy_controller_0 LATE XDCs create derived tx_video_clk/txoutclk.
# =============================================================================
set_clock_groups -asynchronous \
    -group [get_clocks -of_objects [get_pins -hierarchical -filter {NAME =~ *zynq_ultra_ps_e*/pl_clk0}]] \
    -group [get_clocks -of_objects [get_pins -hierarchical -filter {NAME =~ *clk_wiz_0*/clk_out1}]] \
    -group [get_clocks -of_objects [get_pins -hierarchical -filter {NAME =~ *ddr4_0*/c0_ddr4_ui_clk}]] \
    -group [get_clocks -include_generated_clocks -of_objects [get_pins -hierarchical -filter {NAME =~ *vid_phy_controller*/tx_video_clk}]] \
    -group [get_clocks -include_generated_clocks -of_objects [get_pins -hierarchical -filter {NAME =~ *vid_phy_controller*/txoutclk}]]
