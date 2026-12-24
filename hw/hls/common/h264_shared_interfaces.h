#ifndef H264_SHARED_INTERFACES_H
#define H264_SHARED_INTERFACES_H

#include <stdint.h>
#include <stdbool.h>

// -----------------------------------------------------------------------------
// Unified Slice Type Enum (ITU-T H.264 Table 7-6)
// -----------------------------------------------------------------------------
enum SliceType {
    SLICE_P  = 0,
    SLICE_B  = 1,
    SLICE_I  = 2,
    SLICE_SP = 3,
    SLICE_SI = 4
};

// Unified normalization function
// Modulo (st % 5) maps out-of-spec values (like 10) to valid-looking values (0),
// masking a real error. Subtraction maps it to out-of-range (>4), allowing fault detection.
inline uint8_t normalize_slice_type(uint32_t raw_slice_type) {
    return (raw_slice_type >= 5) ? (raw_slice_type - 5) : raw_slice_type;
}

// -----------------------------------------------------------------------------
// Unified Fault Codes
// -----------------------------------------------------------------------------
enum DecoderFaultCode {
    FAULT_NONE                       = 0,
    FAULT_UNSUPPORTED_SUBMB          = 1,  // P_8x8 / P_8x8ref0 in stream
    FAULT_UNSUPPORTED_I_PCM          = 2,  // I_PCM in stream
    FAULT_INVALID_MBTYPE             = 3,  // mb_type out of spec range
    FAULT_CBP_RANGE                  = 4,  // CBP out of range
    FAULT_COEFF_TOKEN_FAIL           = 5,  // No valid coeff_token codeword found
    FAULT_LEVEL_PREFIX_OVERFLOW      = 6,  // level_prefix >= 32 leading zeros
    FAULT_LEVEL_OVERFLOW             = 7,  // decoded level outside [-2048, 2047]
    FAULT_TOTAL_ZEROS_FAIL           = 8,  // No valid total_zeros codeword found
    FAULT_RUN_BEFORE_FAIL            = 9,  // No valid run_before codeword found
    FAULT_SLICE_BITSTREAM_UNDERRUN   = 10, // Bitstream exhausted unexpectedly
    FAULT_NON_BYTE_ALIGNED_ENTRY     = 11, // verification fault
    FAULT_UNSUPPORTED_MULTI_SLICE    = 12, // first_mb_in_slice != 0 in locked single-slice scope
    FAULT_UNSUPPORTED_NUM_REF        = 13, // num_ref_idx_l0_active != 1 in locked single-ref scope
    FAULT_UNSUPPORTED_RESOLUTION     = 14, // Unsupported picture resolution
    FAULT_SLICE_LENGTH_MISMATCH      = 15, // Stream truncation or trailing data excess/mismatch
    FAULT_INVALID_CHROMA_NC          = 16, // Invalid nC derivation for Chroma
    FAULT_INVALID_SLICE_TYPE         = 17  // Slice type out of range (0-4)
};

// -----------------------------------------------------------------------------
// Core Macroblock & Coefficient Handoff interface (CAVLC <-> IQIT)
// -----------------------------------------------------------------------------
struct CavlcAxiStreamBeat {
    int16_t  coeffs[16];        // TDATA: 16 coefficients in scan order (zero-filled)
    uint32_t tuser;             // TUSER sideband metadata
    bool     tlast;             // TLAST: 1 on last beat of macroblock
};

// TUSER Helper Packing & Unpacking Functions
inline uint32_t make_cavlc_tuser(uint8_t block_id, uint8_t mb_x, uint8_t mb_y,
                                 bool is_intra, bool is_skip, uint8_t qp,
                                 bool is_i16, bool is_last_block) {
    uint32_t tuser = 0;
    tuser |= ((uint32_t)(block_id & 0x1F));
    tuser |= ((uint32_t)(mb_x & 0x7F) << 5);
    tuser |= ((uint32_t)(mb_y & 0x7F) << 12);
    if (is_intra)      tuser |= (1U << 19);
    if (is_skip)       tuser |= (1U << 20);
    tuser |= ((uint32_t)(qp & 0x3F) << 21);
    if (is_i16)        tuser |= (1U << 27);
    if (is_last_block) tuser |= (1U << 28);
    return tuser;
}

inline uint8_t  tuser_get_block_id(uint32_t tuser)      { return (uint8_t)(tuser & 0x1F); }
inline uint8_t  tuser_get_mb_x(uint32_t tuser)          { return (uint8_t)((tuser >> 5) & 0x7F); }
inline uint8_t  tuser_get_mb_y(uint32_t tuser)          { return (uint8_t)((tuser >> 12) & 0x7F); }
inline bool     tuser_get_is_intra(uint32_t tuser)      { return (bool)((tuser >> 19) & 0x1); }
inline bool     tuser_get_is_skip(uint32_t tuser)       { return (bool)((tuser >> 20) & 0x1); }
inline uint8_t  tuser_get_qp(uint32_t tuser)            { return (uint8_t)((tuser >> 21) & 0x3F); }
inline bool     tuser_get_is_i16(uint32_t tuser)        { return (bool)((tuser >> 27) & 0x1); }
inline bool     tuser_get_is_last_block(uint32_t tuser) { return (bool)((tuser >> 28) & 0x1); }

#endif // H264_SHARED_INTERFACES_H
