# Isolated Vivado 2024.1 P&R validation runner for wip_hdmi_tx/vivado/hdmi_tx
# Executes in hw/video_out/wip_hdmi_tx/work_val/ without altering the original files.
set verif_dir [file dirname [file normalize [info script]]]
set hdmi_root [file normalize "${verif_dir}/.."]
set wt_root   [file normalize "${hdmi_root}/../../.."]
set work_val  [file normalize "${hdmi_root}/work_val"]
set log_dir   [file normalize "${wt_root}/verif/artifacts/logs"]

file mkdir $work_val
file mkdir $log_dir
cd $work_val

set src_tcl "${hdmi_root}/vivado/hdmi_tx/build_hdmi_tx.tcl"
set fp [open $src_tcl r]
set tcl_body [read $fp]
close $fp

# Re-point relative paths to isolated work_val/ without modifying the original TCL
set patched [string map [list \
    {set proj_dir  [file normalize "./work_${proj_name}"]} "set proj_dir \[file normalize \"${work_val}/work_hdmi_tx_system\"\]" \
    {../../rtl/} "${hdmi_root}/rtl/" \
    {./hdmi_tx.xdc} "${hdmi_root}/vivado/hdmi_tx/hdmi_tx.xdc" \
    {./timing_summary.rpt} "${log_dir}/t2_hdmi_vivado_timing_summary.rpt" \
    {./drc.rpt} "${log_dir}/t2_hdmi_vivado_drc.rpt" \
    {./hdmi_tx_system.xsa} "${work_val}/hdmi_tx_system.xsa" \
    "puts \"=== ALL DONE: WORKSTREAM W4 HARDWARE BUILD PASSED ===\"" \
    "report_utilization -file \"${log_dir}/t2_hdmi_vivado_util.rpt\"\nreport_utilization -hierarchical -file \"${log_dir}/t2_hdmi_vivado_util_hier.rpt\"\nreport_methodology -file \"${log_dir}/t2_hdmi_vivado_methodology.rpt\"\ncatch { report_cdc -file \"${log_dir}/t2_hdmi_vivado_cdc.rpt\" }\ncatch { report_clock_interaction -file \"${log_dir}/t2_hdmi_vivado_clock_interaction.rpt\" }\nputs \"=== ALL DONE: WORKSTREAM W4 HARDWARE BUILD PASSED ===\"" \
] $tcl_body]

# Also remove trailing exit if present or add exit cleanly
set patched_file "${work_val}/build_hdmi_tx_isolated.tcl"
set wfp [open $patched_file w]
puts $wfp $patched
puts $wfp "exit"
close $wfp

source $patched_file
