#pragma once
#include <ap_int.h>
#include <hls_stream.h>
#include "nal_family.h"

struct BitState {
    ap_uint<64> buffer;
    int bits_left;
    ap_uint<32> bits_read;
    
    hls::stream<axis_byte_t>* in_stream;
    hls::stream<ap_uint<8>>* out_payload;
    
    ap_uint<8> zeros;
    ap_uint<32> length;
    bool eof;     bool fault;
    
    ap_uint<8> pending_bytes[4];
    ap_uint<3> pending_count;
};

void init_state(BitState& state, hls::stream<axis_byte_t>* in, hls::stream<ap_uint<8>>* out);
ap_int<16> pull_next_byte(BitState& state);
void load_bits(BitState& state, int n);
ap_uint<32> read_bits(BitState& state, int n);
ap_uint<32> ue_v(BitState& state);
ap_int<32> se_v(BitState& state);
