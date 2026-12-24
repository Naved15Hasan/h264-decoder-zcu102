#include "module06_cavlc.h"
#include "vlc_tables_2d.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// NCBP tables from JM 19.1 vlc.h (for ChromaArrayType = 1 / 4:2:0)
static const uint8_t NCBP_INTRA[48] = {
    47, 31, 15,  0, 23, 27, 29, 30,  7, 11, 13, 14,
    39, 43, 45, 46, 16,  3,  5, 10, 12, 19, 21, 26,
    28, 35, 37, 42, 44,  1,  2,  4,  8, 17, 18, 20,
    24,  6,  9, 22, 25, 32, 33, 34, 36, 40, 38, 41
};

static const uint8_t NCBP_INTER[48] = {
     0, 16,  1,  2,  4,  8, 32,  3,  5, 10, 12, 15,
    47,  7, 11, 13, 14,  6,  9, 31, 35, 37, 42, 44,
    33, 34, 36, 40, 39, 43, 45, 46, 17, 18, 20, 24,
    19, 21, 26, 28, 23, 27, 29, 30, 22, 25, 38, 41
};

CavlcDecoder::CavlcDecoder()
    : m_slice_type(SLICE_I), m_slice_qp(26), m_curr_qp(26), m_cod_counter(-1), m_left_avail(false) {
#pragma HLS INLINE
    for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
        for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
            m_curr_luma[y][x] = 0;
        }
        m_left_luma[y] = 0;
    }
    for (int y = 0; y < 2; y++) {
#pragma HLS UNROLL
        for (int x = 0; x < 2; x++) {
#pragma HLS UNROLL
            m_curr_cb[y][x] = 0;
            m_curr_cr[y][x] = 0;
        }
        m_left_cb[y] = 0;
        m_left_cr[y] = 0;
    }
}

void CavlcDecoder::reset_slice(uint8_t slice_type, uint8_t slice_qp) {
#pragma HLS INLINE
    m_slice_type = slice_type;
    m_slice_qp = slice_qp;
    m_curr_qp = slice_qp;
    m_cod_counter = -1;
    m_left_avail = false;

    for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
        for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
            m_curr_luma[y][x] = 0;
        }
        m_left_luma[y] = 0;
    }
    for (int y = 0; y < 2; y++) {
#pragma HLS UNROLL
        for (int x = 0; x < 2; x++) {
#pragma HLS UNROLL
            m_curr_cb[y][x] = 0;
            m_curr_cr[y][x] = 0;
        }
        m_left_cb[y] = 0;
        m_left_cr[y] = 0;
    }
}

int16_t CavlcDecoder::derive_nc_luma(uint8_t mb_x, uint8_t mb_y, uint8_t bx, uint8_t by) {
    bool avail_a = false;
    uint8_t nA = 0;
    if (bx > 0) {
        avail_a = true;
        nA = m_curr_luma[by][bx - 1];
    } else if (m_left_avail) {
        avail_a = true;
        nA = m_left_luma[by];
    }

    bool avail_b = false;
    uint8_t nB = 0;
    if (by > 0) {
        avail_b = true;
        nB = m_curr_luma[by - 1][bx];
    } else if (mb_y > 0) {
        avail_b = true;
        nB = m_line_luma[mb_x * 4 + bx];
    }

    if (avail_a && avail_b) {
        return (int16_t)((nA + nB + 1) >> 1);
    } else if (avail_a) {
        return (int16_t)nA;
    } else if (avail_b) {
        return (int16_t)nB;
    } else {
        return 0;
    }
}

int16_t CavlcDecoder::derive_nc_luma_dc(uint8_t mb_x, uint8_t mb_y) {
    bool avail_a = m_left_avail;
    uint8_t nA = avail_a ? m_left_luma[0] : 0;

    bool avail_b = (mb_y > 0);
    uint8_t nB = avail_b ? m_line_luma[mb_x * 4 + 0] : 0;

    if (avail_a && avail_b) {
        return (int16_t)((nA + nB + 1) >> 1);
    } else if (avail_a) {
        return (int16_t)nA;
    } else if (avail_b) {
        return (int16_t)nB;
    } else {
        return 0;
    }
}

int16_t CavlcDecoder::derive_nc_chroma(uint8_t mb_x, uint8_t mb_y, uint8_t uv, uint8_t bx, uint8_t by) {
    bool avail_a = false;
    uint8_t nA = 0;
    if (bx > 0) {
        avail_a = true;
        nA = (uv == 0) ? m_curr_cb[by][bx - 1] : m_curr_cr[by][bx - 1];
    } else if (m_left_avail) {
        avail_a = true;
        nA = (uv == 0) ? m_left_cb[by] : m_left_cr[by];
    }

    bool avail_b = false;
    uint8_t nB = 0;
    if (by > 0) {
        avail_b = true;
        nB = (uv == 0) ? m_curr_cb[by - 1][bx] : m_curr_cr[by - 1][bx];
    } else if (mb_y > 0) {
        avail_b = true;
        nB = (uv == 0) ? m_line_cb[mb_x * 2 + bx] : m_line_cr[mb_x * 2 + bx];
    }

    if (avail_a && avail_b) {
        return (int16_t)((nA + nB + 1) >> 1);
    } else if (avail_a) {
        return (int16_t)nA;
    } else if (avail_b) {
        return (int16_t)nB;
    } else {
        return 0;
    }
}

// Refactored fully combinational unrolled ROM lookup for coeff_token
bool CavlcDecoder::lookup_coeff_token(BitstreamReader &reader, int16_t nC, uint8_t &total_coeff, uint8_t &trailing_ones) {
#pragma HLS INLINE
#pragma HLS ARRAY_PARTITION variable=coeff_token_chromaDC_tbl complete dim=0
#pragma HLS ARRAY_PARTITION variable=coeff_token_luma_tbl complete dim=0

    if (nC >= 8) {
        uint32_t code = reader.read_u(6);
        trailing_ones = code & 3;
        uint32_t c = code >> 2;
        if (c == 0 && trailing_ones == 3) {
            trailing_ones = 0;
            total_coeff = 0;
        } else {
            total_coeff = c + 1;
        }
        return true;
    }

    if (nC == -1) {
        // Chroma DC (14 entries, max codeword length 8 bits) - fully parallel OR reduction
        uint8_t peek = (uint8_t)reader.peek_bits(8);
        uint8_t match_len = 0;
        uint8_t match_tc = 0;
        uint8_t match_t1 = 0;
        bool found = false;
        for (uint8_t i = 0; i < 14; i++) {
#pragma HLS UNROLL
            uint8_t len = coeff_token_chromaDC_tbl[i].len;
            if (len > 0 && ((peek & coeff_token_chromaDC_tbl[i].mask) == coeff_token_chromaDC_tbl[i].cod_aligned)) {
                match_len |= len;
                match_tc |= coeff_token_chromaDC_tbl[i].total_coeff;
                match_t1 |= coeff_token_chromaDC_tbl[i].trailing_ones;
                found = true;
            }
        }
        if (found) {
            reader.flush_bits(match_len);
            total_coeff = match_tc;
            trailing_ones = match_t1;
            return true;
        }
    } else {
        // Luma / Chroma AC: 3 rows with constant row index to eliminate mux chains
        uint8_t row = (nC < 2) ? 0 : ((nC < 4) ? 1 : 2);
        uint16_t peek = (uint16_t)reader.peek_bits(16);
        uint8_t match_len = 0;
        uint8_t match_tc = 0;
        uint8_t match_t1 = 0;
        bool found = false;

        if (row == 0) {
            for (uint8_t i = 0; i < 62; i++) {
#pragma HLS UNROLL
                uint8_t len = coeff_token_luma_tbl[0][i].len;
                if (len > 0 && ((peek & coeff_token_luma_tbl[0][i].mask) == coeff_token_luma_tbl[0][i].cod_aligned)) {
                    match_len |= len;
                    match_tc |= coeff_token_luma_tbl[0][i].total_coeff;
                    match_t1 |= coeff_token_luma_tbl[0][i].trailing_ones;
                    found = true;
                }
            }
        } else if (row == 1) {
            for (uint8_t i = 0; i < 62; i++) {
#pragma HLS UNROLL
                uint8_t len = coeff_token_luma_tbl[1][i].len;
                if (len > 0 && ((peek & coeff_token_luma_tbl[1][i].mask) == coeff_token_luma_tbl[1][i].cod_aligned)) {
                    match_len |= len;
                    match_tc |= coeff_token_luma_tbl[1][i].total_coeff;
                    match_t1 |= coeff_token_luma_tbl[1][i].trailing_ones;
                    found = true;
                }
            }
        } else {
            for (uint8_t i = 0; i < 62; i++) {
#pragma HLS UNROLL
                uint8_t len = coeff_token_luma_tbl[2][i].len;
                if (len > 0 && ((peek & coeff_token_luma_tbl[2][i].mask) == coeff_token_luma_tbl[2][i].cod_aligned)) {
                    match_len |= len;
                    match_tc |= coeff_token_luma_tbl[2][i].total_coeff;
                    match_t1 |= coeff_token_luma_tbl[2][i].trailing_ones;
                    found = true;
                }
            }
        }

        if (found) {
            reader.flush_bits(match_len);
            total_coeff = match_tc;
            trailing_ones = match_t1;
            return true;
        }
    }

    reader.set_fault(FAULT_COEFF_TOKEN_FAIL);
    return false;
}

// Refactored fully combinational unrolled ROM lookup for total_zeros
bool CavlcDecoder::lookup_total_zeros(BitstreamReader &reader, uint8_t total_coeff, uint8_t max_coeffs, bool is_chroma_dc, uint8_t &total_zeros) {
#pragma HLS INLINE
#pragma HLS ARRAY_PARTITION variable=total_zeros_chromaDC_tbl complete dim=0
#pragma HLS ARRAY_PARTITION variable=total_zeros_16_tbl complete dim=0

    if (total_coeff >= max_coeffs) {
        total_zeros = 0;
        return true;
    }

    if (is_chroma_dc) {
        if (total_coeff >= 1 && total_coeff <= 3) {
            uint8_t row = total_coeff - 1;
            uint8_t peek = (uint8_t)reader.peek_bits(3);
            uint8_t match_len = 0;
            uint8_t match_zeros = 0;
            bool found = false;
            for (uint8_t i = 0; i < 4; i++) {
#pragma HLS UNROLL
                uint8_t len = total_zeros_chromaDC_tbl[row][i].len;
                if (len > 0 && ((peek & total_zeros_chromaDC_tbl[row][i].mask) == total_zeros_chromaDC_tbl[row][i].cod_aligned)) {
                    match_len |= len;
                    match_zeros |= total_zeros_chromaDC_tbl[row][i].zeros;
                    found = true;
                }
            }
            if (found) {
                reader.flush_bits(match_len);
                total_zeros = match_zeros;
                return true;
            }
        }
    } else {
        if (total_coeff >= 1 && total_coeff <= 15) {
            uint8_t row = total_coeff - 1;
            uint16_t peek = (uint16_t)reader.peek_bits(9);
            uint8_t match_len = 0;
            uint8_t match_zeros = 0;
            bool found = false;
            for (uint8_t i = 0; i < 16; i++) {
#pragma HLS UNROLL
                uint8_t len = total_zeros_16_tbl[row][i].len;
                if (len > 0 && ((peek & total_zeros_16_tbl[row][i].mask) == total_zeros_16_tbl[row][i].cod_aligned)) {
                    match_len |= len;
                    match_zeros |= total_zeros_16_tbl[row][i].zeros;
                    found = true;
                }
            }
            if (found) {
                reader.flush_bits(match_len);
                total_zeros = match_zeros;
                return true;
            }
        }
    }

    reader.set_fault(FAULT_TOTAL_ZEROS_FAIL);
    return false;
}

static inline bool decode_run_before_fast(uint16_t peek, uint8_t zeros_left, uint8_t &len, uint8_t &run) {
#pragma HLS INLINE
    static const uint8_t tbl_len[7][8] = {
        {1, 1, 1, 1, 1, 1, 1, 1},
        {2, 2, 2, 2, 1, 1, 1, 1},
        {2, 2, 2, 2, 2, 2, 2, 2},
        {3, 3, 2, 2, 2, 2, 2, 2},
        {3, 3, 3, 3, 2, 2, 2, 2},
        {3, 3, 3, 3, 3, 3, 2, 2},
        {0, 3, 3, 3, 3, 3, 3, 3}
    };
    static const uint8_t tbl_run[7][8] = {
        {1, 1, 1, 1, 0, 0, 0, 0},
        {2, 2, 1, 1, 0, 0, 0, 0},
        {3, 3, 2, 2, 1, 1, 0, 0},
        {4, 3, 2, 2, 1, 1, 0, 0},
        {5, 4, 3, 2, 1, 1, 0, 0},
        {1, 2, 4, 3, 6, 5, 0, 0},
        {0, 6, 5, 4, 3, 2, 1, 0}
    };
#pragma HLS ARRAY_PARTITION variable=tbl_len complete dim=0
#pragma HLS ARRAY_PARTITION variable=tbl_run complete dim=0

    uint8_t top3 = (uint8_t)((peek >> 8) & 7);
    uint8_t zl_idx = (zeros_left < 7) ? (uint8_t)(zeros_left - 1) : (uint8_t)6;
    uint8_t l = tbl_len[zl_idx][top3];
    uint8_t r = tbl_run[zl_idx][top3];
    if (l != 0) {
        len = l;
        run = r;
        return true;
    }
    uint8_t low8 = (uint8_t)(peek & 0xFF);
    if (low8 == 0) return false;
    uint8_t lz = (uint8_t)__builtin_clz((unsigned int)low8) - 24;
    len = (uint8_t)(4 + lz);
    run = (uint8_t)(7 + lz);
    return true;
}

// Direct fast combinational VLC decoder for run_before (Table 9-10)
bool CavlcDecoder::lookup_run_before(BitstreamReader &reader, uint8_t zeros_left, uint8_t &run_before) {
#pragma HLS INLINE
    if (zeros_left == 0) {
        run_before = 0;
        return true;
    }

    uint16_t peek = (uint16_t)reader.peek_bits(11);
    uint8_t len = 0, run = 0;
    if (!decode_run_before_fast(peek, zeros_left, len, run)) {
        reader.set_fault(FAULT_RUN_BEFORE_FAIL);
        return false;
    }

    reader.flush_bits(len);
    run_before = run;
    return true;
}

bool CavlcDecoder::decode_residual_block(BitstreamReader &reader, int16_t nC, uint8_t max_coeffs,
                                       uint8_t start_idx, uint8_t block_id, const char *block_type_name,
                                       DecodedBlock &blk_out) {

    blk_out.block_id = block_id;
#ifndef __SYNTHESIS__
    strncpy(blk_out.block_type_name, block_type_name, sizeof(blk_out.block_type_name) - 1);
#endif
    if (nC == -2) {
        reader.set_fault(FAULT_INVALID_CHROMA_NC);
        return false;
    }
    blk_out.nC = nC;
    blk_out.total_coeff = 0;
    blk_out.trailing_ones = 0;
    blk_out.num_levels = 0;
    for (int idx = 0; idx < 16; idx++) {
#pragma HLS UNROLL
#ifndef __SYNTHESIS__
        blk_out.levels_scan_order[idx] = 0;
#endif
        blk_out.coeff_level_scan[idx] = 0;
    }

    uint8_t tc = 0, t1 = 0;
    if (!lookup_coeff_token(reader, nC, tc, t1)) {
        return false;
    }

    blk_out.total_coeff = tc;
    blk_out.trailing_ones = t1;
    blk_out.num_levels = tc;

    if (tc == 0) {
        return true;
    }

    // Trailing ones signs (stored at k = tc - 1 down to tc - t1)
    int32_t levarr[16];
#pragma HLS ARRAY_PARTITION variable=levarr complete dim=1
    for (int idx = 0; idx < 16; idx++) {
#pragma HLS UNROLL
        levarr[idx] = 0;
    }

    if (t1 == 1) {
        uint32_t b = reader.read_u(1);
        levarr[tc - 1] = b ? -1 : 1;
    } else if (t1 == 2) {
        uint32_t b = reader.read_u(2);
        levarr[tc - 1] = (b & 2) ? -1 : 1;
        levarr[tc - 2] = (b & 1) ? -1 : 1;
    } else if (t1 == 3) {
        uint32_t b = reader.read_u(3);
        levarr[tc - 1] = (b & 4) ? -1 : 1;
        levarr[tc - 2] = (b & 2) ? -1 : 1;
        levarr[tc - 3] = (b & 1) ? -1 : 1;
    }

    // Level decoding loop: bounded 4-byte refill -> II=4 (down from II=8)
    reader.refill();
    uint8_t suffix_length = (tc > 10 && t1 < 3) ? 1 : 0;
    for (int k = (int)tc - 1 - (int)t1; k >= 0; k--) {
#pragma HLS PIPELINE II=4
#pragma HLS LOOP_TRIPCOUNT min=0 avg=4 max=16
        bool is_first = (k == (int)tc - 1 - (int)t1 && t1 < 3);

        reader.refill_4bytes();
        uint32_t w = reader.peek_bits_fast(32);
        if (w == 0) {
            reader.set_fault(FAULT_LEVEL_PREFIX_OVERFLOW);
            return false;
        }
        uint8_t level_prefix = (uint8_t)__builtin_clz(w);

        uint8_t levelSuffixSize = (level_prefix >= 15) ? (uint8_t)(level_prefix - 3) :
                                  ((level_prefix == 14 && suffix_length == 0) ? (uint8_t)4 : suffix_length);
        uint8_t total_bits = (level_prefix >= 15) ? (uint8_t)((level_prefix << 1) - 2) :
                             ((level_prefix == 14 && suffix_length == 0) ? (uint8_t)19 : (uint8_t)(level_prefix + 1 + suffix_length));
        uint32_t level_suffix = 0;
        if (total_bits <= 32) {
            if (levelSuffixSize > 0) {
                level_suffix = (w >> (32 - total_bits)) & ((1U << levelSuffixSize) - 1U);
            }
            reader.flush_bits(total_bits);
        } else {
            reader.set_fault(FAULT_LEVEL_OVERFLOW);
            return false;
        }

        uint32_t base = (((uint32_t)(level_prefix < 15 ? level_prefix : 15)) << suffix_length) + level_suffix;
        uint32_t add_term = 0;
        if (level_prefix == 15 && suffix_length == 0) {
            add_term = 15;
        } else if (level_prefix >= 16) {
            add_term = (suffix_length == 0 ? 15 : 0) + ((1U << (level_prefix - 3)) - 4096U);
        }
        if (is_first) {
            add_term += 2;
        }
        uint32_t level_code = base + add_term;

        uint32_t mag = (level_code >> 1) + 1;
        int32_t lev = (level_code & 1) ? -(int32_t)mag : (int32_t)mag;

        levarr[k] = lev;

        uint8_t next_s = suffix_length;
        if (next_s == 0) {
            next_s = (level_prefix >= 6 || (is_first && level_prefix >= 4)) ? 2 : 1;
        } else if (next_s < 6) {
            bool inc = (level_prefix >= 3) || (is_first && level_prefix >= 2);
            if (inc) next_s++;
        }
        suffix_length = next_s;
    }

    bool level_overflow = false;
    for (int idx = 0; idx < 16; idx++) {
#pragma HLS UNROLL
        if (idx < tc && (levarr[idx] < -2048 || levarr[idx] > 2047)) {
            level_overflow = true;
        }
    }
    if (level_overflow) {
        reader.set_fault(FAULT_LEVEL_OVERFLOW);
    }

    // Total zeros lookup
    uint8_t total_zeros = 0;
    bool is_chroma_dc = (nC == -1);
    if (!lookup_total_zeros(reader, tc, max_coeffs, is_chroma_dc, total_zeros)) {
        return false;
    }

    // Run before loop: pipelined at II=1
    uint8_t runarr[16];
#pragma HLS ARRAY_PARTITION variable=runarr complete dim=1
    for (int idx = 0; idx < 16; idx++) {
#pragma HLS UNROLL
        runarr[idx] = 0;
    }
    uint8_t zeros_left = total_zeros;
    bool run_fault = false;

    reader.refill();
    for (int i = (int)tc - 1; i > 0; i--) {
#pragma HLS PIPELINE II=2
#pragma HLS LOOP_TRIPCOUNT min=0 avg=4 max=15
        if (zeros_left > 0) {
            reader.refill_1byte();
            uint16_t peek = (uint16_t)reader.peek_bits_fast(11);
            uint8_t len = 0, rb = 0;
            if (!decode_run_before_fast(peek, zeros_left, len, rb)) {
                run_fault = true;
            }
            reader.flush_bits(len);
            runarr[i] = rb;
            zeros_left -= rb;
        } else {
            runarr[i] = 0;
        }
    }
    if (run_fault) {
        reader.set_fault(FAULT_RUN_BEFORE_FAIL);
        return false;
    }
    runarr[0] = zeros_left;

    // Reconstruction into scan-order levels
    int pos = start_idx;
    for (int k = 0; k < 16; k++) {
#pragma HLS PIPELINE II=1
        if (k < tc) {
            pos += runarr[k];
            if (pos < 16) {
                int32_t lev = levarr[k];
                if (lev > 2047) lev = 2047;
                if (lev < -2048) lev = -2048;
                blk_out.coeff_level_scan[pos] = (int16_t)lev;
            }
            pos += 1;
        }
    }

#ifndef __SYNTHESIS__
    for (uint8_t k = 0; k < 16; k++) {
#pragma HLS UNROLL
        if (k < tc) {
            blk_out.levels_scan_order[k] = levarr[k];
        }
    }
#endif

    return true;
}

// Intra4x4 mode parsing (inlined so decode_macroblock shares single read_ue)
static bool parse_intra4x4_payload(BitstreamReader &reader, MacroblockOutput &mb_out) {
#pragma HLS INLINE
#pragma HLS ARRAY_PARTITION variable=NCBP_INTRA complete dim=0

    for (int i = 0; i < 16; i++) {
#pragma HLS PIPELINE off
        uint32_t p = reader.peek_bits(4);
        bool prev_flag = (p >> 3) & 1;
        int8_t mode = -1;
        if (!prev_flag) {
            mode = (int8_t)(p & 7);
            reader.flush_bits(4);
        } else {
            reader.flush_bits(1);
        }
        mb_out.intra4x4_pred_mode[i] = mode;
    }
    mb_out.intra_chroma_mode = reader.read_ue();
    uint32_t cbp_code = reader.read_ue();
    if (cbp_code >= 48) { reader.set_fault(FAULT_CBP_RANGE); return false; }
    uint8_t cbp = NCBP_INTRA[cbp_code];
    mb_out.cbp_luma = cbp & 15;
    mb_out.cbp_chroma = cbp >> 4;
    return true;
}

static inline void parse_intra16_mode(uint32_t code, MacroblockOutput &mb_out) {
    mb_out.intra16_mode = (uint8_t)(code & 3);
    uint8_t q = (uint8_t)(code >> 2);
    mb_out.cbp_chroma = (q >= 3) ? (q - 3) : q;
    mb_out.cbp_luma = (code >= 12) ? 15 : 0;
}

static inline bool parse_inter_cbp(BitstreamReader &reader, MacroblockOutput &mb_out) {
#pragma HLS ARRAY_PARTITION variable=NCBP_INTER complete dim=0
    uint32_t cbp_code = reader.read_ue();
    if (cbp_code >= 48) { reader.set_fault(FAULT_CBP_RANGE); return false; }
    uint8_t cbp = NCBP_INTER[cbp_code];
    mb_out.cbp_luma = cbp & 15;
    mb_out.cbp_chroma = cbp >> 4;
    return true;
}

bool CavlcDecoder::decode_macroblock(BitstreamReader &reader, uint32_t frame_num, uint16_t mb_addr,
                                    uint8_t mb_x, uint8_t mb_y,
                                    MacroblockOutput &mb_out, DecodedBlock blocks_out[27], uint8_t &num_blocks) {
    if (mb_x == 0) {
        m_left_avail = false;
    }

    mb_out.frame_num = frame_num;
    mb_out.mb_addr = mb_addr;
    mb_out.mb_x = mb_x;
    mb_out.mb_y = mb_y;
    mb_out.is_skip = false;
    mb_out.is_intra = false;
    mb_out.is_i16 = false;
    mb_out.intra16_mode = 0;
    mb_out.intra_chroma_mode = 0;
    mb_out.cbp_luma = 0;
    mb_out.nz_coeff_luma = 0;
    mb_out.cbp_chroma = 0;
    mb_out.mb_qp_delta = 0;
    mb_out.qp = m_curr_qp;

    for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
        mb_out.mvd_l0[i][0] = 0;
        mb_out.mvd_l0[i][1] = 0;
    }
    for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
        mb_out.intra4x4_pred_mode[i] = -1;
    }
    num_blocks = 0;

    // Check P-skip
    if (m_slice_type == SLICE_P) {
        if (m_cod_counter == -1) {
            m_cod_counter = reader.read_ue();
        }
        if (m_cod_counter > 0) {
            m_cod_counter--;
            mb_out.is_skip = true;
            mb_out.mb_type = 0;
            mb_out.is_i16 = false;
#ifndef __SYNTHESIS__
            strcpy(mb_out.mb_type_name, "P_Skip");
#endif
            for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
                for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                    m_curr_luma[y][x] = 0;
                }
            }
            for (int y = 0; y < 2; y++) {
#pragma HLS UNROLL
                for (int x = 0; x < 2; x++) {
#pragma HLS UNROLL
                    m_curr_cb[y][x] = 0;
                    m_curr_cr[y][x] = 0;
                }
            }

            for (uint8_t bx = 0; bx < 4; bx++) {
#pragma HLS UNROLL
                m_line_luma[mb_x * 4 + bx] = 0;
            }
            for (uint8_t bx = 0; bx < 2; bx++) {
#pragma HLS UNROLL
                m_line_cb[mb_x * 2 + bx] = 0;
                m_line_cr[mb_x * 2 + bx] = 0;
            }
            m_left_luma[0] = 0; m_left_luma[1] = 0; m_left_luma[2] = 0; m_left_luma[3] = 0;
            m_left_cb[0] = 0; m_left_cb[1] = 0;
            m_left_cr[0] = 0; m_left_cr[1] = 0;
            m_left_avail = true;
            mb_out.cbp_luma = 0;
            mb_out.cbp_chroma = 0;
            mb_out.mb_qp_delta = 0;
            mb_out.qp = m_curr_qp;
            return true;
        } else {
            m_cod_counter = -1;
        }
    }

    // Read mb_type
    uint32_t raw_mb_type = reader.read_ue();

    bool is_i16 = false;
    if (m_slice_type == SLICE_I) {
        if (raw_mb_type == 0) {
            mb_out.is_intra = true;
            mb_out.mb_type = 0;
            mb_out.is_i16 = false;
#ifndef __SYNTHESIS__
            strcpy(mb_out.mb_type_name, "I_4x4");
#endif
            if (!parse_intra4x4_payload(reader, mb_out)) return false;
        } else if (raw_mb_type >= 1 && raw_mb_type <= 24) {
            is_i16 = true;
            mb_out.is_intra = true;
            mb_out.is_i16 = true;
            mb_out.mb_type = raw_mb_type;
            uint32_t code = raw_mb_type - 1;
            parse_intra16_mode(code, mb_out);
#ifndef __SYNTHESIS__
            snprintf(mb_out.mb_type_name, sizeof(mb_out.mb_type_name), "I_16x16_%d_%d_%d",
                     mb_out.intra16_mode, mb_out.cbp_chroma, (code >= 12) ? 1 : 0);
#endif
            mb_out.intra_chroma_mode = reader.read_ue();
        } else if (raw_mb_type == 25) {
            reader.set_fault(FAULT_UNSUPPORTED_I_PCM);
            return false;
        } else {
            reader.set_fault(FAULT_INVALID_MBTYPE);
            return false;
        }
    } else { // P-slice
        if (raw_mb_type == 0) {
            mb_out.mb_type = 0;
            mb_out.is_i16 = false;
#ifndef __SYNTHESIS__
            strcpy(mb_out.mb_type_name, "P_L0_16x16");
#endif
            mb_out.mvd_l0[0][0] = reader.read_se();
            mb_out.mvd_l0[0][1] = reader.read_se();
            if (!parse_inter_cbp(reader, mb_out)) return false;
        } else if (raw_mb_type == 1) {
            mb_out.mb_type = 1;
            mb_out.is_i16 = false;
#ifndef __SYNTHESIS__
            strcpy(mb_out.mb_type_name, "P_L0_L0_16x8");
#endif
            mb_out.mvd_l0[0][0] = reader.read_se(); mb_out.mvd_l0[0][1] = reader.read_se();
            mb_out.mvd_l0[2][0] = reader.read_se(); mb_out.mvd_l0[2][1] = reader.read_se();
            if (!parse_inter_cbp(reader, mb_out)) return false;
        } else if (raw_mb_type == 2) {
            mb_out.mb_type = 2;
            mb_out.is_i16 = false;
#ifndef __SYNTHESIS__
            strcpy(mb_out.mb_type_name, "P_L0_L0_8x16");
#endif
            mb_out.mvd_l0[0][0] = reader.read_se(); mb_out.mvd_l0[0][1] = reader.read_se();
            mb_out.mvd_l0[1][0] = reader.read_se(); mb_out.mvd_l0[1][1] = reader.read_se();
            if (!parse_inter_cbp(reader, mb_out)) return false;
        } else if (raw_mb_type == 3 || raw_mb_type == 4) {
            // In single-reference mode (num_ref_idx_l0_active == 1), P_8x8ref0 (4) has identical
            // syntax (no ref_idx_l0 bits in P_8x8 either) and downstream mv_neighbor_storage.v:87
            // already maps both mb_type 3 and 4 to part_shape=3. Still trap sub_mb_type != 0.
            mb_out.mb_type = (uint8_t)raw_mb_type;
            mb_out.is_i16 = false;
#ifndef __SYNTHESIS__
            strcpy(mb_out.mb_type_name, (raw_mb_type == 4) ? "P_8x8ref0" : "P_8x8");
#endif
            // Parse sub_mb_type for 4 partitions (Table 7-17)
            for (int i = 0; i < 4; i++) {
#pragma HLS PIPELINE off
                uint32_t sub_type = reader.read_ue();
                if (sub_type != 0) {
                    // Trap sub_mb_type 1, 2, 3 (8x4, 4x8, 4x4) per Decision D1
                    reader.set_fault(FAULT_UNSUPPORTED_SUBMB);
                    return false;
                }
            }
            // Parse 4 MVD pairs for the four 8x8 sub-partitions
            for (int i = 0; i < 4; i++) {
#pragma HLS PIPELINE off
                mb_out.mvd_l0[i][0] = reader.read_se();
                mb_out.mvd_l0[i][1] = reader.read_se();
            }
            if (!parse_inter_cbp(reader, mb_out)) return false;
        } else if (raw_mb_type == 5) {
            mb_out.is_intra = true;
            mb_out.mb_type = 5;
            mb_out.is_i16 = false;
#ifndef __SYNTHESIS__
            strcpy(mb_out.mb_type_name, "I_4x4");
#endif
            if (!parse_intra4x4_payload(reader, mb_out)) return false;
        } else if (raw_mb_type >= 6 && raw_mb_type <= 29) {
            is_i16 = true;
            mb_out.is_intra = true;
            mb_out.is_i16 = true;
            mb_out.mb_type = raw_mb_type;
            uint32_t code = raw_mb_type - 6;
            parse_intra16_mode(code, mb_out);
#ifndef __SYNTHESIS__
            snprintf(mb_out.mb_type_name, sizeof(mb_out.mb_type_name), "I_16x16_%d_%d_%d",
                     mb_out.intra16_mode, mb_out.cbp_chroma, (code >= 12) ? 1 : 0);
#endif
            mb_out.intra_chroma_mode = reader.read_ue();
        } else {
            reader.set_fault(FAULT_UNSUPPORTED_I_PCM);
            return false;
        }
    }
    mb_out.is_i16 = is_i16;

    // QP Delta
    if (mb_out.cbp_luma > 0 || mb_out.cbp_chroma > 0 || is_i16) {
        mb_out.mb_qp_delta = (int8_t)reader.read_se();
        int32_t new_qp = m_curr_qp + mb_out.mb_qp_delta;
        if (new_qp < 0) new_qp += 52;
        else if (new_qp >= 52) new_qp -= 52;
        m_curr_qp = new_qp;
    }
    mb_out.qp = m_curr_qp;

    // Residual Block Decoding (sequential bitstream order: do NOT unroll call sites)
    DecodedBlock blk;
    if (is_i16) {
        // Luma DC
        int16_t nC_dc = derive_nc_luma_dc(mb_x, mb_y);
        if (!decode_residual_block(reader, nC_dc, 16, 0, 0, "luma_dc", blk)) return false;
        blocks_out[num_blocks++] = blk;

        if (mb_out.cbp_luma > 0) {
            for (uint8_t i8x8 = 0; i8x8 < 4; i8x8++) {
                for (uint8_t i4x4 = 0; i4x4 < 4; i4x4++) {
                    uint8_t blkIdx = i8x8 * 4 + i4x4;
                    uint8_t bx = (i8x8 & 1) * 2 + (i4x4 & 1);
                    uint8_t by = (i8x8 >> 1) * 2 + (i4x4 >> 1);
                    int16_t nC = derive_nc_luma(mb_x, mb_y, bx, by);
                    if (!decode_residual_block(reader, nC, 15, 1, 1 + blkIdx, "luma_ac", blk)) return false;
                    m_curr_luma[by][bx] = blk.total_coeff;
                    if (blk.total_coeff > 0) {
                        mb_out.nz_coeff_luma |= (uint16_t)(1U << blkIdx);
                    }
                    blocks_out[num_blocks++] = blk;
                }
            }
        } else {
            for (int y = 0; y < 4; y++) {
#pragma HLS UNROLL
                for (int x = 0; x < 4; x++) {
#pragma HLS UNROLL
                    m_curr_luma[y][x] = 0;
                }
            }
        }
    } else {
        // I_4x4 or Inter: Luma 4x4
        for (uint8_t i8x8 = 0; i8x8 < 4; i8x8++) {
            if (mb_out.cbp_luma & (1 << i8x8)) {
                for (uint8_t i4x4 = 0; i4x4 < 4; i4x4++) {
                    uint8_t blkIdx = i8x8 * 4 + i4x4;
                    uint8_t bx = (i8x8 & 1) * 2 + (i4x4 & 1);
                    uint8_t by = (i8x8 >> 1) * 2 + (i4x4 >> 1);
                    int16_t nC = derive_nc_luma(mb_x, mb_y, bx, by);
                    if (!decode_residual_block(reader, nC, 16, 0, 1 + blkIdx, "luma_4x4", blk)) return false;
                    m_curr_luma[by][bx] = blk.total_coeff;
                    if (blk.total_coeff > 0) {
                        mb_out.nz_coeff_luma |= (uint16_t)(1U << blkIdx);
                    }
                    blocks_out[num_blocks++] = blk;
                }
            } else {
                for (uint8_t i4x4 = 0; i4x4 < 4; i4x4++) {
#pragma HLS UNROLL
                    uint8_t bx = (i8x8 & 1) * 2 + (i4x4 & 1);
                    uint8_t by = (i8x8 >> 1) * 2 + (i4x4 >> 1);
                    m_curr_luma[by][bx] = 0;
                }
            }
        }
    }

    // Chroma DC
    if (mb_out.cbp_chroma > 0) {
        if (!decode_residual_block(reader, -1, 4, 0, 17, "chroma_dc", blk)) return false;
        blocks_out[num_blocks++] = blk;

        if (!decode_residual_block(reader, -1, 4, 0, 18, "chroma_dc", blk)) return false;
        blocks_out[num_blocks++] = blk;
    }

    // Chroma AC
    if (mb_out.cbp_chroma == 2) {
        for (uint8_t blkIdx = 0; blkIdx < 4; blkIdx++) {
            uint8_t bx = blkIdx & 1;
            uint8_t by = blkIdx >> 1;
            int16_t nC = derive_nc_chroma(mb_x, mb_y, 0, bx, by);
            if (!decode_residual_block(reader, nC, 15, 1, 19 + blkIdx, "chroma_ac", blk)) return false;
            m_curr_cb[by][bx] = blk.total_coeff;
            blocks_out[num_blocks++] = blk;
        }

        for (uint8_t blkIdx = 0; blkIdx < 4; blkIdx++) {
            uint8_t bx = blkIdx & 1;
            uint8_t by = blkIdx >> 1;
            int16_t nC = derive_nc_chroma(mb_x, mb_y, 1, bx, by);
            if (!decode_residual_block(reader, nC, 15, 1, 23 + blkIdx, "chroma_ac", blk)) return false;
            m_curr_cr[by][bx] = blk.total_coeff;
            blocks_out[num_blocks++] = blk;
        }
    } else {
        m_curr_cb[0][0] = 0; m_curr_cb[0][1] = 0;
        m_curr_cb[1][0] = 0; m_curr_cb[1][1] = 0;
        m_curr_cr[0][0] = 0; m_curr_cr[0][1] = 0;
        m_curr_cr[1][0] = 0; m_curr_cr[1][1] = 0;
    }

    // Update line buffer & left MB context
    for (uint8_t bx = 0; bx < 4; bx++) {
#pragma HLS UNROLL
        m_line_luma[mb_x * 4 + bx] = m_curr_luma[3][bx];
    }
    for (uint8_t bx = 0; bx < 2; bx++) {
#pragma HLS UNROLL
        m_line_cb[mb_x * 2 + bx] = m_curr_cb[1][bx];
        m_line_cr[mb_x * 2 + bx] = m_curr_cr[1][bx];
    }
    for (uint8_t by = 0; by < 4; by++) {
#pragma HLS UNROLL
        m_left_luma[by] = m_curr_luma[by][3];
    }
    for (uint8_t by = 0; by < 2; by++) {
#pragma HLS UNROLL
        m_left_cb[by] = m_curr_cb[by][1];
        m_left_cr[by] = m_curr_cr[by][1];
    }
    m_left_avail = true;

    return true;
}
