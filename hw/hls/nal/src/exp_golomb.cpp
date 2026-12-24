#include <stdio.h>
#include "exp_golomb.h"

void init_state(BitState& state, hls::stream<axis_byte_t>* in, hls::stream<ap_uint<8>>* out) {
    state.buffer = 0;
    state.bits_left = 0;
    state.bits_read = 0;
    state.in_stream = in;
    state.out_payload = out;
    state.zeros = 0;
    state.length = 0;
    state.eof = false;     state.fault = false;
    state.pending_count = 0;
}

ap_int<16> pull_next_byte(BitState& state) {
    if (state.eof && state.pending_count == 0) return -1;
    
    if (state.pending_count > 0) {
        ap_int<16> val = state.pending_bytes[0];
        state.pending_bytes[0] = state.pending_bytes[1];
        state.pending_bytes[1] = state.pending_bytes[2];
        state.pending_bytes[2] = state.pending_bytes[3];
        state.pending_count--;
        return val;
    }

    while (1) {
        if (state.in_stream->empty()) { state.eof = true; return -1; } // Safe exit for testbench
        axis_byte_t b = state.in_stream->read();
        
        if (b.data == 0x00) {
            state.zeros++;
        } 
        else if (b.data == 0x01 && state.zeros >= 2) {
            state.eof = true;
            state.zeros = 0;
            return 0;
        } 
        else if (b.data == 0x03 && state.zeros >= 2) {
            // Write zeros to output
            for (int i=0; i<state.zeros; i++) {
                state.out_payload->write(0x00);
                state.length++;
                state.pending_bytes[i] = 0x00;
            }
            state.pending_count = state.zeros;
            state.zeros = 0;
            
            ap_int<16> val = state.pending_bytes[0];
            state.pending_bytes[0] = state.pending_bytes[1];
            state.pending_bytes[1] = state.pending_bytes[2];
            state.pending_bytes[2] = state.pending_bytes[3];
            state.pending_count--;
            return val;
        } 
        else {
            for (int i=0; i<state.zeros; i++) {
                state.out_payload->write(0x00);
                state.length++;
                state.pending_bytes[i] = 0x00;
            }
            state.out_payload->write(b.data);
            state.length++;
            state.pending_bytes[state.zeros] = b.data;
            state.pending_count = state.zeros + 1;
            state.zeros = 0;
            
            ap_int<16> val = state.pending_bytes[0];
            state.pending_bytes[0] = state.pending_bytes[1];
            state.pending_bytes[1] = state.pending_bytes[2];
            state.pending_bytes[2] = state.pending_bytes[3];
            state.pending_count--;
            return val;
        }

        if (b.last) {
            for (int i=0; i<state.zeros; i++) {
                state.out_payload->write(0x00);
                state.length++;
                state.pending_bytes[i] = 0x00;
            }
            state.pending_count = state.zeros;
            state.eof = true;
            state.zeros = 0;
            
            if (state.pending_count > 0) {
                ap_int<16> val = state.pending_bytes[0];
                state.pending_bytes[0] = state.pending_bytes[1];
                state.pending_bytes[1] = state.pending_bytes[2];
                state.pending_bytes[2] = state.pending_bytes[3];
                state.pending_count--;
                return val;
            } else {
                return 0;
            }
        }
    }
}

void load_bits(BitState& state, int n) {
    while (state.bits_left < n) {
        if (!state.eof) {
            ap_int<16> b = pull_next_byte(state);
            if (state.eof && state.pending_count == 0 && b == -1) {
                break;
            } else {
                state.buffer = (state.buffer << 8) | (b & 0xFF);
                state.bits_left += 8;
                state.bits_read += 8;
                fprintf(stderr, "[DEBUG load_bits] pulled byte %02x, bits_read=%d, bits_left=%d\n", (unsigned int)b, (int)state.bits_read, (int)state.bits_left);
            }
        }
        if (state.eof && state.bits_left < n) {
            break;
        }
    }
}

ap_uint<32> read_bits(BitState& state, int n) {
    if (n == 0) return 0;
    load_bits(state, n);
    ap_uint<32> val = (state.buffer >> (state.bits_left - n)) & ((1ULL << n) - 1);
    state.bits_left -= n;
    fprintf(stderr, "[DEBUG read_bits] consumed %d bits, bits_read=%d, bits_left=%d\n", n, (int)state.bits_read, (int)state.bits_left);
    return val;
}

ap_uint<32> ue_v(BitState& state) {
    if (state.eof && state.bits_left == 0) {
        state.fault = true;
        return 0;
    }
    load_bits(state, 32);
    
    ap_uint<32> valid_buffer = (state.buffer >> (state.bits_left > 32 ? state.bits_left - 32 : 0)) << (32 - (state.bits_left > 32 ? 32 : state.bits_left));
    int lz = (state.bits_left == 0) ? 32 : __builtin_clz((unsigned int)valid_buffer);
    
    if (lz >= state.bits_left) {
        fprintf(stderr, "[FAULT] Prefix Truncation (lz=%d, bits_left=%d) ", lz, (int)state.bits_left);
        state.fault = true; 
        return 0;
    }
    
    if ((2 * lz + 1) > state.bits_left) {
        fprintf(stderr, "[FAULT] Suffix Truncation (lz=%d, bits_left=%d) ", lz, (int)state.bits_left);
        state.fault = true;
        return 0;
    }
    
    state.bits_left -= (lz + 1);
    ap_uint<32> rest = 0;
    if (lz > 0) {
        rest = read_bits(state, lz);
    }
    return (1ULL << lz) - 1 + rest;
}

// CRITICAL NOTE: On truncation/corruption fault, ue_v() and se_v() incidentally return 0.
// This 0 is NOT an error status code. 0 is a highly common, valid decoded value (e.g., slice_qp_delta = 0).
// Downstream consumers MUST NEVER treat a return value of 0 as evidence of a fault.
// The `state.fault` flag is the ONLY valid signal of corruption and must be checked independently.
ap_int<32> se_v(BitState& state) {
    ap_uint<32> code_num = ue_v(state);
    if (code_num % 2 == 1) {
        return (code_num + 1) / 2;
    } else {
        return -(code_num / 2);
    }
}
