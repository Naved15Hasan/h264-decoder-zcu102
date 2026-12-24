# =============================================================================
# bench/host/impl_metrics.tcl -- post-route timing / area / power extraction
#
# Opens a routed checkpoint (read-only, nothing is written back to it) and emits
# the reports the benchmark report draws its implementation numbers from.
#
#   vivado -mode batch -nojournal -nolog -source bench/host/impl_metrics.tcl \
#          -tclargs <post_route.dcp> <out_dir> [<activity.saif> <saif_strip_path>]
#
# Outputs (in <out_dir>):
#   timing_summary.rpt        report_timing_summary (20 worst paths per group)
#   timing_paths_core.rpt     50 worst setup paths on the decoder core clock
#   clock_summary.csv         clock,period_ns,wns_ns,whs_ns,fmax_mhz,failing_ep
#   util.rpt / util_hier.rpt  flat + hierarchical utilization (depth 6)
#   util_cells.csv            per-instance LUT/FF/BRAM/URAM/DSP for the
#                             decoder sub-blocks (see CELLS_OF_INTEREST)
#   design_analysis.rpt       logic-level distribution, timing + congestion
#   clock_util.rpt, ram_util.rpt
#   power_vectorless.rpt      report_power, default vectorless activity
#   power_sweep.csv           total/dynamic power vs. global toggle rate
#   power_saif.rpt            only when a SAIF file is passed
#   (per-instance power: hierarchical section of power_vectorless.rpt)
# =============================================================================

if {[llength $argv] < 2} {
    puts "usage: impl_metrics.tcl <post_route.dcp> <out_dir> \[<activity.saif> <strip_path>\]"
    exit 2
}
set dcp     [lindex $argv 0]
set out     [lindex $argv 1]
set saif    [expr {[llength $argv] > 2 ? [lindex $argv 2] : ""}]
set saifstr [expr {[llength $argv] > 3 ? [lindex $argv 3] : ""}]
file mkdir $out

open_checkpoint $dcp

# ---------------------------------------------------------------- timing ----
report_timing_summary -max_paths 20 -report_unconstrained -warn_on_violation \
    -file $out/timing_summary.rpt

set fh [open $out/clock_summary.csv w]
puts $fh "clock,period_ns,wns_ns,tns_ns,whs_ns,failing_setup_ep,fmax_mhz"
foreach clk [get_clocks] {
    set per [get_property PERIOD $clk]
    if {$per eq "" || $per <= 0} { continue }
    set sp [get_timing_paths -to $clk -delay_type max -max_paths 1 -nworst 1 -quiet]
    set hp [get_timing_paths -to $clk -delay_type min -max_paths 1 -nworst 1 -quiet]
    if {[llength $sp] == 0} { continue }
    set wns [get_property SLACK $sp]
    set whs [expr {[llength $hp] ? [get_property SLACK $hp] : "NA"}]
    # Failing endpoints / TNS on this clock (setup)
    set fail [get_timing_paths -to $clk -delay_type max -slack_lesser_than 0 \
                  -max_paths 100000 -quiet]
    set tns 0.0
    foreach p $fail { set tns [expr {$tns + [get_property SLACK $p]}] }
    # Fmax estimate: the worst path would close at (period - WNS).
    set fmax [expr {1000.0 / ($per - $wns)}]
    puts $fh [format "%s,%.3f,%.3f,%.3f,%s,%d,%.2f" $clk $per $wns $tns $whs [llength $fail] $fmax]
}
close $fh

# Decoder core clock = the MMCM output that drives the decoder (clk_wiz_0 out1)
set core_clk [get_clocks -quiet -of_objects [get_pins -quiet -hier -filter {NAME =~ *clk_wiz_0*/clk_out1}]]
if {[llength $core_clk] == 0} { set core_clk [lindex [get_clocks *clk_out1*] 0] }
report_timing -to $core_clk -delay_type max -max_paths 50 -nworst 1 -sort_by slack \
    -input_pins -file $out/timing_paths_core.rpt

report_design_analysis -logic_level_distribution -logic_level_dist_paths 5000 \
    -timing -max_paths 50 -congestion -complexity -file $out/design_analysis.rpt
report_clock_utilization -file $out/clock_util.rpt
report_clock_interaction -file $out/clock_interaction.rpt

# ------------------------------------------------------------------ area ----
report_utilization -file $out/util.rpt
report_utilization -hierarchical -hierarchical_depth 6 -file $out/util_hier.rpt
report_ram_utilization -file $out/ram_util.rpt -quiet

# Per-instance roll-up for the blocks the report talks about. Patterns are
# matched against full hierarchical cell names; the first match wins.
set CELLS_OF_INTEREST {
    nal             *u_h264_decoder_top/u_nal
    cavlc           *u_h264_decoder_top/u_cavlc
    cavlc_iqit_fifo *u_h264_decoder_top/u_fifo_cavlc_iqit
    iqit            *u_h264_decoder_top/u_iqit
    intra_mode      *u_h264_decoder_top/u_mode_deriver
    residual_buf    *u_h264_decoder_top/u_res_buf
    intra_neighbor  *u_h264_decoder_top/u_intra_storage
    intrapred       *u_h264_decoder_top/u_intra
    motioncomp      *u_h264_decoder_top/u_mc
    recon           *u_h264_decoder_top/u_recon
    mv_neighbor     *u_h264_decoder_top/u_mv_storage
    deblock         *u_h264_decoder_top/u_deblock_ip
    dpb_memsys      *u_h264_decoder_top/u_dpb_memsys_ip
    outfmt_display  *u_h264_decoder_top/u_outfmt_ip
    decoder_total   *u_h264_decoder_top
    csc             *u_csc_ycbcr444_to_rgb888
    system_bd       *u_system_bd_wrapper
    dbg_hub         dbg_hub
}
# Numbers come from report_utilization -cells, i.e. Vivado's own site-level
# accounting (a LUT6_2 is one LUT, a DSP48E2 is one DSP), not a primitive count.
proc util_field {rpt label} {
    # first table row whose first column starts with $label -> "Used" column
    foreach line [split $rpt "\n"] {
        if {[regexp "^\\|\\s*${label}\\s*\\|\\s*(\[0-9.\]+)\\s*\\|" $line -> v]} { return $v }
    }
    return 0
}
set fh [open $out/util_cells.csv w]
puts $fh "block,instance,clb_lut,lut_logic,lut_mem,clb_ff,bram_tile,uram,dsp,carry8"
foreach {tag pat} $CELLS_OF_INTEREST {
    set c [lindex [lsort [get_cells -quiet -hier -filter "NAME =~ $pat && !IS_PRIMITIVE"]] 0]
    if {$c eq ""} { puts $fh "$tag,NOT_FOUND,,,,,,,,"; continue }
    set r [report_utilization -cells $c -return_string]
    puts $fh [format "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s" $tag $c \
        [util_field $r "CLB LUTs\\*?"] [util_field $r "LUT as Logic"] \
        [util_field $r "LUT as Memory"] [util_field $r "CLB Registers"] \
        [util_field $r "Block RAM Tile"] [util_field $r "URAM"] \
        [util_field $r "DSPs"] [util_field $r "CARRY8"]]
}
close $fh

# ----------------------------------------------------------------- power ----
# Vectorless estimate at Vivado defaults (12.5 % toggle, 0.5 static prob.).
# This is an ESTIMATE; the board INA226 measurement is the ground truth.
set_operating_conditions -ambient_temp 25 -quiet
report_power -file $out/power_vectorless.rpt -hierarchical_depth 6

# Sensitivity of the estimate to the global toggle-rate assumption.
set fh [open $out/power_sweep.csv w]
puts $fh "toggle_rate_pct,total_w,dynamic_w,static_w"
foreach tr {5 10 12.5 20 25 30} {
    set_switching_activity -default_toggle_rate $tr -default_static_probability 0.5
    set r [report_power -return_string]
    set tot NA; set dyn NA; set sta NA
    regexp {Total On-Chip Power \(W\)\s*\|\s*([0-9.]+)} $r -> tot
    regexp {Dynamic \(W\)\s*\|\s*([0-9.]+)} $r -> dyn
    regexp {Device Static \(W\)\s*\|\s*([0-9.]+)} $r -> sta
    puts $fh "$tr,$tot,$dyn,$sta"
}
close $fh
reset_switching_activity -default

if {$saif ne ""} {
    if {$saifstr ne ""} {
        read_saif -strip_path $saifstr $saif
    } else {
        read_saif $saif
    }
    report_power -file $out/power_saif.rpt -hierarchical_depth 6
}

puts "IMPL_METRICS_DONE out=$out"
exit 0
