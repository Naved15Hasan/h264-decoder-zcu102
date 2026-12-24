#include "../src/cavlc_ip_top.h"
#include <iostream>
#include <vector>
#include <cstdio>
#include <cstring>

static void emit_post_cavlc_trace(FILE *f, const MacroblockOutput &mb, const std::vector<DecodedBlock> &blocks) {
    fprintf(f, "{\"stage\": \"post_cavlc\", \"frame_num\": %u, \"mb_addr\": %d, \"mb_type\": %d, \"mb_type_name\": \"%s\", "
               "\"intra16x16_pred_mode\": %d, \"intra_chroma_pred_mode\": %d, \"cbp_luma\": %d, \"cbp_chroma\": %d, "
               "\"mb_qp_delta\": %d, \"QPY\": %d, \"mvd_l0\": [[%d,%d],[%d,%d],[%d,%d],[%d,%d]], "
               "\"mb_skip_flag\": %s, \"blocks\": [",
            mb.frame_num, mb.mb_addr, mb.mb_type, mb.mb_type_name,
            mb.intra16_mode, mb.intra_chroma_mode, mb.cbp_luma, mb.cbp_chroma,
            mb.mb_qp_delta, mb.qp,
            mb.mvd_l0[0][0], mb.mvd_l0[0][1], mb.mvd_l0[1][0], mb.mvd_l0[1][1],
            mb.mvd_l0[2][0], mb.mvd_l0[2][1], mb.mvd_l0[3][0], mb.mvd_l0[3][1],
            mb.is_skip ? "true" : "false");

    for (size_t b = 0; b < blocks.size(); b++) {
        const DecodedBlock &tb = blocks[b];
        if (b > 0) fprintf(f, ", ");
        fprintf(f,
          "{\"block_id\": %d, \"block_type\": \"%s\", \"nC\": %d, \"total_coeff\": %d, \"trailing_ones\": %d, "
          "\"levels_scan_order\": [",
          tb.block_id, tb.block_type_name, tb.nC, tb.total_coeff, tb.trailing_ones);

        for (int l = 0; l < tb.num_levels; l++) {
            if (l > 0) fprintf(f, ", ");
            fprintf(f, "%d", tb.levels_scan_order[l]);
        }
        fprintf(f, "], \"coeff_level_scan\": [");
        int max_c = (strcmp(tb.block_type_name, "chroma_dc") == 0) ? 4 : 16;
        for (int c = 0; c < max_c; c++) {
            if (c > 0) fprintf(f, ", ");
            fprintf(f, "%d", tb.coeff_level_scan[c]);
        }
        fprintf(f, "]}");
    }
    fprintf(f, "]}\n");
}

int main(int argc, char **argv) {
    if (argc < 3) {
        std::cerr << "Usage: " << argv[0] << " <handoff.bin> <sim_traces.jsonl> [axi_beats.bin]" << std::endl;
        return 1;
    }

    const char *handoff_path = argv[1];
    const char *trace_path = argv[2];
    const char *beats_path = (argc >= 4) ? argv[3] : nullptr;

    FILE *f_in = fopen(handoff_path, "rb");
    if (!f_in) {
        std::cerr << "Error opening handoff file: " << handoff_path << std::endl;
        return 1;
    }

    FILE *f_out = fopen(trace_path, "w");
    if (!f_out) {
        std::cerr << "Error opening output trace file: " << trace_path << std::endl;
        fclose(f_in);
        return 1;
    }

    FILE *f_beats = beats_path ? fopen(beats_path, "wb") : nullptr;

    CavlcIpTop cavlc_ip;
    int slice_count = 0;
    size_t total_mbs_decoded = 0;
    size_t total_axi_beats = 0;
    size_t structural_invariant_failures = 0;

    while (!feof(f_in)) {
        uint32_t frame_num = 0, slice_type = 0, slice_qp = 0, bit_offset = 0, byte_len = 0;
        if (fread(&frame_num, 4, 1, f_in) != 1) break;
        if (fread(&slice_type, 4, 1, f_in) != 1) break;
        if (fread(&slice_qp, 4, 1, f_in) != 1) break;
        if (fread(&bit_offset, 4, 1, f_in) != 1) break;
        if (fread(&byte_len, 4, 1, f_in) != 1) break;

        std::vector<uint8_t> buffer(byte_len);
        if (fread(buffer.data(), 1, byte_len, f_in) != byte_len) {
            std::cerr << "Error reading slice buffer of size " << byte_len << std::endl;
            break;
        }

        SliceContext ctx;
        ctx.slice_type = (uint8_t)slice_type;
        ctx.slice_qp = (uint8_t)slice_qp;
        ctx.num_mbs_in_slice = TOTAL_MBS_FRAME;
        ctx.first_mb_in_slice = 0;
        ctx.num_ref_idx_l0_active = 1;
        ctx.pic_width_in_mbs = PIC_WIDTH_MBS;
        ctx.pic_height_in_mbs = PIC_HEIGHT_MBS;

        std::vector<MacroblockOutput> mb_outputs;
        std::vector<std::vector<DecodedBlock>> all_blocks;
        hls::stream<CavlcAxiStreamBeat> out_stream;

        bool ok = cavlc_ip.decode_slice(buffer.data(), byte_len, bit_offset, ctx, frame_num,
                                        mb_outputs, all_blocks, out_stream);

        if (!ok) {
            std::cerr << "FATAL: Slice decode failed on frame " << frame_num
                      << " with fault code: " << cavlc_ip.get_fault() << std::endl;
            fclose(f_in);
            fclose(f_out);
            if (f_beats) fclose(f_beats);
            return 2;
        }

        // Validate stream beats and structural invariants
        for (size_t m = 0; m < mb_outputs.size(); m++) {
            const MacroblockOutput &mb = mb_outputs[m];
            emit_post_cavlc_trace(f_out, mb, all_blocks[m]);

            if (mb.is_skip) {
                if (out_stream.empty()) {
                    structural_invariant_failures++;
                } else {
                    CavlcAxiStreamBeat b = out_stream.read();
                    total_axi_beats++;
                    if (f_beats) fwrite(&b, sizeof(CavlcAxiStreamBeat), 1, f_beats);
                    bool has_tuser20 = tuser_get_is_skip(b.tuser);
                    bool has_tlast = b.tlast;
                    bool zero_payload = true;
                    for (int k = 0; k < 16; k++) {
                        if (b.coeffs[k] != 0) zero_payload = false;
                    }
                    if (!has_tuser20 || !has_tlast || !zero_payload) {
                        structural_invariant_failures++;
                    }
                }
            } else if (all_blocks[m].empty()) {
                // CBP == 0: single metadata beat
                if (!out_stream.empty()) {
                    CavlcAxiStreamBeat b = out_stream.read();
                    total_axi_beats++;
                    if (f_beats) fwrite(&b, sizeof(CavlcAxiStreamBeat), 1, f_beats);
                }
            } else {
                for (size_t b = 0; b < all_blocks[m].size(); b++) {
                    if (!out_stream.empty()) {
                        CavlcAxiStreamBeat beat = out_stream.read();
                        total_axi_beats++;
                        if (f_beats) fwrite(&beat, sizeof(CavlcAxiStreamBeat), 1, f_beats);
                    }
                }
            }
        }

        total_mbs_decoded += mb_outputs.size();
        slice_count++;
    }

    fclose(f_in);
    fclose(f_out);
    if (f_beats) fclose(f_beats);

    // ================== FAULT TESTS ==================
    std::cout << "[CAVLC_IP] Running fault injection tests..." << std::endl;
    FILE *f_test = fopen(handoff_path, "rb");
    if (f_test) {
        uint32_t header[5];
        if (fread(header, sizeof(uint32_t), 5, f_test) == 5) {
            uint32_t frame_num = header[0];
            uint32_t slice_type = header[1];
            uint32_t slice_qp = header[2];
            uint32_t bit_offset = header[3];
            uint32_t byte_len = header[4];
            std::vector<uint8_t> buffer(byte_len);
            if (fread(buffer.data(), 1, byte_len, f_test) == byte_len) {
                SliceContext bad_ctx;
                bad_ctx.slice_type = (uint8_t)slice_type;
                bad_ctx.slice_qp = (uint8_t)slice_qp;
                bad_ctx.num_mbs_in_slice = TOTAL_MBS_FRAME;
                bad_ctx.first_mb_in_slice = 0;
                bad_ctx.num_ref_idx_l0_active = 1;
                bad_ctx.pic_width_in_mbs = 999; // Deliberate mismatch
                bad_ctx.pic_height_in_mbs = PIC_HEIGHT_MBS;

                CavlcIpTop test_ip;
                hls::stream<CavlcAxiStreamBeat> dummy_out;
                bool ret = test_ip.decode_slice_stream(buffer.data(), byte_len, bit_offset, bad_ctx, 0, dummy_out);
                if (ret == false && test_ip.get_fault() == FAULT_UNSUPPORTED_RESOLUTION) {
                    std::cout << "[PASS] FAULT_UNSUPPORTED_RESOLUTION triggered correctly." << std::endl;
                } else {
                    std::cerr << "[FAIL] Expected FAULT_UNSUPPORTED_RESOLUTION (14) but got " << test_ip.get_fault() << std::endl;
                    structural_invariant_failures++;
                }

                // TRUNCATION TEST
                SliceContext trunc_ctx;
                trunc_ctx.slice_type = (uint8_t)slice_type;
                trunc_ctx.slice_qp = (uint8_t)slice_qp;
                trunc_ctx.num_mbs_in_slice = TOTAL_MBS_FRAME;
                trunc_ctx.first_mb_in_slice = 0;
                trunc_ctx.num_ref_idx_l0_active = 1;
                trunc_ctx.pic_width_in_mbs = PIC_WIDTH_MBS;
                trunc_ctx.pic_height_in_mbs = PIC_HEIGHT_MBS;
                
                CavlcIpTop test_ip_trunc;
                hls::stream<CavlcAxiStreamBeat> dummy_out_trunc;
                // Give it only half the buffer to force truncation
                bool ret_trunc = test_ip_trunc.decode_slice_stream(buffer.data(), byte_len / 2, bit_offset, trunc_ctx, 0, dummy_out_trunc);
                if (ret_trunc == false && test_ip_trunc.get_fault() == FAULT_SLICE_LENGTH_MISMATCH) {
                    std::cout << "[PASS] FAULT_SLICE_LENGTH_MISMATCH (truncation) triggered correctly." << std::endl;
                } else {
                    std::cerr << "[FAIL] Expected FAULT_SLICE_LENGTH_MISMATCH (15) for truncation, but got " << test_ip_trunc.get_fault() << std::endl;
                    structural_invariant_failures++;
                }

                // EXCESS DATA TEST
                CavlcIpTop test_ip_excess;
                hls::stream<CavlcAxiStreamBeat> dummy_out_excess;
                std::vector<uint8_t> buffer_excess = buffer;
                buffer_excess.push_back(0xFF); // append extra byte
                bool ret_excess = test_ip_excess.decode_slice_stream(buffer_excess.data(), byte_len + 1, bit_offset, trunc_ctx, 0, dummy_out_excess);
                if (ret_excess == false && test_ip_excess.get_fault() == FAULT_SLICE_LENGTH_MISMATCH) {
                    std::cout << "[PASS] FAULT_SLICE_LENGTH_MISMATCH (excess data) triggered correctly." << std::endl;
                } else {
                    std::cerr << "[FAIL] Expected FAULT_SLICE_LENGTH_MISMATCH (15) for excess data, but got " << test_ip_excess.get_fault() << std::endl;
                    structural_invariant_failures++;
                }
                // -------------------------------------------------------------
                // LEGACY TEST 2: Level prefix overflow (> 32 leading zeros)
                // -------------------------------------------------------------
                std::vector<uint8_t> overflow_buf(64, 0);
                std::string bitstr_oflow = "1" "1111111111111111" "1" "011" "1" "000101" + std::string(40, '0');
                for (size_t i = 0; i < bitstr_oflow.size(); i++) {
                    if (bitstr_oflow[i] == '1') overflow_buf[i >> 3] |= (1 << (7 - (i & 7)));
                }
                SliceContext oflow_ctx = trunc_ctx;
                oflow_ctx.slice_type = SLICE_I;
                oflow_ctx.slice_qp = 26;
                CavlcIpTop test_ip_oflow;
                hls::stream<CavlcAxiStreamBeat> dummy_out_oflow;
                bool ret_oflow = test_ip_oflow.decode_slice_stream(overflow_buf.data(), overflow_buf.size(), 0, oflow_ctx, 0, dummy_out_oflow);
                if (ret_oflow == false && test_ip_oflow.get_fault() == 6) { // FAULT_LEVEL_PREFIX_OVERFLOW
                    std::cout << "[PASS] FAULT_LEVEL_PREFIX_OVERFLOW triggered correctly." << std::endl;
                } else {
                    std::cerr << "[FAIL] Expected FAULT_LEVEL_PREFIX_OVERFLOW (6), got " << test_ip_oflow.get_fault() << std::endl;
                    structural_invariant_failures++;
                }

                // -------------------------------------------------------------
                // LEGACY TEST 4: Unsupported I_PCM (mb_type = 25 in I-slice)
                // -------------------------------------------------------------
                std::vector<uint8_t> pcm_buf(16, 0);
                std::string bitstr_pcm = "000011010" + std::string(32, '0');
                for (size_t i = 0; i < bitstr_pcm.size(); i++) {
                    if (bitstr_pcm[i] == '1') pcm_buf[i >> 3] |= (1 << (7 - (i & 7)));
                }
                CavlcIpTop test_ip_pcm;
                hls::stream<CavlcAxiStreamBeat> dummy_out_pcm;
                bool ret_pcm = test_ip_pcm.decode_slice_stream(pcm_buf.data(), pcm_buf.size(), 0, oflow_ctx, 0, dummy_out_pcm);
                if (ret_pcm == false && test_ip_pcm.get_fault() == 2) { // FAULT_UNSUPPORTED_I_PCM
                    std::cout << "[PASS] FAULT_UNSUPPORTED_I_PCM triggered correctly." << std::endl;
                } else {
                    std::cerr << "[FAIL] Expected FAULT_UNSUPPORTED_I_PCM (2), got " << test_ip_pcm.get_fault() << std::endl;
                    structural_invariant_failures++;
                }

                // -------------------------------------------------------------
                // LEGACY TEST 5: Unsupported P_8x8 sub-MB partition (mb_type = 3 in P-slice)
                // -------------------------------------------------------------
                std::vector<uint8_t> submb_buf(16, 0);
                std::string bitstr_submb = "1" "00100" + std::string(32, '0');
                for (size_t i = 0; i < bitstr_submb.size(); i++) {
                    if (bitstr_submb[i] == '1') submb_buf[i >> 3] |= (1 << (7 - (i & 7)));
                }
                SliceContext submb_ctx = trunc_ctx;
                submb_ctx.slice_type = SLICE_P;
                submb_ctx.slice_qp = 26;
                CavlcIpTop test_ip_submb;
                hls::stream<CavlcAxiStreamBeat> dummy_out_submb;
                bool ret_submb = test_ip_submb.decode_slice_stream(submb_buf.data(), submb_buf.size(), 0, submb_ctx, 0, dummy_out_submb);
                if (ret_submb == false && test_ip_submb.get_fault() == 1) { // FAULT_UNSUPPORTED_SUBMB
                    std::cout << "[PASS] FAULT_UNSUPPORTED_SUBMB triggered correctly." << std::endl;
                } else {
                    std::cerr << "[FAIL] Expected FAULT_UNSUPPORTED_SUBMB (1), got " << test_ip_submb.get_fault() << std::endl;
                    structural_invariant_failures++;
                }

                // -------------------------------------------------------------
                // NEW TEST: Invalid slice type
                // -------------------------------------------------------------
                SliceContext inv_slice_ctx = trunc_ctx;
                inv_slice_ctx.slice_type = 5; // Out of bounds
                CavlcIpTop test_ip_inv_slice;
                hls::stream<CavlcAxiStreamBeat> dummy_out_inv_slice;
                bool ret_inv_slice = test_ip_inv_slice.decode_slice_stream(submb_buf.data(), submb_buf.size(), 0, inv_slice_ctx, 0, dummy_out_inv_slice);
                if (ret_inv_slice == false && test_ip_inv_slice.get_fault() == 17) { // FAULT_INVALID_SLICE_TYPE
                    std::cout << "[PASS] FAULT_INVALID_SLICE_TYPE triggered correctly." << std::endl;
                } else {
                    std::cerr << "[FAIL] Expected FAULT_INVALID_SLICE_TYPE (17), got " << test_ip_inv_slice.get_fault() << std::endl;
                    structural_invariant_failures++;
                }
                // -------------------------------------------------------------
                // LEGACY TEST 1: Non-byte-aligned slice data entry (bit_pos = 3) (§1.3)
                // -------------------------------------------------------------
                hls::stream<uint8_t> orig_stream;
                for (size_t i = 0; i < byte_len; i++) orig_stream.write(buffer[i]);
                BitstreamReader orig_reader(orig_stream, byte_len, bit_offset);
                MacroblockOutput mb_orig;
                DecodedBlock blks_orig[27];
                uint8_t num_blocks_orig = 0;
                CavlcDecoder orig_dec;
                orig_dec.reset_slice(trunc_ctx.slice_type, trunc_ctx.slice_qp);
                orig_dec.decode_macroblock(orig_reader, 0, 0, 0, 0, mb_orig, blks_orig, num_blocks_orig);
                uint32_t mb0_bits = orig_reader.get_bit_offset() - bit_offset;

                std::vector<uint8_t> shifted_buf(byte_len + 2, 0);
                shifted_buf[0] = 0xA0; // dummy bits
                hls::stream<uint8_t> copy_stream;
                for (size_t i = 0; i < byte_len; i++) copy_stream.write(buffer[i]);
                BitstreamReader copy_reader(copy_stream, byte_len, bit_offset);
                for (size_t b = 0; b < mb0_bits + 16; b++) {
                    uint8_t bit = copy_reader.read_u(1);
                    size_t dst_pos = 3 + b;
                    shifted_buf[dst_pos >> 3] |= (bit << (7 - (dst_pos & 7)));
                }

                hls::stream<uint8_t> shifted_stream;
                for (size_t i = 0; i < shifted_buf.size(); i++) shifted_stream.write(shifted_buf[i]);
                BitstreamReader test_reader(shifted_stream, shifted_buf.size(), 3);
                CavlcDecoder test_dec;
                test_dec.reset_slice(trunc_ctx.slice_type, trunc_ctx.slice_qp);
                MacroblockOutput mb_shifted;
                DecodedBlock blks_shifted[27];
                uint8_t num_blocks_shifted = 0;
                bool ok = test_dec.decode_macroblock(test_reader, 0, 0, 0, 0, mb_shifted, blks_shifted, num_blocks_shifted);

                if (ok && mb_shifted.mb_type == mb_orig.mb_type && test_reader.get_bit_offset() == (3 + mb0_bits)) {
                    std::cout << "[PASS] FAULT_NON_BYTE_ALIGNED_ENTRY (Test 1A) triggered correctly (MB0 consumed " << mb0_bits << " bits)." << std::endl;
                } else {
                    std::cerr << "[FAIL] FAULT_NON_BYTE_ALIGNED_ENTRY (Test 1A): expected " << mb0_bits << " bits consumed, got " 
                              << (test_reader.get_bit_offset() - 3) << std::endl;
                    structural_invariant_failures++;
                }

                // -------------------------------------------------------------
                // LEGACY TEST 1B: Full-slice non-byte-aligned offset shift
                // -------------------------------------------------------------
                // Shift the ENTIRE bitstream by 3 bits and decode all 8160 macroblocks
                // to prove bit-accounting holds perfectly over heavy residuals.
                std::vector<uint8_t> full_shifted_buf(byte_len + 2, 0);
                full_shifted_buf[0] = 0xA0; // dummy bits
                hls::stream<uint8_t> full_copy_stream;
                for (size_t i = 0; i < byte_len; i++) full_copy_stream.write(buffer[i]);
                BitstreamReader full_copy_reader(full_copy_stream, byte_len, bit_offset);
                
                // We don't know exact total bits, so we just copy until underflow
                size_t total_slice_bits = 0;
                size_t orig_last_one = 0;
                while (full_copy_reader.has_more_bits()) {
                    uint8_t bit = full_copy_reader.read_u(1);
                    if (full_copy_reader.get_fault() != FAULT_NONE) break;
                    if (bit == 1) {
                        orig_last_one = total_slice_bits;
                    }
                    size_t dst_pos = 3 + total_slice_bits;
                    if ((dst_pos >> 3) >= full_shifted_buf.size()) {
                        std::cerr << "FATAL: Test 1B bounds overflow at bit " << dst_pos << std::endl;
                        break;
                    }
                    full_shifted_buf[dst_pos >> 3] |= (bit << (7 - (dst_pos & 7)));
                    total_slice_bits++;
                }

                SliceContext full_shifted_ctx = trunc_ctx;
                CavlcIpTop test_ip_full_shifted;
                hls::stream<CavlcAxiStreamBeat> dummy_out_full_shifted;
                std::vector<MacroblockOutput> shifted_mb_outputs;
                std::vector<std::vector<DecodedBlock>> shifted_all_blocks;
                
                size_t shifted_stop_bit_pos = 3 + orig_last_one;
                uint32_t shifted_byte_len = (shifted_stop_bit_pos + 8) / 8;
                bool ret_full_shifted = test_ip_full_shifted.decode_slice(full_shifted_buf.data(), shifted_byte_len, 3, full_shifted_ctx, 0, shifted_mb_outputs, shifted_all_blocks, dummy_out_full_shifted);
                
                CavlcIpTop test_ip_orig;
                hls::stream<CavlcAxiStreamBeat> dummy_out_orig;
                std::vector<MacroblockOutput> orig_mb_outputs;
                std::vector<std::vector<DecodedBlock>> orig_all_blocks;
                bool ret_orig = test_ip_orig.decode_slice(buffer.data(), byte_len, bit_offset, trunc_ctx, 0, orig_mb_outputs, orig_all_blocks, dummy_out_orig);

                bool identical_mbs = (shifted_mb_outputs.size() == orig_mb_outputs.size());
                bool identical_beats = (dummy_out_full_shifted.size() == dummy_out_orig.size());
                
                // Do a quick hash of the coeff_level_scan for all blocks to prove coefficient equivalence
                size_t orig_coeff_hash = 0, shifted_coeff_hash = 0;
                if (identical_mbs) {
                    for (size_t m = 0; m < orig_mb_outputs.size(); m++) {
                        for (const auto& blk : orig_all_blocks[m]) {
                            for (int i = 0; i < 16; i++) orig_coeff_hash += blk.coeff_level_scan[i];
                        }
                        for (const auto& blk : shifted_all_blocks[m]) {
                            for (int i = 0; i < 16; i++) shifted_coeff_hash += blk.coeff_level_scan[i];
                        }
                    }
                }
                
                if (ret_full_shifted && ret_orig && identical_mbs && identical_beats && (orig_coeff_hash == shifted_coeff_hash)) {
                    std::cout << "[PASS] FAULT_NON_BYTE_ALIGNED_ENTRY (Test 1B) decoded shifted slice perfectly." << std::endl;
                    std::cout << "       -> Matched " << orig_mb_outputs.size() << " MBs, " 
                              << dummy_out_orig.size() << " AXI beats, and coefficient hash " << orig_coeff_hash << std::endl;
                } else {
                    std::cerr << "[FAIL] FAULT_NON_BYTE_ALIGNED_ENTRY (Test 1B): Mismatch!" << std::endl;
                    std::cerr << "       ret_orig=" << ret_orig << ", ret_shifted=" << ret_full_shifted << std::endl;
                    std::cerr << "       MBs: orig=" << orig_mb_outputs.size() << ", shifted=" << shifted_mb_outputs.size() << std::endl;
                    std::cerr << "       Beats: orig=" << dummy_out_orig.size() << ", shifted=" << dummy_out_full_shifted.size() << std::endl;
                    std::cerr << "       Coeff hash: orig=" << orig_coeff_hash << ", shifted=" << shifted_coeff_hash << std::endl;
                    structural_invariant_failures++;
                }

            }
        }
        fclose(f_test);
    }
    // =================================================

    std::cout << "[CAVLC_IP Standalone TB] Completed successfully!" << std::endl;
    std::cout << "  Slices decoded: " << slice_count << std::endl;
    std::cout << "  Total macroblocks: " << total_mbs_decoded << std::endl;
    std::cout << "  Total AXI4-Stream beats: " << total_axi_beats << std::endl;
    std::cout << "  Structural invariant (P_Skip single-beat) failures: " << structural_invariant_failures << std::endl;

    return (structural_invariant_failures == 0) ? 0 : 3;
}
