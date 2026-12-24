# build_hdmi_tx.tcl - Complete Scripted Vivado Build for ZCU102 PL HDMI TX System
# Target Part: xczu9eg-ffvb1156-2-e
# Target Board: xilinx.com:zcu102:part0:3.4
# Tool: AMD Vivado 2024.2

set proj_name "hdmi_tx_system"
set proj_dir  [file normalize "./work_${proj_name}"]
set part      "xczu9eg-ffvb1156-2-e"
set board     "xilinx.com:zcu102:part0:3.4"

puts "================================================================="
puts "  STARTING WORKSTREAM W4: FULL VIVADO HARDWARE INTEGRATION"
puts "  Target Part:  $part"
puts "  Target Board: $board"
puts "================================================================="

# Create project
create_project -force $proj_name $proj_dir -part $part
set_property board_part $board [current_project]
set_property target_language Verilog [current_project]

# Add RTL sources
puts "--- Adding RTL Pipeline Sources ---"
add_files -fileset sources_1 [list \
    [file normalize "../../rtl/vtiming/vtiming_gen.sv"] \
    [file normalize "../../rtl/patterns/pattern_gen.sv"] \
    [file normalize "../../rtl/vtiming/vtiming_top.sv"] \
    [file normalize "../../rtl/hdmi_tx_link/tmds_encoder.sv"] \
    [file normalize "../../rtl/hdmi_tx_link/link_gearbox_cdc.sv"] \
    [file normalize "../../rtl/hdmi_tx_link/hdmi_tx_link_top.sv"] \
    [file normalize "../../rtl/hdmi_tx_pipeline.v"] \
]

# Add Constraints
puts "--- Adding Constraints ---"
add_files -fileset constrs_1 [file normalize "./hdmi_tx.xdc"]

# Create Block Design
create_bd_design "hdmi_tx_bd"

# 1. Zynq UltraScale+ MPSoC PS
puts "--- Creating Zynq UltraScale+ MPSoC ---"
set ps [create_bd_cell -type ip -vlnv xilinx.com:ip:zynq_ultra_ps_e:3.5 zynq_ultra_ps_e_0]
apply_bd_automation -rule xilinx.com:bd_rule:zynq_ultra_ps_e -config {apply_board_preset "1"} $ps

# Configure PS: PL0 clock 100MHz, enable M_AXI_HPM0_FPD
set_property -dict [list \
    CONFIG.PSU__FPGA_PL0_ENABLE {1} \
    CONFIG.PSU__CRL_APB__PL0_REF_CTRL__FREQMHZ {100} \
    CONFIG.PSU__USE__M_AXI_GP0 {1} \
    CONFIG.PSU__USE__M_AXI_GP1 {0} \
    CONFIG.PSU__USE__M_AXI_GP2 {0} \
] $ps

# 2. Reset Generators
# PS Domain Reset (100 MHz)
set ps_rst [create_bd_cell -type ip -vlnv xilinx.com:ip:proc_sys_reset:5.0 proc_sys_reset_0]

# TX User Clock Domain Reset (74.25 MHz)
set tx_rst [create_bd_cell -type ip -vlnv xilinx.com:ip:proc_sys_reset:5.0 proc_sys_reset_tx]

# Video Pixel Clock Domain Reset (148.5 MHz)
set vid_rst [create_bd_cell -type ip -vlnv xilinx.com:ip:proc_sys_reset:5.0 proc_sys_reset_video]

# 3. AXI SmartConnect (1 Slave, 3 Masters: IIC, Vid PHY, GPIO)
set axi_smc [create_bd_cell -type ip -vlnv xilinx.com:ip:smartconnect:1.0 smartconnect_0]
set_property CONFIG.NUM_MI {3} $axi_smc

# 4. AXI IIC for HDMI Control bus (F15/F16: Si5324, SN65DP159, EEPROM)
puts "--- Creating AXI IIC Master ---"
set axi_iic [create_bd_cell -type ip -vlnv xilinx.com:ip:axi_iic:2.1 axi_iic_0]
set_property CONFIG.USE_BOARD_FLOW {false} $axi_iic
make_bd_intf_pins_external [get_bd_intf_pins axi_iic_0/iic] -name "hdmi_ctl_iic"

# 5. AXI GPIO for Pattern Control (Output) and Link Status (Input)
puts "--- Creating AXI GPIO for Telemetry & Pattern Control ---"
set axi_gpio [create_bd_cell -type ip -vlnv xilinx.com:ip:axi_gpio:2.0 axi_gpio_0]
set_property -dict [list \
    CONFIG.C_GPIO_WIDTH {2} \
    CONFIG.C_ALL_OUTPUTS {1} \
    CONFIG.C_IS_DUAL {1} \
    CONFIG.C_GPIO2_WIDTH {8} \
    CONFIG.C_ALL_INPUTS_2 {1} \
] $axi_gpio

# Status Concat IP (8 bits into GPIO Channel 2)
set status_concat [create_bd_cell -type ip -vlnv xilinx.com:ip:xlconcat:2.1 status_concat]
set_property -dict [list \
    CONFIG.NUM_PORTS {6} \
    CONFIG.IN3_WIDTH {3} \
] $status_concat
connect_bd_net [get_bd_pins status_concat/dout] [get_bd_pins axi_gpio_0/gpio2_io_i]

# 6. Video PHY Controller (vid_phy_controller) in 20-bit HDMI TX Mode
puts "--- Creating Video PHY Controller (20-bit HDMI TX Mode) ---"
set vphy [create_bd_cell -type ip -vlnv xilinx.com:ip:vid_phy_controller:2.2 vid_phy_controller_0]
set_property -dict [list \
    CONFIG.C_Tx_Protocol {HDMI} \
    CONFIG.C_Rx_Protocol {None} \
    CONFIG.C_Tx_No_Of_Channels {3} \
    CONFIG.Tx_Max_GT_Line_Rate {5.94} \
    CONFIG.CHANNEL_SITE {X0Y4} \
    CONFIG.C_TX_PLL_SELECTION {0} \
    CONFIG.C_RX_PLL_SELECTION {6} \
    CONFIG.C_TX_REFCLK_SEL {0} \
    CONFIG.C_Use_GT_CH4_HDMI {false} \
    CONFIG.C_INPUT_PIXELS_PER_CLOCK {2} \
    CONFIG.C_Tx_Tmds_Clk_Buffer {bufg} \
    CONFIG.C_Tx_Video_Clk_Buffer {bufg} \
] $vphy

# 7. Custom RTL Video Pipeline Module (vtiming_top + hdmi_tx_link_top)
puts "--- Referencing hdmi_tx_pipeline RTL module ---"
set pipeline [create_bd_cell -type module -reference hdmi_tx_pipeline pipeline_0]

# 8. Constant VCC for enables
set const_vcc [create_bd_cell -type ip -vlnv xilinx.com:ip:xlconstant:1.1 const_vcc]

# ==============================================================================
# Clocks and Resets Wiring
# ==============================================================================

# PS 100 MHz Domain
connect_bd_net [get_bd_pins zynq_ultra_ps_e_0/pl_clk0] \
               [get_bd_pins proc_sys_reset_0/slowest_sync_clk] \
               [get_bd_pins zynq_ultra_ps_e_0/maxihpm0_fpd_aclk] \
               [get_bd_pins smartconnect_0/aclk] \
               [get_bd_pins axi_iic_0/s_axi_aclk] \
               [get_bd_pins axi_gpio_0/s_axi_aclk] \
               [get_bd_pins vid_phy_controller_0/vid_phy_axi4lite_aclk] \
               [get_bd_pins vid_phy_controller_0/vid_phy_sb_aclk] \
               [get_bd_pins vid_phy_controller_0/drpclk]

connect_bd_net [get_bd_pins zynq_ultra_ps_e_0/pl_resetn0] \
               [get_bd_pins proc_sys_reset_0/ext_reset_in] \
               [get_bd_pins proc_sys_reset_tx/ext_reset_in] \
               [get_bd_pins proc_sys_reset_video/ext_reset_in]

connect_bd_net [get_bd_pins proc_sys_reset_0/peripheral_aresetn] \
               [get_bd_pins smartconnect_0/aresetn] \
               [get_bd_pins axi_iic_0/s_axi_aresetn] \
               [get_bd_pins axi_gpio_0/s_axi_aresetn] \
               [get_bd_pins vid_phy_controller_0/vid_phy_axi4lite_aresetn] \
               [get_bd_pins vid_phy_controller_0/vid_phy_sb_aresetn]

# TX User Clock Domain (74.25 MHz from GT TXOUTCLK via BUFG_GT)
connect_bd_net [get_bd_pins vid_phy_controller_0/txoutclk] \
               [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_aclk] \
               [get_bd_pins proc_sys_reset_tx/slowest_sync_clk] \
               [get_bd_pins pipeline_0/txoutclk]

connect_bd_net [get_bd_pins proc_sys_reset_tx/peripheral_aresetn] \
               [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_aresetn] \
               [get_bd_pins pipeline_0/txoutclk_rst_n]

# Video Pixel Clock Domain (148.500 MHz from Vid PHY TX MMCM)
connect_bd_net [get_bd_pins vid_phy_controller_0/tx_video_clk] \
               [get_bd_pins proc_sys_reset_video/slowest_sync_clk] \
               [get_bd_pins pipeline_0/tx_video_clk]

connect_bd_net [get_bd_pins proc_sys_reset_video/peripheral_aresetn] \
               [get_bd_pins pipeline_0/tx_video_rst_n]

# ==============================================================================
# AXI Interconnect Wiring
# ==============================================================================
connect_bd_intf_net [get_bd_intf_pins zynq_ultra_ps_e_0/M_AXI_HPM0_FPD] [get_bd_intf_pins smartconnect_0/S00_AXI]
connect_bd_intf_net [get_bd_intf_pins smartconnect_0/M00_AXI] [get_bd_intf_pins axi_iic_0/S_AXI]
connect_bd_intf_net [get_bd_intf_pins smartconnect_0/M01_AXI] [get_bd_intf_pins vid_phy_controller_0/vid_phy_axi4lite]
connect_bd_intf_net [get_bd_intf_pins smartconnect_0/M02_AXI] [get_bd_intf_pins axi_gpio_0/S_AXI]

# ==============================================================================
# Video Pipeline to Video PHY Controller Data Wiring
# ==============================================================================
connect_bd_net [get_bd_pins const_vcc/dout] [get_bd_pins vid_phy_controller_0/tx_refclk_rdy]
connect_bd_net [get_bd_pins const_vcc/dout] [get_bd_pins vid_phy_controller_0/vid_phy_status_sb_tx_tready]

connect_bd_net [get_bd_pins pipeline_0/ch0_tdata]  [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch0_tdata]
connect_bd_net [get_bd_pins pipeline_0/ch0_tuser]  [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch0_tuser]
connect_bd_net [get_bd_pins pipeline_0/ch0_tvalid] [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch0_tvalid]
connect_bd_net [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch0_tready] [get_bd_pins pipeline_0/ch0_tready]

connect_bd_net [get_bd_pins pipeline_0/ch1_tdata]  [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch1_tdata]
connect_bd_net [get_bd_pins pipeline_0/ch1_tuser]  [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch1_tuser]
connect_bd_net [get_bd_pins pipeline_0/ch1_tvalid] [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch1_tvalid]
connect_bd_net [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch1_tready] [get_bd_pins pipeline_0/ch1_tready]

connect_bd_net [get_bd_pins pipeline_0/ch2_tdata]  [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch2_tdata]
connect_bd_net [get_bd_pins pipeline_0/ch2_tuser]  [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch2_tuser]
connect_bd_net [get_bd_pins pipeline_0/ch2_tvalid] [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch2_tvalid]
connect_bd_net [get_bd_pins vid_phy_controller_0/vid_phy_tx_axi4s_ch2_tready] [get_bd_pins pipeline_0/ch2_tready]

# Connect Pattern Control from AXI GPIO Channel 1
connect_bd_net [get_bd_pins axi_gpio_0/gpio_io_o] [get_bd_pins pipeline_0/pattern_mode]
connect_bd_net [get_bd_pins const_vcc/dout] [get_bd_pins pipeline_0/vid_out_locked]

# Connect Telemetry into Status Concat
connect_bd_net [get_bd_pins pipeline_0/link_ready]     [get_bd_pins status_concat/In0]
connect_bd_net [get_bd_pins pipeline_0/fifo_overflow]  [get_bd_pins status_concat/In1]
connect_bd_net [get_bd_pins pipeline_0/fifo_underflow] [get_bd_pins status_concat/In2]
connect_bd_net [get_bd_pins pipeline_0/link_state]     [get_bd_pins status_concat/In3]

# ==============================================================================
# External Physical Pins
# ==============================================================================
# Reference Clock Input (R27/R28)
create_bd_port -dir I mgtrefclk0_pad_p_in
create_bd_port -dir I mgtrefclk0_pad_n_in
connect_bd_net [get_bd_ports mgtrefclk0_pad_p_in] [get_bd_pins vid_phy_controller_0/mgtrefclk0_pad_p_in]
connect_bd_net [get_bd_ports mgtrefclk0_pad_n_in] [get_bd_pins vid_phy_controller_0/mgtrefclk0_pad_n_in]

# Serial TMDS Data Outputs (T29/T30, R31/R32, P29/P30)
create_bd_port -dir O -from 2 -to 0 phy_txp_out
create_bd_port -dir O -from 2 -to 0 phy_txn_out
connect_bd_net [get_bd_ports phy_txp_out] [get_bd_pins vid_phy_controller_0/phy_txp_out]
connect_bd_net [get_bd_ports phy_txn_out] [get_bd_pins vid_phy_controller_0/phy_txn_out]

# Differential TMDS Clock Outputs (AF6/AG6, LVDS Bank 65)
create_bd_port -dir O tx_tmds_clk_p
create_bd_port -dir O tx_tmds_clk_n
connect_bd_net [get_bd_ports tx_tmds_clk_p] [get_bd_pins vid_phy_controller_0/tx_tmds_clk_p]
connect_bd_net [get_bd_ports tx_tmds_clk_n] [get_bd_pins vid_phy_controller_0/tx_tmds_clk_n]

# Board Control Outputs (HDMI_TX_EN on B15, SI5324_RST on J12)
create_bd_port -dir O hdmi_tx_en
create_bd_port -dir O si5324_rst_b
connect_bd_net [get_bd_pins const_vcc/dout] [get_bd_ports hdmi_tx_en]
connect_bd_net [get_bd_pins const_vcc/dout] [get_bd_ports si5324_rst_b]

# Input Status Ports (HPD on B16, LOL on H12)
create_bd_port -dir I hdmi_tx_hpd
create_bd_port -dir I si5324_lol
connect_bd_net [get_bd_ports hdmi_tx_hpd] [get_bd_pins status_concat/In4]
connect_bd_net [get_bd_ports si5324_lol]  [get_bd_pins status_concat/In5]

# ==============================================================================
# Memory Mapping, Validation, and Wrapper
# ==============================================================================
puts "--- Assigning Memory Addresses ---"
assign_bd_address

puts "--- Validating Block Design ---"
validate_bd_design
save_bd_design

# Create Top HDL Wrapper
set bd_file [get_files "hdmi_tx_bd.bd"]
set top_wrapper [make_wrapper -files $bd_file -top]
add_files -norecurse $top_wrapper
set_property top [file rootname [file tail $top_wrapper]] [current_fileset]
update_compile_order -fileset sources_1

puts "=== Block Design Generated & Validated Successfully ==="

# Launch Synthesis
puts "=== Launching Synthesis ==="
launch_runs synth_1 -jobs 8
wait_on_run synth_1
if {[get_property STATUS [get_runs synth_1]] != "synth_design Complete!"} {
    puts "ERROR: Synthesis failed!"
    exit 1
}
puts "=== Synthesis Completed Successfully ==="

# Launch Implementation & Bitstream
puts "=== Launching Implementation & Bitstream Generation ==="
launch_runs impl_1 -to_step write_bitstream -jobs 8
wait_on_run impl_1
if {[get_property STATUS [get_runs impl_1]] != "write_bitstream Complete!"} {
    puts "ERROR: Implementation / Bitstream failed!"
    exit 1
}
puts "=== Bitstream Generated Successfully! ==="

# Open implemented design and generate timing & DRC reports
open_run impl_1
puts "=== Generating Reports ==="
report_timing_summary -file [file normalize "./timing_summary.rpt"]
report_drc -file [file normalize "./drc.rpt"]

# Check timing
set wns [get_property STATS.WNS [get_runs impl_1]]
set tns [get_property STATS.TNS [get_runs impl_1]]
puts "Timing Summary: WNS = $wns ns, TNS = $tns ns"

# Check GT placement
set gt_cells [get_cells -hierarchical -filter {PRIMITIVE_TYPE =~ ADVANCED.GT.*}]
puts "Transceiver Placements:"
foreach gt $gt_cells {
    puts "  $gt -> [get_property LOC $gt]"
}

# Export Hardware Platform (.xsa) for Software Driver (W5)
puts "=== Exporting Hardware Platform (.xsa) for Vitis ==="
write_hw_platform -fixed -include_bit -force -file [file normalize "./hdmi_tx_system.xsa"]
puts "Hardware platform written to [file normalize ./hdmi_tx_system.xsa]"

puts "=== ALL DONE: WORKSTREAM W4 HARDWARE BUILD PASSED ==="
