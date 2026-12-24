#include "iqit_ip_top.h"
#include <cstring>

static inline void zero_residual(uint32_t frame_num, uint8_t mb_x, uint8_t mb_y, MacroblockResidual &res) {
#pragma HLS INLINE
    res.frame_num = frame_num;
    res.mb_addr = (uint16_t)mb_y * PIC_WIDTH_MBS + (uint16_t)mb_x;
ZERO_RES_2P:
    for (int k = 0; k < 128; k++) {
#pragma HLS PIPELINE II=1
        int y  = k >> 3;
        int x2 = (k & 7) << 1;
        res.residual_y[y][x2]     = 0;
        res.residual_y[y][x2 + 1] = 0;
        if (k < 32) {
            int cy  = k >> 2;
            int cx2 = (k & 3) << 1;
            res.residual_u[cy][cx2]     = 0;
            res.residual_u[cy][cx2 + 1] = 0;
            res.residual_v[cy][cx2]     = 0;
            res.residual_v[cy][cx2 + 1] = 0;
        }
    }
}

bool IqitIpTop::process_macroblock_stream(hls::stream<CavlcAxiStreamBeat> &in_stream,
                                          uint32_t frame_num,
                                          MacroblockResidual &out_res,
                                          int8_t chroma_qp_index_offset) {
    m_fault = IQIT_FAULT_NONE;

    if (in_stream.empty()) {
        m_fault = IQIT_FAULT_UNEXPECTED_BEAT;
        return false;
    }

    CavlcAxiStreamBeat b0 = in_stream.read();
    uint32_t tuser0 = b0.tuser;
    bool is_skip = tuser_get_is_skip(tuser0);
    uint8_t mb_x = tuser_get_mb_x(tuser0);
    uint8_t mb_y = tuser_get_mb_y(tuser0);
    uint8_t qp = tuser_get_qp(tuser0);
    bool is_i16 = tuser_get_is_i16(tuser0);

    // Case 1: P_Skip
    if (is_skip) {
        if (!b0.tlast) {
            m_fault = IQIT_FAULT_UNEXPECTED_BEAT;
            return false;
        }
        zero_residual(frame_num, mb_x, mb_y, out_res);
        return true;
    }

    uint8_t blk0_id = tuser_get_block_id(tuser0);

    // Case 2: Single beat CBP==0 metadata beat
    if (b0.tlast && !is_i16 && blk0_id == 0) {
        bool all_zero = true;
        for (int k = 0; k < 16; k++) {
#pragma HLS UNROLL
            if (b0.coeffs[k] != 0) { all_zero = false; break; }
        }
        if (all_zero) {
            zero_residual(frame_num, mb_x, mb_y, out_res);
            return true;
        }
    }

    // Case 3: Coded macroblock (single or multi-beat)
    bool has_block[27];
#pragma HLS ARRAY_PARTITION variable=has_block complete dim=1
    for (int i = 0; i < 27; i++) {
#pragma HLS UNROLL
        has_block[i] = false;
    }

    int16_t coeff_levels[27][16];
#pragma HLS ARRAY_PARTITION variable=coeff_levels complete dim=2

    if (blk0_id >= 27) {
        m_fault = IQIT_FAULT_INVALID_TUSER;
        return false;
    }
    has_block[blk0_id] = true;
    for (int k = 0; k < 16; k++) {
#pragma HLS UNROLL
        coeff_levels[blk0_id][k] = b0.coeffs[k];
    }

    if (!b0.tlast) {
        int beat_count = 1;
        while (true) {
#pragma HLS PIPELINE II=1
            if (in_stream.empty()) {
                m_fault = IQIT_FAULT_UNEXPECTED_BEAT;
                return false;
            }

            CavlcAxiStreamBeat b = in_stream.read();
            beat_count++;
            if (beat_count > 27) {
                m_fault = IQIT_FAULT_UNEXPECTED_BEAT;
                return false;
            }

            uint8_t b_id = tuser_get_block_id(b.tuser);
            if (b_id >= 27) {
                m_fault = IQIT_FAULT_INVALID_TUSER;
                return false;
            }
            has_block[b_id] = true;
            for (int k = 0; k < 16; k++) {
#pragma HLS UNROLL
                coeff_levels[b_id][k] = b.coeffs[k];
            }

            if (b.tlast) {
                break;
            }
        }
    }

    m_iqit.process_macroblock_coeffs(qp, is_i16, false, mb_x, mb_y, frame_num,
                                    has_block, coeff_levels, out_res, chroma_qp_index_offset);
    if (m_iqit.was_clamped()) {
        m_fault = IQIT_FAULT_SATURATION_CLAMP;
        return false;
    }
    return true;
}

bool IqitIpTop::process_slice_stream(hls::stream<CavlcAxiStreamBeat> &in_stream,
                                     uint32_t frame_num,
                                     uint16_t num_mbs,
                                     hls::stream<MacroblockResidual> &out_stream,
                                     int8_t chroma_qp_index_offset) {
    for (uint16_t m = 0; m < num_mbs; m++) {
        MacroblockResidual res;
        if (!process_macroblock_stream(in_stream, frame_num, res, chroma_qp_index_offset)) {
            return false;
        }
        out_stream.write(res);
    }
    return true;
}
