//recon
#ifndef H264_COMMON_TYPES_H
#define H264_COMMON_TYPES_H

#include <cstdint>
#include "hls_compat.h"

// =====================================================================
// FROZEN — residual interface from IQIT_IP
// IQIT_IP's actual output struct.
// NOTE: this struct is no longer used directly as an hls::stream<>
// payload anywhere in this module (see ResidualLuma4x4Beat /
// ResidualChromaMetaBeat below) — it aggregates to 6,144 bits on its
// own (before fault_code), which exceeds Vitis HLS 2024.2's 4,096-bit
// cap on a single stream port. Kept here as the documented shape of
// what IQIT_IP hands off; not wired to a port.
// =====================================================================
struct MacroblockResidual {
    uint32_t frame_num;
    uint16_t mb_addr;
    int16_t  residual_y[16][16]; // spatial 2D raster order
    int16_t  residual_u[8][8];   // spatial 2D raster order
    int16_t  residual_v[8][8];   // spatial 2D raster order
};

// =====================================================================
// FROZEN — IQIT_IP fault codes
// =====================================================================
enum IqitFaultCode {
    IQIT_FAULT_NONE              = 0,
    IQIT_FAULT_UNEXPECTED_BEAT   = 1, // underflow, or >27 beats for one MB
    IQIT_FAULT_SATURATION_CLAMP  = 2, // accumulator saturated at 16-bit narrowing
    IQIT_FAULT_INVALID_TUSER     = 3  // block_id >= 27, or corrupt MB coords
};

// =====================================================================
// FROZEN — TUSER 32-bit field layout.
// Software-friendly unpacked form of that bitfield, at MB (not per-beat)
// granularity — this module's control decision (I_4x4 vs. not) only needs
// is_intra / is_i16, but the rest is carried for completeness / future use.
// =====================================================================
struct MbTuser {
    uint8_t  block_id;      // [4:0]
    uint8_t  mb_x;          // [11:5]
    uint8_t  mb_y;          // [18:12]
    bool     is_intra;      // [19]
    bool     is_skip;       // [20]
    uint8_t  qp;            // [26:21]
    bool     is_i16;        // [27]
    bool     is_last_block; // [28]
};

// =====================================================================
// PROPOSED — MbResidualWithFault
// Carries the fault code alongside the residual
// data, all the way to wherever the add-and-clip happens (Module 10).
// Kept as a type for documentation/reference purposes only — NOT used
// as an hls::stream<> payload. Synthesizing residual_in as
// hls::stream<MbResidualWithFault> failed: aggregated bit-width 6,224
// exceeds Vitis HLS 2024.2's 4,096-bit single-port cap. Superseded, for
// port purposes, by ResidualLuma4x4Beat + ResidualChromaMetaBeat below.
// =====================================================================
struct MbResidualWithFault {
    MacroblockResidual residual;
    IqitFaultCode       fault_code;
};

// =====================================================================
// NEW — replaces MbResidualWithFault as an hls::stream<> payload.
// MbResidualWithFault (residual + fault_code) aggregates to 6,224 bits,
// which exceeds Vitis HLS 2024.2's 4096-bit hard cap on stream-port
// aggregation. residual_y[16][16] alone is 4,096 bits; add residual_u/v
// and there's no compaction mode that gets a single-beat
// MacroblockResidual-shaped transaction under the cap.
//
// Fix: split into one beat per 4x4 luma block (16 beats/MB, matching
// Pred4x4Block's existing per-block granularity) plus one beat carrying
// chroma + the MB-identity/fault fields that used to ride on the luma
// struct. Bit-width check:
//   ResidualLuma4x4Beat:    4*4*16 + 8            = 264 bits
//   ResidualChromaMetaBeat: 32+16+32 + 8*8*16*2   = 2,128 bits
// Both comfortably under 4,096.
// =====================================================================
struct ResidualLuma4x4Beat {
    int16_t samples[4][4];   // this block's residual window only —
                              // caller does not need BlockScanIdxToOrigin
                              // extraction from a full 16x16 plane for
                              // the I_4x4 path, since each beat already
                              // is that window.
    uint8_t block_scan_idx;  // 0-15, same H.264 6.4.3 scan order as
                              // Pred4x4Block/ReconFeedback4x4. Producer
                              // (IQIT_IP-side, once this is real) must tag
                              // beats in this same order — same integration
                              // risk BlockScanIdxToOrigin's comment already
                              // flags for the Module 08 side.
};

struct ResidualChromaMetaBeat {
    uint32_t      frame_num;
    uint16_t      mb_addr;
    IqitFaultCode fault_code;
    int16_t       residual_u[8][8];
    int16_t       residual_v[8][8];
};

// =====================================================================
// PROPOSED — MbDoneToken
// Provided as a scaffold for the per-MB commit
// signal, so that Module 10 and Module 11
// have a named signal to build against. Field layout is this module's
// contribution — nothing downstream consumes it yet,
// so this shape is not validated against a real consumer.
// =====================================================================
struct MbDoneToken {
    uint32_t frame_num;
    uint16_t mb_addr;
    uint8_t  mb_x;
    uint8_t  mb_y;
    bool     valid;
};

// =====================================================================
// NEW — Module 08 <-> Module 10 per-4x4-block handshake for I_4x4 MBs,
// the "interim protocol": Module 08
// predicts one 4x4 block, hands it here, and BLOCKS on the corresponding
// ReconFeedback4x4 before predicting the next block. Neither struct's
// exact shape was fixed by the protocol (it names the mechanism —
// pred4x4_out / recon_feedback — not the wire format), so this is this
// module's proposal for that shape, for the Module 08 side to
// confirm. Integration decisions are to be
// confirmed rather than assumed silently.
// =====================================================================
struct Pred4x4Block {
    uint8_t samples[4][4];   // predicted (pre-residual) luma samples
    uint8_t block_scan_idx;  // 0-15, H.264 6.4.3 luma 4x4 block scan order
};

struct ReconFeedback4x4 {
    uint8_t samples[4][4];   // true reconstructed (pred+residual, clipped)
    uint8_t block_scan_idx;  // echoes the index Module 08 sent, for a
                             // trivial mismatch check on Module 08's side
};

// =====================================================================
// Module 08 intra prediction output container (pre-streaming).
// Used internally by intra_pred_mb_top.
// =====================================================================
struct MbPrediction {
    uint32_t frame_num;
    uint16_t mb_addr;
    uint8_t  pred_y[16][16];
    uint8_t  pred_u[8][8];
    uint8_t  pred_v[8][8];
    bool     is_intra;
    IqitFaultCode fault;
};

// =====================================================================
// NEW — whole-MB prediction, used for every case that
// does NOT have the intra-MB sub-block dependency:
// I_16x16 luma, ALL chroma (regardless of MB type), and all inter (MC)
// macroblocks. Module 09's
// motion_comp.h and Module 08's I_16x16 path were each described only
// in prose, not as a shared struct, so this is proposed here as the
// common shape both feed into Module 10.
// =====================================================================
struct PredictedMb {
    uint8_t pred_y[16][16];
    uint8_t pred_u[8][8];
    uint8_t pred_v[8][8];
};

// =====================================================================
// RATIFIED — McOutTuser
// Module 09 egress sideband for debug, trace, and partition MV logging.
// Transmitted alongside PredictedMb over hls::stream<McOutTuser>.
// =====================================================================
struct McOutTuser {
    uint32_t frame_num;
    uint16_t mb_addr;
    bool     is_skip;      // true for P_Skip
    bool     is_intra;     // always false for Module 09 output
    int16_t  mv0_x;
    int16_t  mv0_y;
    int16_t  mv1_x;
    int16_t  mv1_y;
    uint8_t  part_shape;   // 0=16x16, 1=16x8, 2=8x16 (McPartShape enum value)
};


// =====================================================================
// NEW — fully reconstructed, pre-deblock macroblock. This is the data
// that lands in the shared
// on-chip line buffer ("populated by Module 10 ... read by Module 08"),
// and that Module 10 commits
// before any dependent neighbor read. Its exact struct shape is not
// specified anywhere upstream — proposed here.
// =====================================================================
#ifndef RECONSTRUCTED_MB_STRUCT_DEFINED
#define RECONSTRUCTED_MB_STRUCT_DEFINED
struct ReconstructedMb {
    uint32_t frame_num;
    uint16_t mb_addr;
    uint8_t  recon_y[16][16];
    uint8_t  recon_u[8][8];
    uint8_t  recon_v[8][8];
};
#endif

// =====================================================================
// NEW — per-MB fault passthrough report. The interface
// definition did not say where a fault code goes AFTER Module 10
// (only that a "top-level fault-aggregation register" should exist;
// pass-through-vs-suppress was settled only
// for THIS module's own add+clip behavior). This output exists so
// whoever builds that aggregation register
// has something to consume instead of
// Module 10 quietly dropping the fault code on the floor once it's done
// with it. This is this module's scaffold, same spirit as MbDoneToken —
// not a claim that the aggregation register itself now exists.
// =====================================================================
struct MbFaultReport {
    uint32_t      frame_num;
    uint16_t      mb_addr;
    IqitFaultCode fault_code;
};

#endif  // H264_COMMON_TYPES_H