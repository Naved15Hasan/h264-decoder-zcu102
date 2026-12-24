set script_dir [file normalize [file dirname [info script]]]
set ip_root    [file normalize "${script_dir}/.."]
set hls_root   [file normalize "${ip_root}/.."]
set ip_repo    [file normalize "${hls_root}/../vivado/ip_repo/nal"]
set mode "csim"
if {[info exists ::env(IP_HLS_MODE)]} {
    set mode $::env(IP_HLS_MODE)
}

open_project -reset proj_nal
set_top nal_family_top
add_files "${ip_root}/src/nal_family.cpp" -cflags "-I${ip_root}/src -I${hls_root}/common"
add_files "${ip_root}/src/exp_golomb.cpp" -cflags "-I${ip_root}/src -I${hls_root}/common"
add_files -tb "${ip_root}/tb/nal_family_tb.cpp" -cflags "-I${ip_root}/src -I${hls_root}/common"

open_solution -reset "solution1" -flow_target vivado
set_part {xczu9eg-ffvb1156-2-e}
create_clock -period 5.000 -name default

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
    export_design -rtl verilog -format ip_catalog -output "${ip_repo}/nal_family_top.zip"
}
exit
