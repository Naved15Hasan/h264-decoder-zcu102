set script_dir [file dirname [file normalize [info script]]]
set vivado_root [file normalize "${script_dir}/.."]
# Script to verify all 256 bits of m_axi_mc_rdata in post_phys_opt.dcp
open_checkpoint ${vivado_root}/work/impl/post_phys_opt.dcp
puts "=== VERIFYING M_AXI_MC_RDATA NETS IN POST_PHYS_OPT.DCP ==="

set top_nets [get_nets -quiet m_axi_mc_rdata*]
set total_nets [llength $top_nets]
puts "Total m_axi_mc_rdata nets: $total_nets"

set undriven_count 0
set driven_count 0
set rpt_file [open "${vivado_root}/work/impl/c8_interface_width.rpt" w]
puts $rpt_file "=== C8 INTERFACE WIDTH NETLIST VERIFICATION REPORT ==="
puts $rpt_file "Total m_axi_mc_rdata nets: $total_nets"

for {set i 0} {$i < 256} {incr i} {
    set n [get_nets -quiet "m_axi_mc_rdata\[$i\]"]
    if {[llength $n] > 0} {
        set drv [get_pins -leaf -filter {DIRECTION == OUT} -of_objects $n]
        if {[llength $drv] > 0} {
            set drv_name [get_property NAME $drv]
            incr driven_count
            puts $rpt_file "bit $i: DRIVEN by $drv_name"
        } else {
            incr undriven_count
            puts $rpt_file "bit $i: UNDRIVEN (no driver pin)"
        }
    } else {
        incr undriven_count
        puts $rpt_file "bit $i: NOT FOUND"
    }
}

puts $rpt_file "Driven bits: $driven_count"
puts $rpt_file "Undriven bits: $undriven_count"
close $rpt_file

puts "Driven bits: $driven_count / 256"
puts "Undriven bits: $undriven_count"
if {$driven_count == 256 && $undriven_count == 0} {
    puts "SUCCESS: All 256 bits of m_axi_mc_rdata are actively driven in post_phys_opt.dcp!"
} else {
    puts "ERROR: m_axi_mc_rdata width verification failed!"
}
exit
