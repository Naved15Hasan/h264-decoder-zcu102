set script_dir [file normalize [file dirname [info script]]]
set ip_root    [file normalize "${script_dir}/.."]
set hls_root   [file normalize "${ip_root}/.."]
set ws_root    [file normalize "${hls_root}/../.."]
set ip_repo    [file normalize "${hls_root}/../vivado/ip_repo/iqit"]
set mode "csim"
if {[info exists ::env(IP_HLS_MODE)]} {
    set mode $::env(IP_HLS_MODE)
}

open_project -reset proj_iqit
set_top iqit_top
set cflags "-I${ip_root}/src -I${hls_root}/common -I${hls_root}/cavlc/src"
add_files "${ip_root}/src/iqit_top_wrapper.cpp" -cflags $cflags
add_files "${ip_root}/src/iqit_ip_top.cpp" -cflags $cflags
add_files "${ip_root}/src/module07_iq_it.cpp" -cflags $cflags
add_files -tb "${ip_root}/tb/iqit_hls_tb.cpp" -cflags "${cflags} -DVERIF_ROOT=${ws_root}/verif"
add_files -tb "${hls_root}/cavlc/src/cavlc_ip_top.cpp" -cflags $cflags
add_files -tb "${hls_root}/cavlc/src/module06_cavlc.cpp" -cflags $cflags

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
    cosim_design -rtl verilog -tool xsim -argv "--fast_cosim"
}
if {$mode eq "export" || $mode eq "all"} {
    file mkdir $ip_repo
    export_design -rtl verilog -format ip_catalog -output "${ip_repo}/iqit_top.zip"
}
exit
