# =============================================================================
# In-Place Update: Reconcile S_AXI_MC and f3_mc_cdc_fifo to 256-bit (C8 Fix)
# =============================================================================
set script_dir [file dirname [file normalize [info script]]]
set vivado_root [file normalize "${script_dir}/.."]
set repo_root  [file normalize "${vivado_root}/.."]
set proj_file  [file normalize "${vivado_root}/work/system_bd_proj/system_bd_proj.xpr"]

puts "Opening project: ${proj_file}"
open_project $proj_file

set bd_file [get_files system_bd.bd]
open_bd_design $bd_file

puts "Current f3_mc_cdc_fifo DATA_WIDTH: [get_property CONFIG.DATA_WIDTH [get_bd_cells f3_mc_cdc_fifo]]"
puts "Current S_AXI_MC DATA_WIDTH: [get_property CONFIG.DATA_WIDTH [get_bd_intf_ports S_AXI_MC]]"

puts "Updating f3_mc_cdc_fifo and S_AXI_MC to 256-bit data width..."
set_property -dict [list CONFIG.DATA_WIDTH {256}] [get_bd_cells f3_mc_cdc_fifo]
set_property -dict [list CONFIG.DATA_WIDTH {256}] [get_bd_intf_ports S_AXI_MC]

puts "Updated f3_mc_cdc_fifo DATA_WIDTH: [get_property CONFIG.DATA_WIDTH [get_bd_cells f3_mc_cdc_fifo]]"
puts "Updated S_AXI_MC DATA_WIDTH: [get_property CONFIG.DATA_WIDTH [get_bd_intf_ports S_AXI_MC]]"

puts "Validating Block Design..."
validate_bd_design
save_bd_design

puts "Resetting and regenerating BD output products..."
reset_target all $bd_file
set_property synth_checkpoint_mode None $bd_file
generate_target all $bd_file

puts "Regenerating BD top-level wrapper..."
set wrapper_path [make_wrapper -files $bd_file -top -force]
puts "make_wrapper returned: $wrapper_path"

# Copy or ensure wrapper is in the expected location if needed
set gen_wrapper "${vivado_root}/work/system_bd_proj/system_bd_proj.gen/sources_1/bd/system_bd/hdl/system_bd_wrapper.v"
set srcs_wrapper "${vivado_root}/work/system_bd_proj/system_bd_proj.srcs/sources_1/bd/system_bd/hdl/system_bd_wrapper.v"

puts "Checking wrapper locations:"
if {[file exists $gen_wrapper]} {
    puts "Found gen_wrapper: $gen_wrapper (mtime: [file mtime $gen_wrapper])"
}
if {[file exists $srcs_wrapper]} {
    puts "Found srcs_wrapper: $srcs_wrapper (mtime: [file mtime $srcs_wrapper])"
}

close_project
puts "Block Design 256-bit update completed successfully."
