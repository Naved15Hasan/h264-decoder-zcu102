set script_dir [file normalize [file dirname [info script]]]
set ip_root    [file normalize "${script_dir}/.."]
set hls_root   [file normalize "${ip_root}/.."]
set ws_root    [file normalize "${hls_root}/../.."]
set ip_repo    [file normalize "${hls_root}/../vivado/ip_repo/motioncomp"]
set mode "csim"
if {[info exists ::env(IP_HLS_MODE)]} {
    set mode $::env(IP_HLS_MODE)
}

open_project -reset proj_motioncomp
set_top motion_comp_top
set cflags "-I${ip_root}/src -I${hls_root}/common"
add_files "${ip_root}/src/motion_comp.cpp" -cflags $cflags
add_files "${ip_root}/src/mc_fetch_engine.cpp" -cflags $cflags
add_files "${ip_root}/src/mc_egress_adapter.cpp" -cflags $cflags
add_files "${ip_root}/src/motion_comp_top.cpp" -cflags $cflags
add_files -tb "${ip_root}/tb/motion_comp_top_tb.cpp" -cflags "${cflags} -std=c++17 -DVERIF_ROOT=${ws_root}/verif"

open_solution -reset "solution1" -flow_target vivado
set_part {xczu9eg-ffvb1156-2-e}
create_clock -period 4.000 -name default

if {$mode eq "csim" || $mode eq "all"} {
    csim_design
}
if {$mode eq "syn" || $mode eq "export" || $mode eq "all"} {
    csynth_design
}
if {$mode eq "cosim" || $mode eq "all"} {
    cosim_design -rtl verilog -tool xsim
}
if {$mode eq "export" || $mode eq "all"} {
    file mkdir $ip_repo
    export_design -rtl verilog -format ip_catalog -output "${ip_repo}/motion_comp_top.zip"
}
exit
