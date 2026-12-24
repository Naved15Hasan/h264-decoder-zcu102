#include "cavlc_ip_top.h"

#ifndef __SYNTHESIS__
#include <cstring>
#include <cstdio>
#endif

static inline ap_uint<256> pack_meta_beat(const MacroblockOutput &mb_out) {
#pragma HLS INLINE
    ap_uint<256> meta_beat = 0;
    meta_beat(15, 0)   = mb_out.mb_addr;
    meta_beat(23, 16)  = mb_out.mb_x;
    meta_beat(31, 24)  = mb_out.mb_y;
    meta_beat(39, 32)  = mb_out.mb_type;
    meta_beat(40, 40)  = mb_out.is_intra;
    meta_beat(41, 41)  = mb_out.is_skip;
    meta_beat(42, 42)  = mb_out.is_i16;
    meta_beat(43, 43)  = 1;
    meta_beat(47, 44)  = mb_out.cbp_luma;
    meta_beat(49, 48)  = mb_out.cbp_chroma;
    meta_beat(55, 50)  = mb_out.qp;
    meta_beat(58, 56)  = (ap_uint<3>)(mb_out.intra_chroma_mode & 0x7);
    int offset = 64;
    for (int i = 0; i < 4; i++) {
#pragma HLS UNROLL
        meta_beat(offset + 15, offset)      = mb_out.mvd_l0[i][0];
        meta_beat(offset + 31, offset + 16) = mb_out.mvd_l0[i][1];
        offset += 32;
    }
    for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
        int8_t pm = mb_out.intra4x4_pred_mode[i];
        uint8_t enc = (pm < 0) ? 0xF : (uint8_t)(pm & 0x7);
        meta_beat(192 + i * 4 + 3, 192 + i * 4) = enc;
    }
    if (mb_out.is_intra) {
        meta_beat(175, 160) = mb_out.nz_coeff_luma;
    } else {
        meta_beat(207, 192) = mb_out.nz_coeff_luma;
    }
    return meta_beat;
}

bool CavlcIpTop::decode_slice_stream(hls::stream<uint8_t> &slice_data_stream,
                                     uint32_t slice_size_bytes, uint32_t initial_bit_pos,
                                     const SliceContext &ctx, uint32_t frame_num,
                                     hls::stream<CavlcAxiStreamBeat> &out_stream,
                                     hls::stream<ap_uint<256>> &meta_stream) {
    m_fault = FAULT_NONE;

    // Conformance check 1: In locked single-slice-per-frame scope, first_mb_in_slice MUST be 0
    if (ctx.first_mb_in_slice != 0) {
        m_fault = FAULT_UNSUPPORTED_MULTI_SLICE;
        return false;
    }

    // Conformance check 2: In locked single-reference scope, num_ref_idx_l0_active MUST be exactly 1
    if (ctx.num_ref_idx_l0_active != 1) {
        m_fault = FAULT_UNSUPPORTED_NUM_REF;
        return false;
    }

    // Conformance check 3: m_slice_type must be in standard range (0-4)
    if (ctx.slice_type > 4) {
        m_fault = FAULT_INVALID_SLICE_TYPE;
        return false;
    }
    // Conformance check 4: This IP only implements Baseline I/P slices
    if (ctx.slice_type != SLICE_P && ctx.slice_type != SLICE_I) {
        m_fault = FAULT_INVALID_SLICE_TYPE; // Treat unsupported valid slice types as invalid for this IP
        return false;
    }

    if (ctx.pic_width_in_mbs != PIC_WIDTH_MBS ||
        ctx.pic_height_in_mbs != PIC_HEIGHT_MBS)
    {
        m_fault = FAULT_UNSUPPORTED_RESOLUTION; // = 14
        return false;
    }

    BitstreamReader reader(slice_data_stream, slice_size_bytes, initial_bit_pos);
    m_decoder.reset_slice(ctx.slice_type, ctx.slice_qp);

    uint8_t mb_x = 0;
    uint8_t mb_y = 0;
    uint16_t end_mb_addr = ctx.first_mb_in_slice + ctx.num_mbs_in_slice;
    for (uint16_t mb_addr = ctx.first_mb_in_slice; mb_addr < end_mb_addr; mb_addr++) {
        MacroblockOutput mb_out;
        DecodedBlock blocks[27];
        uint8_t num_blocks = 0;

        if (mb_addr == end_mb_addr - 1) {
            reader.set_allow_eof(true);
        }

        if (!m_decoder.decode_macroblock(reader, frame_num, mb_addr, mb_x, mb_y, mb_out, blocks, num_blocks) || reader.get_fault() != FAULT_NONE) {
            CavlcFaultCode fault = reader.get_fault();
            if (fault == FAULT_SLICE_BITSTREAM_UNDERRUN) {
                m_fault = FAULT_SLICE_LENGTH_MISMATCH;
                #ifndef __SYNTHESIS__
                printf("[FAULT] Slice truncation: Stream exhausted before expected_mbs (mb_addr=%u, end_mb_addr=%u)\n", mb_addr, end_mb_addr);
                #endif
                return false;
            }
            m_fault = fault;
            return false;
        }

        mb_x++;
        if (mb_x == PIC_WIDTH_MBS) {
            mb_x = 0;
            mb_y++;
        }

        bool is_i16 = mb_out.is_i16;

        ap_uint<256> meta_beat = pack_meta_beat(mb_out);
        meta_stream.write(meta_beat);

        // Emit AXI4-Stream beats
        if (mb_out.is_skip) {
            // P_Skip single-beat convention per §7.2:
            // Exactly 1 beat with TLAST=1, TUSER[20]=1, zero payload
            CavlcAxiStreamBeat beat;
            for (int k = 0; k < 16; k++) beat.coeffs[k] = 0;
            beat.tuser = make_cavlc_tuser(0, mb_out.mb_x, mb_out.mb_y, false, true, mb_out.qp, false, true);
            beat.tlast = true;
            out_stream.write(beat);
        } else if (num_blocks == 0) {
            // CBP == 0: metadata beat with zero payload, TLAST=1
            CavlcAxiStreamBeat beat;
            for (int k = 0; k < 16; k++) beat.coeffs[k] = 0;
            beat.tuser = make_cavlc_tuser(0, mb_out.mb_x, mb_out.mb_y, mb_out.is_intra, false, mb_out.qp, is_i16, true);
            beat.tlast = true;
            out_stream.write(beat);
        } else {
            for (uint8_t b = 0; b < num_blocks; b++) {
                CavlcAxiStreamBeat beat;
                for (int k = 0; k < 16; k++) beat.coeffs[k] = blocks[b].coeff_level_scan[k];
                bool is_last = (b == num_blocks - 1);
                beat.tuser = make_cavlc_tuser(blocks[b].block_id, mb_out.mb_x, mb_out.mb_y,
                                              mb_out.is_intra, false, mb_out.qp, is_i16, is_last);
                beat.tlast = is_last;
                out_stream.write(beat);
            }
        }
    }

    if (slice_size_bytes < 2097152) {
        if (reader.has_more_bits()) {
            if (reader.read_u(1) != 1) {
                m_fault = FAULT_SLICE_LENGTH_MISMATCH;
#ifndef __SYNTHESIS__
                printf("[FAULT] Excess/Malformed: stop bit != 1\n");
#endif
                return false;
            }
            uint8_t align_rem = (uint8_t)((8U - (reader.get_bit_offset() & 7U)) & 7U);
            if (align_rem > 0) {
                if (reader.read_u(align_rem) != 0) {
                    m_fault = FAULT_SLICE_LENGTH_MISMATCH;
#ifndef __SYNTHESIS__
                    printf("[FAULT] Excess/Malformed: padding bit != 0\n");
#endif
                    return false;
                }
            }
            if (reader.has_more_bits()) {
                m_fault = FAULT_SLICE_LENGTH_MISMATCH;
#ifndef __SYNTHESIS__
                printf("[FAULT] Excess/Malformed: data remaining after trailing bits\n");
#endif
                return false;
            }
        } else {
            m_fault = FAULT_SLICE_LENGTH_MISMATCH;
#ifndef __SYNTHESIS__
            printf("[FAULT] Truncation: missing rbsp_trailing_bits\n");
#endif
            return false;
        }
    }

    return true;
}

#ifndef __SYNTHESIS__
bool CavlcIpTop::decode_slice_stream(const uint8_t *slice_data, uint32_t slice_size_bytes, uint32_t initial_bit_pos,
                                     const SliceContext &ctx, uint32_t frame_num,
                                     hls::stream<CavlcAxiStreamBeat> &out_stream,
                                     hls::stream<ap_uint<256>> &meta_stream) {
    hls::stream<uint8_t> slice_stream;
    for (uint32_t i = 0; i < slice_size_bytes; i++) {
        slice_stream.write(slice_data[i]);
    }
    return decode_slice_stream(slice_stream, slice_size_bytes, initial_bit_pos, ctx, frame_num, out_stream, meta_stream);
}

bool CavlcIpTop::decode_slice(const uint8_t *slice_data, uint32_t slice_size_bytes, uint32_t initial_bit_pos,
                              const SliceContext &ctx, uint32_t frame_num,
                              std::vector<MacroblockOutput> &mb_outputs,
                              std::vector<std::vector<DecodedBlock>> &all_blocks,
                              hls::stream<CavlcAxiStreamBeat> &out_stream,
                              hls::stream<ap_uint<256>> &meta_stream) {
    hls::stream<uint8_t> slice_stream;
    for (uint32_t i = 0; i < slice_size_bytes; i++) {
        slice_stream.write(slice_data[i]);
    }

    m_fault = FAULT_NONE;
    mb_outputs.clear();
    all_blocks.clear();

    if (ctx.first_mb_in_slice != 0) {
        m_fault = FAULT_UNSUPPORTED_MULTI_SLICE;
        return false;
    }

    if (ctx.num_ref_idx_l0_active != 1) {
        m_fault = FAULT_UNSUPPORTED_NUM_REF;
        return false;
    }

    if (ctx.slice_type > 4) {
        m_fault = FAULT_INVALID_SLICE_TYPE;
        return false;
    }
    if (ctx.slice_type != SLICE_P && ctx.slice_type != SLICE_I) {
        m_fault = FAULT_INVALID_SLICE_TYPE;
        return false;
    }

    BitstreamReader reader(slice_stream, slice_size_bytes, initial_bit_pos);
    m_decoder.reset_slice(ctx.slice_type, ctx.slice_qp);

    uint8_t mb_x = 0;
    uint8_t mb_y = 0;
    uint16_t end_mb_addr = ctx.first_mb_in_slice + ctx.num_mbs_in_slice;
    for (uint16_t mb_addr = ctx.first_mb_in_slice; mb_addr < end_mb_addr; mb_addr++) {
        MacroblockOutput mb_out;
        DecodedBlock blocks[27];
        uint8_t num_blocks = 0;

        if (!m_decoder.decode_macroblock(reader, frame_num, mb_addr, mb_x, mb_y, mb_out, blocks, num_blocks) || reader.get_fault() != FAULT_NONE) {
            CavlcFaultCode fault = reader.get_fault();
            if (fault == FAULT_SLICE_BITSTREAM_UNDERRUN) {
                m_fault = FAULT_SLICE_LENGTH_MISMATCH;
                #ifndef __SYNTHESIS__
                printf("[FAULT] Slice truncation: Stream exhausted before expected_mbs (mb_addr=%u, end_mb_addr=%u)\n", mb_addr, end_mb_addr);
                #endif
                return false;
            }
            m_fault = fault;
            return false;
        }

        mb_x++;
        if (mb_x == PIC_WIDTH_MBS) {
            mb_x = 0;
            mb_y++;
        }

        mb_outputs.push_back(mb_out);
        std::vector<DecodedBlock> mb_blocks;
        for (uint8_t b = 0; b < num_blocks; b++) {
            mb_blocks.push_back(blocks[b]);
        }
        all_blocks.push_back(mb_blocks);

        bool is_i16 = mb_out.is_i16;

        ap_uint<256> meta_beat = pack_meta_beat(mb_out);
        meta_stream.write(meta_beat);

        if (mb_out.is_skip) {
            CavlcAxiStreamBeat beat;
            for (int k = 0; k < 16; k++) beat.coeffs[k] = 0;
            beat.tuser = make_cavlc_tuser(0, mb_out.mb_x, mb_out.mb_y, false, true, mb_out.qp, false, true);
            beat.tlast = true;
            out_stream.write(beat);
        } else if (num_blocks == 0) {
            CavlcAxiStreamBeat beat;
            for (int k = 0; k < 16; k++) beat.coeffs[k] = 0;
            beat.tuser = make_cavlc_tuser(0, mb_out.mb_x, mb_out.mb_y, mb_out.is_intra, false, mb_out.qp, is_i16, true);
            beat.tlast = true;
            out_stream.write(beat);
        } else {
            for (uint8_t b = 0; b < num_blocks; b++) {
                CavlcAxiStreamBeat beat;
                for (int k = 0; k < 16; k++) beat.coeffs[k] = blocks[b].coeff_level_scan[k];
                bool is_last = (b == num_blocks - 1);
                beat.tuser = make_cavlc_tuser(blocks[b].block_id, mb_out.mb_x, mb_out.mb_y,
                                              mb_out.is_intra, false, mb_out.qp, is_i16, is_last);
                beat.tlast = is_last;
                out_stream.write(beat);
            }
        }
    }

    if (reader.has_more_bits()) {
        if (reader.read_u(1) != 1) {
            m_fault = FAULT_SLICE_LENGTH_MISMATCH;
#ifndef __SYNTHESIS__
            printf("[FAULT] Excess/Malformed: stop bit != 1\n");
#endif
            return false;
        }
        while (!reader.is_byte_aligned()) {
            if (reader.read_u(1) != 0) {
                m_fault = FAULT_SLICE_LENGTH_MISMATCH;
#ifndef __SYNTHESIS__
                printf("[FAULT] Excess/Malformed: padding bit != 0\n");
#endif
                return false;
            }
        }
        if (reader.has_more_bits()) {
            m_fault = FAULT_SLICE_LENGTH_MISMATCH;
#ifndef __SYNTHESIS__
            printf("[FAULT] Excess/Malformed: data remaining after trailing bits\n");
#endif
            return false;
        }
    } else {
        m_fault = FAULT_SLICE_LENGTH_MISMATCH;
#ifndef __SYNTHESIS__
        printf("[FAULT] Truncation: missing rbsp_trailing_bits\n");
#endif
        return false;
    }

    return true;
}
#endif
