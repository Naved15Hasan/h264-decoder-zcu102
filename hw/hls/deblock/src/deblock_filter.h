#ifndef DEBLOCK_FILTER_H
#define DEBLOCK_FILTER_H

#include <cstdint>
#include <hls_stream.h>
#include <ap_int.h>
#include "deblock_types.h"

// =====================================================================
// Top-Level Deblocking Filter Function Signature
// =====================================================================
void deblock_ip_top(
    hls::stream<ReconstructedMb>&    recon_in,
    hls::stream<DeblockMbMetadata>&  meta_in,
    hls::stream<DeblockedMb>&        deblock_out,
    hls::stream<DeblockFaultReport>& fault_out,
    hls::stream<DeblockDoneToken>&   done_out
);

// Narrow fixed-width math helpers for high-Fmax timing closure
typedef ap_int<13> db_s13_t;

inline int clip3(int lo, int hi, int v) {
#pragma HLS INLINE
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline db_s13_t clip3_s13(db_s13_t lo, db_s13_t hi, db_s13_t v) {
#pragma HLS INLINE
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline uint8_t clip1(int v) {
#pragma HLS INLINE
    if (v < 0) return 0;
    if (v > 255) return 255;
    return static_cast<uint8_t>(v);
}

inline uint8_t clip1_s13(db_s13_t v) {
#pragma HLS INLINE
    if (v < 0) return 0;
    if (v > 255) return 255;
    return static_cast<uint8_t>(v);
}

inline ap_uint<9> abs_diff_u8(uint8_t a, uint8_t b) {
#pragma HLS INLINE
    return (a >= b) ? static_cast<ap_uint<9> >(a - b) : static_cast<ap_uint<9> >(b - a);
}

#endif // DEBLOCK_FILTER_H
