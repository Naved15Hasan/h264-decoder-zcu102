set script_dir [file normalize [file dirname [info script]]]
set ip_root    [file normalize "${script_dir}/.."]
set hls_root   [file normalize "${ip_root}/.."]
set ws_root    [file normalize "${hls_root}/../.."]
set ip_repo    [file normalize "${hls_root}/../vivado/ip_repo/outfmt_display"]
set mode "csim"
if {[info exists ::env(IP_HLS_MODE)]} {
    set mode $::env(IP_HLS_MODE)
}

open_project -reset proj_outfmt
set_top outfmt_ip_top
set cflags "-I${ip_root}/src -I${hls_root}/common -I${hls_root}/dpb_memsys/src -I${hls_root}/deblock/src"
add_files "${ip_root}/src/outfmt_core.cpp" -cflags $cflags
add_files -tb "${ip_root}/tb/outfmt_tb.cpp" -cflags "${cflags} -DVERIF_ROOT=\\\"${ws_root}/verif\\\""
add_files -tb "${hls_root}/dpb_memsys/src/dpb_engines.cpp" -cflags $cflags
add_files -tb "${hls_root}/deblock/src/deblock_filter.cpp" -cflags $cflags

open_solution -reset "solution1" -flow_target vivado
set_part {xczu9eg-ffvb1156-2-e}
create_clock -period 5.000 -name default
config_rtl -reset state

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
    export_design -rtl verilog -format ip_catalog -output "${ip_repo}/outfmt_ip_top.zip"
}
exit
