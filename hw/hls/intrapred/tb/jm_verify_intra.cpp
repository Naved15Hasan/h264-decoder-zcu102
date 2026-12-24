// jm_verify_intra.cpp -- JM 19.1 golden-vector comparison harness for
// Module 08 (Intra Prediction).
//
// Reads golden_traces.jsonl (produced by the patched JM decoder --
// trace_emitter.c's Stages 1/2/4/5/7/8), reconstructs the inputs
// intra_pred_mb_top() needs for each intra macroblock, calls it, and
// diffs the result against JM's own pred_y/pred_u/pred_v (post_prediction)
// and rec_y (post_reconstruction, I_4x4 MBs only).
//
// BUILD (host g++, NOT Vitis HLS -- __VITIS_HLS__ stays undefined so
// hls_compat.h's std::queue-backed stream stand-in is used, matching how
// intra_pred_tb.cpp has always been compiled):
//
//   g++ -std=c++17 -O2 -Wall jm_verify_intra.cpp intra_pred.cpp -o jm_verify_intra
//
// RUN:
//   ./jm_verify_intra /path/to/golden_traces_stream1.jsonl
//
// ---------------------------------------------------------------------
// STATUS (updated after real runs against golden_traces_stream1.jsonl):
//
//   - MB classification (classify_mb_type): CONFIRMED. Real strings are
//     "I_4x4" (exact) and "I_16x16_<mode>_<cbp_c>_<cbp_l>" (prefix).
//   - IntraModeInfo::chroma_mode / ::i16_luma_mode: CONFIRMED. post_cavlc
//     (trace_emitter.c line 197-198) carries "intra_chroma_pred_mode"
//     and "intra16x16_pred_mode" directly -- the originally guessed
//     names, verified correct.
//   - Chroma NEIGHBOR CONTEXT (not mode -- the actual pixel context for
//     PredictChroma8x8) comes from the
//     post_intra_neighbors_chroma trace records. When a trace has no
//     such records this harness feeds an
//     all-unavailable NeighborChroma8Ctx (see
//     build_chroma_ctx_unavailable), so chroma prediction is then NOT
//     meaningfully checked against JM, even though chroma_mode itself is
//     correctly sourced.
//   - FIXED GAP found by running this harness on Stream 1: 2/1951
//     I_4x4 MBs mismatched, both at the block-5 (top-right corner of the
//     MB) position. Root cause: Neighbor16Ctx had no field for the
//     top-right-DIAGONAL macroblock's samples, so intra_recon_i4x4_mb's
//     by==0 fallback (mb_ctx_16.top[15] replication) was used even when
//     that diagonal MB was genuinely available and JM used its real
//     pixels. This was a distinct gap from the already-fixed interior
//     top_right_avail bug. Fixed by Neighbor16Ctx::top_right_mb; the
//     later results are in the verification notes at the end of
//     intra_pred.h.
// ---------------------------------------------------------------------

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

#include "../src/intra_pred.h"

// =======================================================================
// Minimal hand-rolled JSON line parser.
//
// This is deliberately NOT a general JSON parser -- it only handles the
// fixed, flat, single-line-per-record schema trace_emitter.c actually
// emits (top-level scalar ints/bools, a "name": "string" field, and
// top-level arrays of ints). Nested objects, escaped strings, floats,
// and multi-line records are NOT supported and are not needed here,
// since we control the emitter format on the JM side. If trace_emitter.c
// changes shape, this parser is the first thing to revisit.
// =======================================================================
namespace tinyjson {

// Finds "key": <value> and returns the raw value substring (unparsed),
// stopping at the next top-level comma or closing brace/bracket. Returns
// std::nullopt if key not found. Does NOT handle keys that are prefixes
// of other keys inconsistently -- relies on trace_emitter.c's key names
// being distinct and quoted.
std::optional<std::string> find_raw_value(const std::string& line, const std::string& key) {
    std::string needle = "\"" + key + "\":";
    size_t pos = line.find(needle);
    if (pos == std::string::npos) return std::nullopt;
    pos += needle.size();
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) pos++;

    if (pos >= line.size()) return std::nullopt;

    if (line[pos] == '[') {
        // Array: depth-counting bracket match, handles nested arrays
        // (needed for post_mv's mv_final, which nests 3 levels deep:
        // quadrant -> ref-list -> [mvx,mvy]). Backward compatible with
        // every flat single-level array already used elsewhere.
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
        // String: find closing quote (no escaped quotes in this schema's
        // string fields -- mb_type_name etc. are plain identifiers).
        size_t end = line.find('"', pos + 1);
        if (end == std::string::npos) return std::nullopt;
        return line.substr(pos, end - pos + 1);
    } else {
        // Scalar number/bool: read until comma or closing brace.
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
    // Strip surrounding quotes.
    return raw->substr(1, raw->size() - 2);
}

std::optional<std::vector<long>> get_int_array(const std::string& line, const std::string& key) {
    auto raw = find_raw_value(line, key);
    if (!raw || raw->size() < 2) return std::nullopt;
    std::string inner = raw->substr(1, raw->size() - 2); // strip [ ]
    std::vector<long> out;
    std::stringstream ss(inner);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
        // Trim whitespace.
        size_t a = tok.find_first_not_of(" \t");
        size_t b = tok.find_last_not_of(" \t");
        if (a == std::string::npos) continue;
        out.push_back(std::stol(tok.substr(a, b - a + 1)));
    }
    return out;
}

// Flattens an arbitrarily-nested numeric array (post_mv's mv_final,
// ref_idx_final) into a single flat vector, dropping all bracket
// structure. Caller must know the fixed nesting shape to index back in
// correctly -- e.g. mv_final is [quadrant][list][component], 4x2x2=16
// flat entries, so list0's (mvx,mvy) for quadrant q is at
// flat[q*4], flat[q*4+1] (list1 would be flat[q*4+2], flat[q*4+3]).
// ref_idx_final is [quadrant][list], 4x2=8 flat entries, list0 at
// flat[q*2].
std::optional<std::vector<long>> get_flat_nested_int_array(const std::string& line, const std::string& key) {
    auto raw = find_raw_value(line, key);
    if (!raw || raw->size() < 2) return std::nullopt;
    std::string inner = raw->substr(1, raw->size() - 2); // strip outer [ ]
    std::string flat;
    flat.reserve(inner.size());
    for (char c : inner) {
        if (c == '[' || c == ']') continue;
        flat.push_back(c);
    }
    std::vector<long> out;
    std::stringstream ss(flat);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
        size_t a = tok.find_first_not_of(" \t");
        size_t b = tok.find_last_not_of(" \t");
        if (a == std::string::npos) continue;
        out.push_back(std::stol(tok.substr(a, b - a + 1)));
    }
    return out;
}

std::optional<std::string> get_stage(const std::string& line) {
    return get_string(line, "stage");
}

} // namespace tinyjson

// =======================================================================
// Per-MB record: raw trace lines for each stage, keyed by stage name.
// =======================================================================
struct MbKey {
    long decode_order_idx;
    long mb_addr;
    bool operator<(const MbKey& o) const {
        if (decode_order_idx != o.decode_order_idx) return decode_order_idx < o.decode_order_idx;
        return mb_addr < o.mb_addr;
    }
};

struct MbRecord {
    std::map<std::string, std::string> stage_lines; // stage name -> raw JSON line
};

// =======================================================================
// Classification -- TODO: CONFIRM mb_type_name strings (see file header).
// =======================================================================
enum class MbClass { UNKNOWN, I4, I16, NON_INTRA };

MbClass classify_mb_type(const std::string& mb_type_name) {
    // CONFIRMED against real data (golden_traces_stream1.jsonl):
    //   "I_4x4"                           -- exact match, no suffix
    //   "I_16x16_<mode>_<cbp_c>_<cbp_l>"  -- e.g. "I_16x16_2_1_0"
    // The guessed "I4MB"/"I16MB" strings (JM's internal enum symbol
    // names, not its printed debug labels) never actually occur.
    if (mb_type_name == "I_4x4") {
        return MbClass::I4;
    }
    if (mb_type_name.rfind("I_16x16_", 0) == 0) {
        return MbClass::I16;
    }
    return MbClass::NON_INTRA;
}

// Parses Intra16x16PredMode directly out of mb_type_name, e.g.
// "I_16x16_2_1_0" -> 2. CONFIRMED: the number immediately after
// "I_16x16_" only ever takes values 0-3 across every distinct string
// observed in real trace data, matching JM's own debug-label convention
// (mode, then CBP-chroma, then CBP-luma-nonzero). This resolves the
// i16_luma_mode field without needing a separate, still-unconfirmed
// post_cavlc field name.
std::optional<uint8_t> parse_i16_mode_from_type_name(const std::string& mb_type_name) {
    const std::string prefix = "I_16x16_";
    if (mb_type_name.rfind(prefix, 0) != 0) return std::nullopt;
    size_t start = prefix.size();
    size_t end = mb_type_name.find('_', start);
    if (end == std::string::npos) return std::nullopt;
    try {
        int v = std::stoi(mb_type_name.substr(start, end - start));
        if (v < 0 || v > 3) return std::nullopt;
        return (uint8_t)v;
    } catch (...) {
        return std::nullopt;
    }
}

// =======================================================================
// Builders: JM trace fields -> this module's own structs.
// =======================================================================

// Builds Neighbor16Ctx from Stage 8's post_intra_neighbors record.
// Confirmed field names/semantics (verified against real, textured MB
// data earlier in this session -- exact match on genuinely varied
// samples, not just flat-region coincidence).
Neighbor16Ctx build_neighbor16_ctx(const std::string& neigh_line) {
    Neighbor16Ctx ctx{};

    auto left_avail = tinyjson::get_int(neigh_line, "left_avail");
    auto top_avail  = tinyjson::get_int(neigh_line, "top_avail");
    auto tl_avail   = tinyjson::get_int(neigh_line, "topleft_avail");
    auto left_y     = tinyjson::get_int_array(neigh_line, "left_y");
    auto top_y      = tinyjson::get_int_array(neigh_line, "top_y");
    auto tl_y        = tinyjson::get_int(neigh_line, "topleft_y");
    auto tr_mb_avail = tinyjson::get_int(neigh_line, "topright_mb_avail");
    auto tr_mb_y     = tinyjson::get_int_array(neigh_line, "topright_mb_y");

    if (!left_avail || !top_avail || !tl_avail || !left_y || !top_y || !tl_y) {
        std::cerr << "WARNING: post_intra_neighbors record missing expected fields:\n"
                  << neigh_line << "\n";
        return ctx;
    }

    ctx.left_avail     = (*left_avail != 0);
    ctx.top_avail      = (*top_avail != 0);
    ctx.top_left_avail = (*tl_avail != 0);

    for (int i = 0; i < 16 && i < (int)left_y->size(); i++)
        ctx.left[i] = (uint8_t)std::max(0L, (*left_y)[i]);
    for (int i = 0; i < 16 && i < (int)top_y->size(); i++)
        ctx.top[i] = (uint8_t)std::max(0L, (*top_y)[i]);
    ctx.top_left = (uint8_t)std::max(0L, *tl_y);

    if (tr_mb_avail && tr_mb_y && tr_mb_y->size() == 4) {
        ctx.top_right_mb_avail = (*tr_mb_avail != 0);
        for (int i = 0; i < 4; i++)
            ctx.top_right_mb[i] = (uint8_t)std::max(0L, (*tr_mb_y)[i]);
    } else {
        // trace_emitter.c not yet patched with the topright_mb fields --
        // fall back to unavailable so this path degrades to the OLD
        // (known-buggy) fallback behavior rather than reading garbage.
        ctx.top_right_mb_avail = false;
    }

    return ctx;
}

// Chroma neighbor context: NOT YET DUMPED by trace_emitter.c. Stage 8
// only emits luma left/top/top-left. If you need to verify
// PredictChroma8x8 / the chroma half of intra_pred_mb_top against real
// JM data, trace_emitter.c needs a chroma equivalent of Stage 8 added
// first (same pattern: dec_picture->imgUV[c][pos_y][pos_x], same
// getNonAffNeighbour calls but with p_Vid->mb_size[IS_CHROMA] and the
// chroma MB size instead of luma). Until then, this harness cannot
// meaningfully test chroma prediction against JM -- it passes a
// zeroed/unavailable context, which will make chroma_mode == IC_DC
// produce 128 flat output every time (not a meaningful test).
NeighborChroma8Ctx build_chroma_ctx_unavailable() {
    NeighborChroma8Ctx c{};
    c.top_avail = false;
    c.left_avail = false;
    c.top_left_avail = false;
    return c;
}

// Chroma neighbor context from post_intra_neighbors_chroma. plane is "u" or "v".
// Shares left_avail/top_avail/topleft_avail across both planes (confirmed:
// trace only emits one set of availability flags, not per-plane).
NeighborChroma8Ctx build_neighbor_chroma8_ctx(const std::string& neigh_line,
                                               const std::string& plane) {
    NeighborChroma8Ctx ctx{};

    auto left_avail = tinyjson::get_int(neigh_line, "left_avail");
    auto top_avail  = tinyjson::get_int(neigh_line, "top_avail");
    auto tl_avail   = tinyjson::get_int(neigh_line, "topleft_avail");
    auto left_p     = tinyjson::get_int_array(neigh_line, "left_" + plane);
    auto top_p      = tinyjson::get_int_array(neigh_line, "top_" + plane);
    auto tl_p       = tinyjson::get_int(neigh_line, "topleft_" + plane);

    if (!left_avail || !top_avail || !tl_avail || !left_p || !top_p || !tl_p) {
        std::cerr << "WARNING: post_intra_neighbors_chroma record missing expected "
                  << "fields (plane=" << plane << "):\n" << neigh_line << "\n";
        return ctx;
    }

    ctx.left_avail     = (*left_avail != 0);
    ctx.top_avail      = (*top_avail != 0);
    ctx.top_left_avail = (*tl_avail != 0);

    for (int i = 0; i < 8 && i < (int)left_p->size(); i++)
        ctx.left[i] = (uint8_t)std::max(0L, (*left_p)[i]);
    for (int i = 0; i < 8 && i < (int)top_p->size(); i++)
        ctx.top[i] = (uint8_t)std::max(0L, (*top_p)[i]);
    ctx.top_left = (uint8_t)std::max(0L, *tl_p);

    return ctx;
}

// Builds IntraModeInfo from Stage 7 (i4 modes, raster order -> remapped
// to Z-scan) and Stage 2 / post_cavlc (chroma_mode, i16_luma_mode).
//
// CONFIRMED (trace_emitter.c line 197-198): post_cavlc carries both
// "intra_chroma_pred_mode" and "intra16x16_pred_mode" directly -- exactly
// the field names originally guessed, no remapping needed. The
// mb_type_name-parsing fallback (parse_i16_mode_from_type_name, above)
// is no longer the primary path but is kept available for a cross-check
// if the two ever disagree, which would itself be worth investigating.
IntraModeInfo build_mode_info(const std::string& modes_line,
                               const std::string& cavlc_line,
                               const std::string& mb_type_name,
                               bool is_i16) {
    IntraModeInfo mi{};
    mi.is_i16 = is_i16;

    auto chroma_mode = tinyjson::get_int(cavlc_line, "intra_chroma_pred_mode");
    if (chroma_mode) {
        mi.chroma_mode = (uint8_t)*chroma_mode;
    } else {
        std::cerr << "WARNING: intra_chroma_pred_mode missing from a post_cavlc line "
                     "that should have it -- defaulting to IC_DC for this MB.\n";
        mi.chroma_mode = IC_DC;
    }

    if (is_i16) {
        auto i16_mode = tinyjson::get_int(cavlc_line, "intra16x16_pred_mode");
        if (i16_mode) {
            mi.i16_luma_mode = (uint8_t)*i16_mode;
            // Cross-check against the mb_type_name-derived value; a
            // disagreement here would mean either JM's naming convention
            // isn't what we inferred, or something is misparsed -- worth
            // surfacing loudly rather than silently trusting one source.
            auto i16_from_name = parse_i16_mode_from_type_name(mb_type_name);
            if (i16_from_name && *i16_from_name != mi.i16_luma_mode) {
                std::cerr << "WARNING: intra16x16_pred_mode field (" << (int)mi.i16_luma_mode
                          << ") disagrees with mb_type_name-derived mode (" << (int)*i16_from_name
                          << ") for mb_type_name='" << mb_type_name << "'\n";
            }
        } else {
            std::cerr << "WARNING: intra16x16_pred_mode missing from a post_cavlc line "
                         "that should have it -- defaulting to I16_DC for this MB.\n";
            mi.i16_luma_mode = I16_DC;
        }
    } else {
        // Stage 7 (post_intra4x4_modes) IS confirmed: "modes", 16 ints,
        // RASTER order (jj*4+ii per trace_emitter.c). Must remap to
        // Z-scan using the SAME table intra_pred.cpp uses internally --
        // H264_I4X4_BLOCK_SCAN, shared via intra_pred.h specifically so
        // this remap can't silently drift out of sync with the module.
        auto modes = tinyjson::get_int_array(modes_line, "modes");
        if (!modes || modes->size() != 16) {
            std::cerr << "WARNING: post_intra4x4_modes 'modes' array missing or "
                         "wrong size in line:\n" << modes_line << "\n";
        } else {
            for (int row = 0; row < 4; row++) {
                for (int col = 0; col < 4; col++) {
                    int raster_idx = row * 4 + col;
                    int scan_idx = H264_I4X4_BLOCK_SCAN[row][col];
                    mi.i4_luma_mode[scan_idx] = (uint8_t)(*modes)[raster_idx];
                }
            }
        }
    }

    return mi;
}

// Extracts a 16x16 flat array (row-major, y*16+x -- confirmed convention,
// matches post_reconstruction's rec_y which was verified earlier this
// session against real neighbor data) from a given JSON field.
bool extract_16x16(const std::string& line, const std::string& key, int out[16][16]) {
    auto arr = tinyjson::get_int_array(line, key);
    if (!arr || arr->size() != 256) return false;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
            out[y][x] = (int)(*arr)[y * 16 + x];
    return true;
}

bool extract_8x8(const std::string& line, const std::string& key, int out[8][8]) {
    auto arr = tinyjson::get_int_array(line, key);
    if (!arr || arr->size() != 64) return false;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            out[y][x] = (int)(*arr)[y * 8 + x];
    return true;
}

bool extract_16x16_i16(const std::string& line, const std::string& key, int16_t out[16][16]) {
    auto arr = tinyjson::get_int_array(line, key);
    if (!arr || arr->size() != 256) return false;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
            out[y][x] = (int16_t)(*arr)[y * 16 + x];
    return true;
}

// =======================================================================
// Diff helpers
// =======================================================================
struct DiffResult {
    int mismatches = 0;
    int max_abs_diff = 0;
    int first_mismatch_y = -1, first_mismatch_x = -1;
    int first_mismatch_got = -1, first_mismatch_want = -1;
};

DiffResult diff_16x16(const uint8_t got[16][16], const int want[16][16]) {
    DiffResult r;
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            int g = got[y][x], w = want[y][x];
            if (g != w) {
                if (r.mismatches == 0) {
                    r.first_mismatch_y = y; r.first_mismatch_x = x;
                    r.first_mismatch_got = g; r.first_mismatch_want = w;
                }
                r.mismatches++;
                r.max_abs_diff = std::max(r.max_abs_diff, std::abs(g - w));
            }
        }
    }
    return r;
}

DiffResult diff_8x8(const uint8_t got[8][8], const int want[8][8]) {
    DiffResult r;
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int g = got[y][x], w = want[y][x];
            if (g != w) {
                if (r.mismatches == 0) {
                    r.first_mismatch_y = y; r.first_mismatch_x = x;
                    r.first_mismatch_got = g; r.first_mismatch_want = w;
                }
                r.mismatches++;
                r.max_abs_diff = std::max(r.max_abs_diff, std::abs(g - w));
            }
        }
    }
    return r;
}

// =======================================================================
// Main verification loop
// =======================================================================
int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: " << argv[0] << " golden_traces.jsonl\n";
        return 1;
    }

    std::ifstream in(argv[1]);
    if (!in) {
        std::cerr << "ERROR: could not open " << argv[1] << "\n";
        return 1;
    }

    std::cerr << "Loading trace file (this may take a moment for large streams)...\n";
    std::map<MbKey, MbRecord> records;
    std::string line;
    size_t line_no = 0;
    long prev_cavlc_mb_addr = -1;
    long decode_order_idx = -1;
    while (std::getline(in, line)) {
        line_no++;
        if (line.empty()) continue;
        auto stage = tinyjson::get_stage(line);
        auto frame_num = tinyjson::get_int(line, "frame_num");
        auto mb_addr = tinyjson::get_int(line, "mb_addr");
        if (!stage || !frame_num || !mb_addr) continue;

        // decode_order_idx tracks picture boundaries by watching mb_addr
        // resets on post_cavlc lines only (post_cavlc is emitted once per
        // MB in raster/decode order, so a drop in mb_addr means a new
        // picture started). frame_num alone is not a safe key: it wraps
        // mod 2^(log2_max_frame_num_minus4+4) and collides across
        // pictures on streams longer than that period (see stream2.264,
        // 30 frames, wraps mod 16).
        if (*stage == "post_cavlc") {
            if (prev_cavlc_mb_addr == -1 || *mb_addr < prev_cavlc_mb_addr) {
                decode_order_idx++;
            }
            prev_cavlc_mb_addr = *mb_addr;
        }

        MbKey key{decode_order_idx, *mb_addr};
        records[key].stage_lines[*stage] = line;
    }
    std::cerr << "Loaded " << records.size() << " macroblock records from "
              << line_no << " lines.\n\n";


    long total_intra = 0, total_i4 = 0, total_i16 = 0;
    long i4_pred_mb_mismatch = 0, i4_recon_mb_mismatch = 0;
    long i16_pred_mb_mismatch = 0;
    long chroma_u_mismatch = 0, chroma_v_mismatch = 0;
    long total_chroma_u_checked = 0, total_chroma_v_checked = 0;
    long skipped_missing_stage = 0;
    int printed_examples = 0;
    const int MAX_PRINTED_EXAMPLES = 10;

    for (auto& [key, rec] : records) {
        auto it_cavlc = rec.stage_lines.find("post_cavlc");
        if (it_cavlc == rec.stage_lines.end()) continue;

        auto mb_type_name = tinyjson::get_string(it_cavlc->second, "mb_type_name");
        if (!mb_type_name) continue;

        MbClass cls = classify_mb_type(*mb_type_name);
        if (cls == MbClass::NON_INTRA || cls == MbClass::UNKNOWN) continue;

        total_intra++;

        auto it_neigh = rec.stage_lines.find("post_intra_neighbors");
        auto it_modes = rec.stage_lines.find("post_intra4x4_modes");
        auto it_iqit  = rec.stage_lines.find("post_iq_it");
        auto it_pred  = rec.stage_lines.find("post_prediction");
        auto it_recon = rec.stage_lines.find("post_reconstruction");

        if (it_neigh == rec.stage_lines.end() || it_pred == rec.stage_lines.end()) {
            skipped_missing_stage++;
            continue;
        }

        Neighbor16Ctx ctx16 = build_neighbor16_ctx(it_neigh->second);
        auto it_neigh_chroma = rec.stage_lines.find("post_intra_neighbors_chroma");
        NeighborChroma8Ctx cu = (it_neigh_chroma != rec.stage_lines.end())
                                 ? build_neighbor_chroma8_ctx(it_neigh_chroma->second, "u")
                                 : build_chroma_ctx_unavailable();
        NeighborChroma8Ctx cv = (it_neigh_chroma != rec.stage_lines.end())
                                 ? build_neighbor_chroma8_ctx(it_neigh_chroma->second, "v")
                                 : build_chroma_ctx_unavailable();

        bool is_i16 = (cls == MbClass::I16);
        IntraModeInfo mi = build_mode_info(
            it_modes != rec.stage_lines.end() ? it_modes->second : "",
            it_cavlc->second,
            *mb_type_name,
            is_i16
        );

        int16_t residual_y[16][16] = {};
        if (!is_i16 && it_iqit != rec.stage_lines.end()) {
            extract_16x16_i16(it_iqit->second, "residual_y", residual_y);
        } else if (!is_i16) {
            skipped_missing_stage++;
            continue;
        }

        MbId mb_id{};
        mb_id.frame_num = (uint32_t)key.decode_order_idx;
        mb_id.mb_addr = (uint16_t)key.mb_addr;

        MbPrediction pred_out{};
        uint8_t recon_y_out[16][16] = {};

        intra_pred_mb_top(mb_id, mi, ctx16, cu, cv, residual_y, IQIT_FAULT_NONE,
                           pred_out, recon_y_out);

        int jm_pred_y[16][16];
        if (!extract_16x16(it_pred->second, "pred_y", jm_pred_y)) {
            skipped_missing_stage++;
            continue;
        }

        DiffResult pred_diff = diff_16x16(pred_out.pred_y, jm_pred_y);

        int jm_pred_u[8][8], jm_pred_v[8][8];
        if (extract_8x8(it_pred->second, "pred_u", jm_pred_u)) {
            total_chroma_u_checked++;
            DiffResult u_diff = diff_8x8(pred_out.pred_u, jm_pred_u);
            if (u_diff.mismatches > 0) {
                chroma_u_mismatch++;
                if (printed_examples < MAX_PRINTED_EXAMPLES) {
                    printf("[CHROMA U MISMATCH] frame=%ld mb=%ld mismatches=%d maxdiff=%d "
                           "first@(%d,%d) got=%d want=%d\n",
                           key.decode_order_idx, key.mb_addr, u_diff.mismatches,
                           u_diff.max_abs_diff, u_diff.first_mismatch_y,
                           u_diff.first_mismatch_x, u_diff.first_mismatch_got,
                           u_diff.first_mismatch_want);
                    printed_examples++;
                }
            }
        }
        if (extract_8x8(it_pred->second, "pred_v", jm_pred_v)) {
            total_chroma_v_checked++;
            DiffResult v_diff = diff_8x8(pred_out.pred_v, jm_pred_v);
            if (v_diff.mismatches > 0) {
                chroma_v_mismatch++;
                if (printed_examples < MAX_PRINTED_EXAMPLES) {
                    printf("[CHROMA V MISMATCH] frame=%ld mb=%ld mismatches=%d maxdiff=%d "
                           "first@(%d,%d) got=%d want=%d\n",
                           key.decode_order_idx, key.mb_addr, v_diff.mismatches,
                           v_diff.max_abs_diff, v_diff.first_mismatch_y,
                           v_diff.first_mismatch_x, v_diff.first_mismatch_got,
                           v_diff.first_mismatch_want);
                    printed_examples++;
                }
            }
        }

        if (is_i16) {
            total_i16++;
            if (pred_diff.mismatches > 0) {
                i16_pred_mb_mismatch++;
                if (printed_examples < MAX_PRINTED_EXAMPLES) {
                    printf("[I16 PRED MISMATCH] frame=%ld mb=%ld mismatches=%d maxdiff=%d "
                           "first@(%d,%d) got=%d want=%d\n",
                           key.decode_order_idx, key.mb_addr, pred_diff.mismatches,
                           pred_diff.max_abs_diff, pred_diff.first_mismatch_y,
                           pred_diff.first_mismatch_x, pred_diff.first_mismatch_got,
                           pred_diff.first_mismatch_want);
                    printed_examples++;
                }
            }
        } else {
            total_i4++;
            if (pred_diff.mismatches > 0) {
                i4_pred_mb_mismatch++;
                if (printed_examples < MAX_PRINTED_EXAMPLES) {
                    printf("[I4 PRED MISMATCH] frame=%ld mb=%ld mismatches=%d maxdiff=%d "
                           "first@(%d,%d) got=%d want=%d\n",
                           key.decode_order_idx, key.mb_addr, pred_diff.mismatches,
                           pred_diff.max_abs_diff, pred_diff.first_mismatch_y,
                           pred_diff.first_mismatch_x, pred_diff.first_mismatch_got,
                           pred_diff.first_mismatch_want);
                    printed_examples++;
                }
            }

            if (it_recon != rec.stage_lines.end()) {
                int jm_rec_y[16][16];
                if (extract_16x16(it_recon->second, "rec_y", jm_rec_y)) {
                    DiffResult recon_diff = diff_16x16(recon_y_out, jm_rec_y);
                    if (recon_diff.mismatches > 0) {
                        i4_recon_mb_mismatch++;
                        if (printed_examples < MAX_PRINTED_EXAMPLES) {
                            printf("[I4 RECON MISMATCH] frame=%ld mb=%ld mismatches=%d maxdiff=%d "
                                   "first@(%d,%d) got=%d want=%d\n",
                                   key.decode_order_idx, key.mb_addr, recon_diff.mismatches,
                                   recon_diff.max_abs_diff, recon_diff.first_mismatch_y,
                                   recon_diff.first_mismatch_x, recon_diff.first_mismatch_got,
                                   recon_diff.first_mismatch_want);
                            printed_examples++;
                        }
                    }
                }
            }
        }
    }

    printf("\n========================================================\n");
    printf("SUMMARY\n");
    printf("========================================================\n");
    printf("Total intra MBs classified   : %ld (I4=%ld, I16=%ld)\n", total_intra, total_i4, total_i16);
    printf("Chroma U checked/mismatched  : %ld / %ld\n", total_chroma_u_checked, chroma_u_mismatch);
    printf("Chroma V checked/mismatched  : %ld / %ld\n", total_chroma_v_checked, chroma_v_mismatch);
    printf("Skipped (missing trace stage): %ld\n", skipped_missing_stage);
    printf("\n");
    printf("I_4x4  pred_y  mismatched MBs: %ld / %ld\n", i4_pred_mb_mismatch, total_i4);
    printf("I_4x4  recon_y mismatched MBs: %ld / %ld\n", i4_recon_mb_mismatch, total_i4);
    printf("I_16x16 pred_y mismatched MBs: %ld / %ld\n",
           i16_pred_mb_mismatch, total_i16);
    if (total_chroma_u_checked == 0 && total_chroma_v_checked == 0) {
        printf("(chroma prediction not checked against JM this run -- no "
               "post_intra_neighbors_chroma records found in trace)\n");
    }
    printf("========================================================\n");

    if (printed_examples == MAX_PRINTED_EXAMPLES) {
        printf("\n(only first %d mismatch examples printed; re-run with grep/filter "
               "for more if needed)\n", MAX_PRINTED_EXAMPLES);
    }

    return (i4_pred_mb_mismatch == 0 && i4_recon_mb_mismatch == 0) ? 0 : 1;
}
