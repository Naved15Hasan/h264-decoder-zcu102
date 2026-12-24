
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <optional>
#include <fstream>
#include <sstream>
#include <iostream>
#include <algorithm>

#include "../src/recon_adder.h"
#include "../../common/hls_compat.h"

struct MbKey {
    long decode_order_idx;
    long mb_addr;
    bool operator<(const MbKey& o) const {
        if (decode_order_idx != o.decode_order_idx) return decode_order_idx < o.decode_order_idx;
        return mb_addr < o.mb_addr;
    }
};

struct MbRecord {
    std::map<std::string, std::string> stage_lines;
};

namespace tinyjson {
std::optional<std::string> find_raw_value(const std::string& line, const std::string& key) {
    std::string needle = "\"" + key + "\":";
    size_t pos = line.find(needle);
    if (pos == std::string::npos) return std::nullopt;
    pos += needle.size();
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) pos++;
    if (pos >= line.size()) return std::nullopt;

    if (line[pos] == '[') {
        int depth = 0;
        size_t end = pos;
        for (; end < line.size(); end++) {
            if (line[end] == '[') depth++;
            else if (line[end] == ']') {
                depth--;
                if (depth == 0) { end++; break; }
            }
        }
        if (depth != 0) return std::nullopt;
        return line.substr(pos, end - pos);
    } else if (line[pos] == '"') {
        size_t end = line.find('"', pos + 1);
        if (end == std::string::npos) return std::nullopt;
        return line.substr(pos, end - pos + 1);
    } else {
        size_t end = pos;
        while (end < line.size() && line[end] != ',' && line[end] != '}') end++;
        return line.substr(pos, end - pos);
    }
}

std::optional<long> get_int(const std::string& line, const std::string& key) {
    auto raw = find_raw_value(line, key);
    if (!raw) return std::nullopt;
    try {
        return std::stol(*raw);
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<std::string> get_string(const std::string& line, const std::string& key) {
    auto raw = find_raw_value(line, key);
    if (!raw || raw->size() < 2) return std::nullopt;
    return raw->substr(1, raw->size() - 2);
}

std::optional<std::vector<long>> get_int_array(const std::string& line, const std::string& key) {
    auto raw = find_raw_value(line, key);
    if (!raw || raw->size() < 2) return std::nullopt;
    std::string inner = raw->substr(1, raw->size() - 2); 
    std::vector<long> out;
    std::stringstream ss(inner);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
        size_t a = tok.find_first_not_of(" \t");
        size_t b = tok.find_last_not_of(" \t");
        if (a == std::string::npos) continue;
        out.push_back(std::stol(tok.substr(a, b - a + 1)));
    }
    return out;
}
} // namespace tinyjson

bool extract_16x16(const std::string& line, const std::string& key, int out[16][16]) {
    auto arr = tinyjson::get_int_array(line, key);
    if (!arr || arr->size() != 256) return false;
    for (int i = 0; i < 256; i++) out[i/16][i%16] = (int)(*arr)[i];
    return true;
}

bool extract_8x8(const std::string& line, const std::string& key, int out[8][8]) {
    auto arr = tinyjson::get_int_array(line, key);
    if (!arr || arr->size() != 64) return false;
    for (int i = 0; i < 64; i++) out[i/8][i%8] = (int)(*arr)[i];
    return true;
}

bool extract_16x16_i16(const std::string& line, const std::string& key, int16_t out[16][16]) {
    auto arr = tinyjson::get_int_array(line, key);
    if (!arr || arr->size() != 256) return false;
    for (int i = 0; i < 256; i++) out[i/16][i%16] = (int16_t)(*arr)[i];
    return true;
}

bool extract_8x8_i16(const std::string& line, const std::string& key, int16_t out[8][8]) {
    auto arr = tinyjson::get_int_array(line, key);
    if (!arr || arr->size() != 64) return false;
    for (int i = 0; i < 64; i++) out[i/8][i%8] = (int16_t)(*arr)[i];
    return true;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("Usage: %s <trace_file.jsonl>\n", argv[0]);
        return 1;
    }
    std::ifstream f(argv[1]);
    if (!f.is_open()) {
        printf("Error opening %s\n", argv[1]);
        return 1;
    }

    fprintf(stderr, "Loading trace file...\n");
    std::map<MbKey, MbRecord> mbs;
    std::string line;
    long lines_read = 0;
    while (std::getline(f, line)) {
        lines_read++;
        if (line.empty() || line[0] != '{') continue;
        auto stage = tinyjson::get_string(line, "stage");
        auto fn = tinyjson::get_int(line, "frame_num");
        auto addr = tinyjson::get_int(line, "mb_addr");
        if (!stage || !fn || !addr) continue;

        auto idx_opt = tinyjson::get_int(line, "decode_order_idx");
        long idx = idx_opt ? *idx_opt : *fn;

        MbKey k{idx, *addr};
        mbs[k].stage_lines[*stage] = line;
    }
    fprintf(stderr, "Loaded %zu macroblock records from %ld lines.\n", mbs.size(), lines_read);

    long total_mb = 0, total_i4 = 0, total_i16 = 0, total_inter = 0;
    long skipped_missing = 0;
    long mismatches_y = 0, mismatches_u = 0, mismatches_v = 0;
    long mismatches_feedback = 0;
    long false_faults = 0;
    long done_token_failures = 0;
    long expected_faults_missed = 0;
    long expected_faults_caught = 0;

    for (const auto& pair : mbs) {
        const MbKey& key = pair.first;
        const MbRecord& rec = pair.second;

        auto it_cavlc = rec.stage_lines.find("post_cavlc");
        auto it_pred = rec.stage_lines.find("post_prediction");
        auto it_iqit = rec.stage_lines.find("post_iq_it");
        auto it_recon = rec.stage_lines.find("post_reconstruction");

        if (it_cavlc == rec.stage_lines.end() || it_pred == rec.stage_lines.end() || 
            it_iqit == rec.stage_lines.end() || it_recon == rec.stage_lines.end()) {
            skipped_missing++;
            continue;
        }

        auto mb_type_name = tinyjson::get_string(it_cavlc->second, "mb_type_name");
        if (!mb_type_name) continue;

        bool is_intra = (mb_type_name->find("I_") == 0);
        bool is_i16 = (mb_type_name->find("I_16x16") != std::string::npos);
        bool is_i4 = (mb_type_name->find("I_4x4") != std::string::npos);

        if (is_i4) total_i4++;
        else if (is_i16) total_i16++;
        else total_inter++;
        total_mb++;

        int16_t residual_y[16][16] = {};
        extract_16x16_i16(it_iqit->second, "residual_y", residual_y);
        int16_t residual_u[8][8] = {};
        extract_8x8_i16(it_iqit->second, "residual_u", residual_u);
        int16_t residual_v[8][8] = {};
        extract_8x8_i16(it_iqit->second, "residual_v", residual_v);

        int jm_pred_y_int[16][16] = {}; extract_16x16(it_pred->second, "pred_y", jm_pred_y_int);
        int jm_pred_u_int[8][8] = {}; extract_8x8(it_pred->second, "pred_u", jm_pred_u_int);
        int jm_pred_v_int[8][8] = {}; extract_8x8(it_pred->second, "pred_v", jm_pred_v_int);

        int jm_rec_y_int[16][16] = {}; extract_16x16(it_recon->second, "rec_y", jm_rec_y_int);
        int jm_rec_u_int[8][8] = {}; extract_8x8(it_recon->second, "rec_u", jm_rec_u_int);
        int jm_rec_v_int[8][8] = {}; extract_8x8(it_recon->second, "rec_v", jm_rec_v_int);
        
        hls::stream<ResidualLuma4x4Beat> residual_luma_in;
        hls::stream<ResidualChromaMetaBeat> residual_chroma_meta_in;
        hls::stream<MbTuser> tuser_in;
        hls::stream<PredictedMb> pred_mb_in;
        hls::stream<Pred4x4Block> pred4x4_in;
        hls::stream<ReconFeedback4x4> recon_feedback_out;
        hls::stream<ReconstructedMb> recon_out;
        hls::stream<MbFaultReport> fault_out;
        hls::stream<MbDoneToken> done_token_out;

        MbTuser tuser{};
        tuser.is_intra = is_intra;
        tuser.is_i16 = is_i16;
        tuser.mb_x = key.mb_addr % 256;
        tuser.mb_y = (key.mb_addr / 256) % 256;
        tuser_in.write(tuser);

        for (int b = 0; b < 16; b++) {
            ResidualLuma4x4Beat beat{};
            beat.block_scan_idx = b;
            int r0, c0;
            BlockScanIdxToOrigin(b, r0, c0);
            for (int r = 0; r < 4; r++) {
                for (int c = 0; c < 4; c++) {
                    beat.samples[r][c] = residual_y[r0+r][c0+c];
                }
            }
            residual_luma_in.write(beat);

            if (is_intra && !is_i16) {
                Pred4x4Block pbeat{};
                pbeat.block_scan_idx = b;
                for (int r = 0; r < 4; r++) {
                    for (int c = 0; c < 4; c++) {
                        pbeat.samples[r][c] = jm_pred_y_int[r0+r][c0+c];
                    }
                }
                pred4x4_in.write(pbeat);
            }
        }

        ResidualChromaMetaBeat cbeat{};
        cbeat.frame_num = key.decode_order_idx;
        cbeat.mb_addr = key.mb_addr;
        cbeat.fault_code = IQIT_FAULT_NONE;
        for(int r=0;r<8;r++) for(int c=0;c<8;c++) {
            cbeat.residual_u[r][c] = residual_u[r][c];
            cbeat.residual_v[r][c] = residual_v[r][c];
        }
        residual_chroma_meta_in.write(cbeat);

        PredictedMb pmb{};
        if (!(is_intra && !is_i16)) {
            for(int r=0;r<16;r++) for(int c=0;c<16;c++) pmb.pred_y[r][c] = jm_pred_y_int[r][c];
        }
        for(int r=0;r<8;r++) for(int c=0;c<8;c++) {
            pmb.pred_u[r][c] = jm_pred_u_int[r][c];
            pmb.pred_v[r][c] = jm_pred_v_int[r][c];
        }
        pred_mb_in.write(pmb);

        recon_adder_top(residual_luma_in, residual_chroma_meta_in, tuser_in,
                        pred_mb_in, pred4x4_in, recon_feedback_out,
                        recon_out, fault_out, done_token_out);

        ReconstructedMb rmb = recon_out.read();
        MbFaultReport fault = fault_out.read();
        MbDoneToken done = done_token_out.read();

        if (fault.fault_code != IQIT_FAULT_NONE) {
            false_faults++;
        }
        if (done.frame_num != key.decode_order_idx || done.mb_addr != key.mb_addr ||
            done.mb_x != tuser.mb_x || done.mb_y != tuser.mb_y || !done.valid) {
            done_token_failures++;
        }
        
        bool fail_y = false;
        int fail_r = -1, fail_c = -1;
        for (int r = 0; r < 16; r++) {
            for (int c = 0; c < 16; c++) {
                if (rmb.recon_y[r][c] != jm_rec_y_int[r][c]) {
                    fail_y = true;
                    fail_r = r; fail_c = c;
                    break;
                }
            }
            if (fail_y) break;
        }
        if (fail_y) {
            mismatches_y++;
            if (mismatches_y <= 5) {
                printf("Y Mismatch at MB %ld (type %s) at (%d, %d):\n", key.mb_addr, mb_type_name->c_str(), fail_r, fail_c);
                printf("  recon_y = %d, JM = %d, pred = %d, res = %d\n",
                       rmb.recon_y[fail_r][fail_c], jm_rec_y_int[fail_r][fail_c],
                       jm_pred_y_int[fail_r][fail_c], residual_y[fail_r][fail_c]);
            }
        }
        bool fail_u = false, fail_v = false;
        for (int r = 0; r < 8; r++) {
            for (int c = 0; c < 8; c++) {
                if (rmb.recon_u[r][c] != jm_rec_u_int[r][c]) fail_u = true;
                if (rmb.recon_v[r][c] != jm_rec_v_int[r][c]) fail_v = true;
            }
        }
        if (fail_u) mismatches_u++;
        if (fail_v) mismatches_v++;

        if (is_intra && !is_i16) {
            bool fail_fb = false;
            for (int b = 0; b < 16; b++) {
                ReconFeedback4x4 fb = recon_feedback_out.read();
                int r0, c0;
                BlockScanIdxToOrigin(b, r0, c0);
                for (int r = 0; r < 4; r++) {
                    for (int c = 0; c < 4; c++) {
                        if (fb.samples[r][c] != jm_rec_y_int[r0+r][c0+c]) {
                            fail_fb = true;
                        }
                    }
                }
            }
            if (fail_fb) mismatches_feedback++;
        }
    }
    

    // --- Fault Injection Testing ---
    for (int fault_idx = 1; fault_idx <= 3; fault_idx++) {
        hls::stream<ResidualLuma4x4Beat> residual_luma_in;
        hls::stream<ResidualChromaMetaBeat> residual_chroma_meta_in;
        hls::stream<MbTuser> tuser_in;
        hls::stream<PredictedMb> pred_mb_in;
        hls::stream<Pred4x4Block> pred4x4_in;
        hls::stream<ReconFeedback4x4> recon_feedback_out;
        hls::stream<ReconstructedMb> recon_out;
        hls::stream<MbFaultReport> fault_out;
        hls::stream<MbDoneToken> done_token_out;

        MbTuser tuser{};
        tuser.is_intra = false;
        tuser.is_i16 = false;
        tuser.mb_x = 42;
        tuser.mb_y = 43;
        tuser_in.write(tuser);

        for (int b = 0; b < 16; b++) {
            ResidualLuma4x4Beat beat{};
            residual_luma_in.write(beat);
        }

        ResidualChromaMetaBeat cbeat{};
        cbeat.frame_num = 999;
        cbeat.mb_addr = 1000 + fault_idx;
        cbeat.fault_code = (IqitFaultCode)fault_idx;
        residual_chroma_meta_in.write(cbeat);

        PredictedMb pmb{};
        pred_mb_in.write(pmb);

        recon_adder_top(residual_luma_in, residual_chroma_meta_in, tuser_in,
                        pred_mb_in, pred4x4_in, recon_feedback_out,
                        recon_out, fault_out, done_token_out);

        ReconstructedMb rmb = recon_out.read();
        MbFaultReport fault = fault_out.read();
        MbDoneToken done = done_token_out.read();

        if (fault.fault_code == fault_idx && fault.frame_num == 999 && fault.mb_addr == 1000 + fault_idx) {
            expected_faults_caught++;
        } else {
            expected_faults_missed++;
            printf("Fault Test Failed! Injected %d, Got %d\n", fault_idx, fault.fault_code);
        }

        if (done.frame_num != 999 || done.mb_addr != 1000 + fault_idx ||
            done.mb_x != 42 || done.mb_y != 43 || !done.valid) {
            done_token_failures++;
        }
    }
    printf("========================================================\n");
    printf("SUMMARY\n");
    printf("========================================================\n");
    printf("Total MBs checked          : %ld\n", total_mb);
    printf("  I_4x4 MBs                : %ld\n", total_i4);
    printf("  I_16x16 MBs              : %ld\n", total_i16);
    printf("  Inter MBs                : %ld\n", total_inter);
    printf("Skipped (missing stages)   : %ld\n", skipped_missing);
    printf("Mismatches Y               : %ld\n", mismatches_y);
    printf("Mismatches U               : %ld\n", mismatches_u);
    printf("Mismatches V               : %ld\n", mismatches_v);
    printf("Mismatches I4 Feedback     : %ld\n", mismatches_feedback);
    printf("False Faults               : %ld\n", false_faults);
    printf("Done Token Failures        : %ld\n", done_token_failures);
    printf("Expected Faults Caught     : %ld\n", expected_faults_caught);
    printf("Expected Faults Missed     : %ld\n", expected_faults_missed);
    printf("========================================================\n");
    return 0;
}
