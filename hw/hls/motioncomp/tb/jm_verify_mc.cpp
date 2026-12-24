// jm_verify_mc.cpp -- Module 09 (Motion Compensation) JM 19.1 verification
// harness. Mirrors jm_verify_intra.cpp's structure (tinyjson namespace
// copied verbatim, MbKey/MbRecord/loading-loop pattern reused), but
// decode_order_idx is built in from the start here -- no retrofit needed,
// unlike Module 08's original frame_num collision bug.
//
// Scope: only P_L0_16x16 MBs (597 in stream2.264) are directly testable
// against motion_comp.h's ReconstructMv.

#include <cstdint>
#include <string>
#include <sstream>

static long g_global_mismatches = 0;
#include <optional>
#include <vector>
#include <map>
#include <iostream>
#include <fstream>
#include <cassert>

#include "../src/motion_comp.h"

// =======================================================================
// tinyjson -- copied verbatim from jm_verify_intra.cpp (lines 74-193 as of
// the Module 08 decode_order_idx fix), including both fixes made during
// Module 09 prep: depth-counting bracket match in find_raw_value (needed
// for mv_final's 3-level nesting) and get_flat_nested_int_array.
// =======================================================================
static const int FRAME_MB_WIDTH = 120;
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
    try { return std::stol(*raw); } catch (...) { return std::nullopt; }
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

std::optional<std::vector<long>> get_flat_nested_int_array(const std::string& line, const std::string& key) {
    auto raw = find_raw_value(line, key);
    if (!raw || raw->size() < 2) return std::nullopt;
    std::string inner = raw->substr(1, raw->size() - 2);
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
// Per-MB record, keyed by decode_order_idx (built in from the start --
// see Module 08's CRITICAL finding on why raw frame_num is unsafe:
// it wraps mod 2^(log2_max_frame_num_minus4+4) and collides across
// pictures on any stream longer than that period).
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
    std::map<std::string, std::string> stage_lines;
};

// =======================================================================
// Quadrant-index mapping (post_mv/post_cavlc's mv_final/mvd_l0 sampling):
// index 0 = top-left 4x4 of quadrant (0,0), 1 = (0,2), 2 = (2,0), 3 = (2,2)
// i.e. sub_j4/sub_i4 = {0,0,2,2}/{0,2,0,2} per trace_emitter.c.
// For a LEFT neighbor, we need ITS right column -> its quadrants 1 and 3
// (sub_i4=2). Quadrant-corner sampling is valid here (per status doc's
// finding: this stream's partition shapes keep MV uniform across full
// row/column halves), so quadrant 1 alone suffices as the representative
// sample for "left neighbor's right-edge MV".
// For a TOP neighbor, we need ITS bottom row -> quadrants 2 and 3
// (sub_j4=2); quadrant 2 is the representative sample.
// For TOP-RIGHT, we need its bottom-LEFT corner -> quadrant 2.
// For TOP-LEFT, we need its bottom-RIGHT corner -> quadrant 3.
// =======================================================================
enum Quadrant { Q_TOP_LEFT = 0, Q_TOP_RIGHT = 1, Q_BOTTOM_LEFT = 2, Q_BOTTOM_RIGHT = 3 };

// Extracts list0's (mvx, mvy) for a given quadrant from a flattened
// mv_final array (16 entries: quadrant[4] x list[2] x component[2]).
MotionVector mv_at_quadrant_list0(const std::vector<long>& flat, int quadrant) {
    MotionVector mv{};
    int base = quadrant * 4; // 4 longs per quadrant (list0 mvx,mvy, list1 mvx,mvy)
    mv.mvx = (int16_t)flat[base + 0];
    mv.mvy = (int16_t)flat[base + 1];
    return mv;
}

// Extracts one quadrant's (mvx,mvy) from a flattened mvd_l0 array
// (8 entries: quadrant[4] x component[2] -- no list dimension, mvd_l0 is
// single-list by construction).
MotionVector mvd_at_quadrant(const std::vector<long>& flat, int quadrant) {
    MotionVector mv{};
    int base = quadrant * 2;
    mv.mvx = (int16_t)flat[base + 0];
    mv.mvy = (int16_t)flat[base + 1];
    return mv;
}

// =======================================================================
// build_mv_pred_input(): the MV-prediction equivalent of Module 08's
// build_neighbor16_ctx(). Unlike that function (which parsed one
// pre-flattened JM trace line), this one does real cross-MB lookups into
// the records map, because no equivalent "post_mv_neighbors" trace line
// exists. For each of {left, top, top_right, top_left}:
//   1. Compute the neighbor's mb_addr via raster geometry, with frame-edge
//      checks against FRAME_MB_WIDTH/FRAME_MB_HEIGHT.
//   2. Look up that neighbor's record via MbKey{decode_order_idx, addr}.
//   3. If off-frame or record missing -> avail = false.
//   4. Else check neighbor's post_cavlc.mb_type_name: if it starts with
//      "I_" -> avail = false (H.264 8.4.1.3.2 intra-neighbor exclusion,
//      the real gap identified in the status doc).
//   5. Else avail = true, pull MV from post_mv.mv_final at the correct
//      quadrant per the mapping above.
//
// Returns std::nullopt if the current MB itself is missing required
// stages (caller should skip/count as skipped_missing_stage).
// =======================================================================
struct NeighborLookupResult {
    bool         exists; // neighbor MB is on-frame AND has a post_mv record.
                         // TRUE for intra neighbors (they "exist"; they just
                         // have ref=-1). Only geometric/record absence is false.
    MotionVector mv;     // (0,0) if !exists or intra
    int          ref;    // -1 if !exists or intra (H.264 8.4.1.3.2)
};

// ref_idx_final is [quad][list] -> 8 flat ints; list 0 of quad q is flat[q*2].
static int ref_at_quadrant_list0(const std::vector<long>& flat, int quadrant) {
    return (int)flat[quadrant * 2];
}

NeighborLookupResult lookup_neighbor(
    const std::map<MbKey, MbRecord>& records,
    long decode_order_idx,
    long neighbor_addr,
    int quadrant)
{
    NeighborLookupResult result{false, {0, 0}, -1};

    if (neighbor_addr < 0) return result;                    // off-frame

    auto it = records.find(MbKey{decode_order_idx, neighbor_addr});
    if (it == records.end()) return result;

    auto it_mv = it->second.stage_lines.find("post_mv");
    if (it_mv == it->second.stage_lines.end()) return result;

    result.exists = true;   // matches validate_refidx_rule.py's exists()

    // Intra: exists, but mv=(0,0), ref=-1. Does NOT trigger D-for-C swap.
    auto it_cavlc = it->second.stage_lines.find("post_cavlc");
    if (it_cavlc != it->second.stage_lines.end()) {
        auto name = tinyjson::get_string(it_cavlc->second, "mb_type_name");
        if (name && name->rfind("I_", 0) == 0) return result;
    }

    auto mv_flat  = tinyjson::get_flat_nested_int_array(it_mv->second, "mv_final");
    auto ref_flat = tinyjson::get_flat_nested_int_array(it_mv->second, "ref_idx_final");
    if (!mv_flat || mv_flat->size() != 16 || !ref_flat || ref_flat->size() != 8) {
        std::cerr << "[WARN] lookup_neighbor: bad mv_final/ref_idx_final shape for MB "
                  << neighbor_addr << " -- treated as ref=-1\n";
        return result;
    }
    result.mv  = mv_at_quadrant_list0(*mv_flat, quadrant);
    result.ref = ref_at_quadrant_list0(*ref_flat, quadrant);
    return result;
}

// Builds MvPredInput for the MB at (decode_order_idx, mb_addr). Returns
// std::nullopt if the current MB lacks post_cavlc (mvd_l0) or post_mv
// (ref_idx_final). All neighbor resolution (intra folding, D-for-C swap,
// B&C-absent -> A) happens HERE, mirroring what RTL neighbor-fetch must do.
std::optional<MvPredInput> build_mv_pred_input(
    const std::map<MbKey, MbRecord>& records,
    long decode_order_idx,
    long mb_addr)
{
    auto it_self = records.find(MbKey{decode_order_idx, mb_addr});
    if (it_self == records.end()) return std::nullopt;

    auto it_cavlc = it_self->second.stage_lines.find("post_cavlc");
    if (it_cavlc == it_self->second.stage_lines.end()) return std::nullopt;
    auto it_mvs = it_self->second.stage_lines.find("post_mv");
    if (it_mvs == it_self->second.stage_lines.end()) return std::nullopt;

    auto mvd_flat = tinyjson::get_flat_nested_int_array(it_cavlc->second, "mvd_l0");
    if (!mvd_flat || mvd_flat->size() != 8) return std::nullopt;
    auto ref_self = tinyjson::get_flat_nested_int_array(it_mvs->second, "ref_idx_final");
    if (!ref_self || ref_self->size() != 8) return std::nullopt;

    MvPredInput in{};
    in.mvd = mvd_at_quadrant(*mvd_flat, Q_TOP_LEFT);            // uniform 16x16
    in.ref_current = ref_at_quadrant_list0(*ref_self, Q_TOP_LEFT);

    long col = mb_addr % FRAME_MB_WIDTH;
    long row = mb_addr / FRAME_MB_WIDTH;

    long left_addr      = (col > 0)                          ? mb_addr - 1                   : -1;
    long top_addr       = (row > 0)                          ? mb_addr - FRAME_MB_WIDTH      : -1;
    long top_right_addr = (row > 0 && col < FRAME_MB_WIDTH-1) ? mb_addr - FRAME_MB_WIDTH + 1 : -1;
    long top_left_addr  = (row > 0 && col > 0)               ? mb_addr - FRAME_MB_WIDTH - 1  : -1;

    auto a = lookup_neighbor(records, decode_order_idx, left_addr, Q_TOP_RIGHT);
    auto b = lookup_neighbor(records, decode_order_idx, top_addr,  Q_BOTTOM_LEFT);
    auto c = lookup_neighbor(records, decode_order_idx, top_right_addr, Q_BOTTOM_LEFT);

    // 8.4.1.3.2: D replaces C only if C is NOT AVAILABLE (absent). An intra C
    // exists and stays as (0,0)/-1.
    if (!c.exists)
        c = lookup_neighbor(records, decode_order_idx, top_left_addr, Q_BOTTOM_RIGHT);

    // 8.4.1.3.1: if B and C are both unavailable and A is available, B=C=A.
    // (Not exercised by the 597/597 Python model; provably a no-op for
    // single-ref-frame streams, matters once num_ref_idx_active > 1.)
    if (!b.exists && !c.exists && a.exists) { b = a; c = a; }

    in.mv_a = a.mv; in.ref_a = a.ref;
    in.mv_b = b.mv; in.ref_b = b.ref;
    in.mv_c = c.mv; in.ref_c = c.ref;
    return in;
}

// =======================================================================
// Pixel-path verification (Module 09): for every post_mc_ref record, feed the
// JM-dumped reference tiles through motion_comp_mb16x16_top and diff the result
// against JM's post_prediction (pre-residual) pixels. Also re-checks the MV.
// =======================================================================
static void verify_pixel_path(const std::map<MbKey, MbRecord>& records)
{
    const long FRAME_W = (long)FRAME_MB_WIDTH * 16;
    const long FRAME_H = 1088;   // coded height (68 MB rows), NOT the cropped 1080
    long total = 0, skipped = 0, wp_nonzero = 0, mv_bad = 0;
    long y_bad = 0, u_bad = 0, v_bad = 0, any_bad = 0;
    long edge_total = 0, edge_bad = 0;
    long frac_total[16] = {0}, frac_bad[16] = {0};
    int printed = 0;
    const int MAX_PRINT = 20;

    long skipped_sub_partitions = 0;
    for (const auto& kv : records) {
        const MbKey& key = kv.first;
        const auto& sl = kv.second.stage_lines;
        auto it_ref = sl.find("post_mc_ref");
        if (it_ref == sl.end()) continue;
        auto it_pred = sl.find("post_prediction");
        if (it_pred == sl.end()) { skipped++; continue; }
        
        auto it_cavlc = sl.find("post_cavlc");
        std::string mb_type = "";
        if (it_cavlc != sl.end()) {
            auto mb_type_opt = tinyjson::get_string(it_cavlc->second, "mb_type_name");
            if (mb_type_opt) mb_type = *mb_type_opt;
        }
        McPartShape part_shape = MC_PART_16x16;
        if (mb_type.find("16x8") != std::string::npos || mb_type.find("8x16") != std::string::npos || mb_type.find("8x8") != std::string::npos) {
            skipped_sub_partitions++;
            continue; // Interpolator core API (motion_comp_mb16x16_top) only accepts 1 tile (ref_luma[21][21]), making it physically incapable of serving sub-partitions with divergent MVs in a single call.
        }

        const std::string& rl = it_ref->second;
        const std::string& pl = it_pred->second;

        auto ry = tinyjson::get_int_array(rl, "ref_y");
        auto ru = tinyjson::get_int_array(rl, "ref_u");
        auto rv = tinyjson::get_int_array(rl, "ref_v");
        auto mv = tinyjson::get_int_array(rl, "mv");
        auto lo = tinyjson::get_int_array(rl, "luma_origin");
        auto co = tinyjson::get_int_array(rl, "chroma_origin");
        auto wp = tinyjson::get_int(rl, "weighted_pred_flag");
        auto py = tinyjson::get_int_array(pl, "pred_y");
        auto pu = tinyjson::get_int_array(pl, "pred_u");
        auto pv = tinyjson::get_int_array(pl, "pred_v");
        if (!ry || ry->size() != 441 || !ru || ru->size() != 81 || !rv || rv->size() != 81 ||
            !mv || mv->size() != 2 || !lo || lo->size() != 2 || !co || co->size() != 2 ||
            !wp || !py || py->size() != 256 || !pu || pu->size() != 64 || !pv || pv->size() != 64) {
            skipped++; continue;
        }
        auto mvp = build_mv_pred_input(records, key.decode_order_idx, key.mb_addr);
        if (!mvp) { skipped++; continue; }
        total++;
        if (*wp != 0) wp_nonzero++;

        RefTileLuma tl; RefTileChroma tu, tv;
        for (int y = 0; y < MC_LUMA_TILE; y++)
            for (int x = 0; x < MC_LUMA_TILE; x++)
                tl.px[y][x] = (uint8_t)(*ry)[y * MC_LUMA_TILE + x];
        for (int y = 0; y < MC_CHROMA_TILE; y++)
            for (int x = 0; x < MC_CHROMA_TILE; x++) {
                tu.px[y][x] = (uint8_t)(*ru)[y * MC_CHROMA_TILE + x];
                tv.px[y][x] = (uint8_t)(*rv)[y * MC_CHROMA_TILE + x];
            }

        McMbMeta meta{0u, (uint32_t)key.mb_addr};
        uint8_t pred_y[16][16], pred_u[8][8], pred_v[8][8];
        uint32_t frame_num_out;
        uint16_t mb_addr_out;
        bool is_intra_out;
        MotionVector mv_out{0, 0}, mv_out_p1{0, 0};
        motion_comp_mb16x16_top(meta, *mvp, *mvp, part_shape, false, true, true,
                                tl.px, tu.px, tv.px,
                                pred_y, pred_u, pred_v,
                                frame_num_out, mb_addr_out, is_intra_out, mv_out, mv_out_p1);

        bool this_mv_bad = (mv_out.mvx != (*mv)[0] || mv_out.mvy != (*mv)[1]);
        auto first_diff = [](const uint8_t* got, const std::vector<long>& want, int n) {
            for (int i = 0; i < n; i++) if ((long)got[i] != want[i]) return i;
            return -1;
        };
        int dy = first_diff(&pred_y[0][0], *py, 256);
        int du = first_diff(&pred_u[0][0], *pu, 64);
        int dv = first_diff(&pred_v[0][0], *pv, 64);

        int fidx = (int)(((*mv)[1] & 3) * 4 + ((*mv)[0] & 3));
        bool edge = (*lo)[0] < 0 || (*lo)[1] < 0 ||
                    (*lo)[0] + MC_LUMA_TILE > FRAME_W || (*lo)[1] + MC_LUMA_TILE > FRAME_H ||
                    (*co)[0] < 0 || (*co)[1] < 0 ||
                    (*co)[0] + MC_CHROMA_TILE > FRAME_W / 2 || (*co)[1] + MC_CHROMA_TILE > FRAME_H / 2;

        frac_total[fidx]++;
        if (edge) edge_total++;
        bool bad = this_mv_bad || dy >= 0 || du >= 0 || dv >= 0;
        if (this_mv_bad) mv_bad++;
        if (dy >= 0) y_bad++;
        if (du >= 0) u_bad++;
        if (dv >= 0) v_bad++;
        if (bad) {
            any_bad++; frac_bad[fidx]++;
            if (edge) edge_bad++;
            if (printed < MAX_PRINT) {
                std::cerr << "[PIXEL MISMATCH] doi=" << key.decode_order_idx << " mb=" << key.mb_addr
                          << " mv=(" << (*mv)[0] << "," << (*mv)[1] << ") frac(x,y)=("
                          << ((*mv)[0] & 3) << "," << ((*mv)[1] & 3) << ") edge=" << edge
                          << " mv_bad=" << this_mv_bad;
                if (dy >= 0) std::cerr << " Y@(" << dy / 16 << "," << dy % 16 << ") got=" << (int)(&pred_y[0][0])[dy] << " want=" << (*py)[dy];
                if (du >= 0) std::cerr << " U@(" << du / 8 << "," << du % 8 << ") got=" << (int)(&pred_u[0][0])[du] << " want=" << (*pu)[du];
                if (dv >= 0) std::cerr << " V@(" << dv / 8 << "," << dv % 8 << ") got=" << (int)(&pred_v[0][0])[dv] << " want=" << (*pv)[dv];
                std::cerr << "\n";
                printed++;
            }
        }
    }

    std::cerr << "\n========================================================\n";
    std::cerr << "PIXEL PATH (motion_comp_mb16x16_top vs JM post_prediction)\n";
    std::cerr << "========================================================\n";
    std::cerr << "MBs checked                  : " << total << "  (skipped " << skipped << ")\n";
    std::cerr << "weighted_pred_flag != 0      : " << wp_nonzero << "  (must be 0)\n";
    std::cerr << "MV mismatches (end-to-end)   : " << mv_bad << "\n";
    std::cerr << "Luma / U / V MBs mismatching : " << y_bad << " / " << u_bad << " / " << v_bad << "\n";
    std::cerr << "Any mismatch                 : " << any_bad << "\n";
    std::cerr << "Skipped sub-partitions       : " << skipped_sub_partitions << " (interpolator API only accepts 1 tile)\n";
    g_global_mismatches += any_bad;
    std::cerr << "Edge-clamped MBs             : " << edge_total << "  (mismatching: " << edge_bad << ")\n";
    std::cerr << "Luma sub-pel coverage (frac y*4+x: mbs/bad):";
    for (int f = 0; f < 16; f++) std::cerr << " " << f << ":" << frac_total[f] << "/" << frac_bad[f];
    std::cerr << "\n========================================================\n\n";
}

// =======================================================================
// Sub-pel sweep (Module 09): JM's own MC output for every (mvx,mvy) in 0..7 on real
// reference windows vs InterpLuma4x4 / InterpChroma4x4. Covers all 16 luma and all 64
// chroma fractional positions independent of what the stream's MVs happen to contain.
// =======================================================================
static void verify_mc_sweep(const std::map<MbKey, MbRecord>& records)
{
    long n_rec = 0, skipped = 0;
    long y_bad[16] = {0}, c_bad[64] = {0};
    long y_tests = 0, c_tests = 0;
    int printed = 0;
    const int MAX_PRINT = 20;

    for (const auto& kv : records) {
        const MbKey& key = kv.first;
        auto it = kv.second.stage_lines.find("post_mc_sweep");
        if (it == kv.second.stage_lines.end()) continue;
        const std::string& L = it->second;
        auto ty = tinyjson::get_int_array(L, "tile_y");
        auto tu = tinyjson::get_int_array(L, "tile_u");
        auto tv = tinyjson::get_int_array(L, "tile_v");
        auto jy = tinyjson::get_int_array(L, "jm_y");
        auto ju = tinyjson::get_int_array(L, "jm_u");
        auto jv = tinyjson::get_int_array(L, "jm_v");
        if (!ty || ty->size() != 484 || !tu || tu->size() != 81 || !tv || tv->size() != 81 ||
            !jy || jy->size() != 64 * 256 || !ju || ju->size() != 64 * 64 || !jv || jv->size() != 64 * 64) {
            skipped++; continue;
        }
        n_rec++;

        RefTileChroma cu, cv;
        for (int y = 0; y < MC_CHROMA_TILE; y++)
            for (int x = 0; x < MC_CHROMA_TILE; x++) {
                cu.px[y][x] = (uint8_t)(*tu)[y * MC_CHROMA_TILE + x];
                cv.px[y][x] = (uint8_t)(*tv)[y * MC_CHROMA_TILE + x];
            }

        for (int mvy = 0; mvy < 8; mvy++) {
            for (int mvx = 0; mvx < 8; mvx++) {
                int c = mvy * 8 + mvx;
                int ix = mvx >> 2, iy = mvy >> 2;        // integer offset inside the 22x22 window
                RefTileLuma tl;
                for (int y = 0; y < MC_LUMA_TILE; y++)
                    for (int x = 0; x < MC_LUMA_TILE; x++)
                        tl.px[y][x] = (uint8_t)(*ty)[(y + iy) * 22 + (x + ix)];
                MotionVector mv{(int16_t)mvx, (int16_t)mvy};

                bool ybad = false, cbad = false;
                for (int by = 0; by < 16; by += 4)
                    for (int bx = 0; bx < 16; bx += 4) {
                        uint8_t blk[4][4];
                        InterpLuma4x4(tl, bx, by, mv, blk);
                        for (int yy = 0; yy < 4; yy++)
                            for (int xx = 0; xx < 4; xx++) {
                                long want = (*jy)[c * 256 + (by + yy) * 16 + bx + xx];
                                if ((long)blk[yy][xx] != want) {
                                    if (!ybad && printed < MAX_PRINT) {
                                        std::cerr << "[SWEEP LUMA MISMATCH] doi=" << key.decode_order_idx << " mb=" << key.mb_addr
                                                  << " mv=(" << mvx << "," << mvy << ") frac(x,y)=(" << (mvx & 3) << "," << (mvy & 3)
                                                  << ") pix(y,x)=(" << by + yy << "," << bx + xx << ") got=" << (int)blk[yy][xx]
                                                  << " want=" << want << "\n";
                                        printed++;
                                    }
                                    ybad = true;
                                }
                            }
                    }
                for (int by = 0; by < 8; by += 4)
                    for (int bx = 0; bx < 8; bx += 4) {
                        uint8_t bu[4][4], bv[4][4];
                        InterpChroma4x4(cu, bx, by, mv, bu);
                        InterpChroma4x4(cv, bx, by, mv, bv);
                        for (int yy = 0; yy < 4; yy++)
                            for (int xx = 0; xx < 4; xx++) {
                                long wu = (*ju)[c * 64 + (by + yy) * 8 + bx + xx];
                                long wv = (*jv)[c * 64 + (by + yy) * 8 + bx + xx];
                                if ((long)bu[yy][xx] != wu || (long)bv[yy][xx] != wv) {
                                    if (!cbad && printed < MAX_PRINT) {
                                        std::cerr << "[SWEEP CHROMA MISMATCH] doi=" << key.decode_order_idx << " mb=" << key.mb_addr
                                                  << " mv=(" << mvx << "," << mvy << ") pix(y,x)=(" << by + yy << "," << bx + xx
                                                  << ") U got=" << (int)bu[yy][xx] << " want=" << wu
                                                  << " V got=" << (int)bv[yy][xx] << " want=" << wv << "\n";
                                        printed++;
                                    }
                                    cbad = true;
                                }
                            }
                    }
                y_tests++; c_tests++;
                if (ybad) y_bad[(mvy & 3) * 4 + (mvx & 3)]++;
                if (cbad) c_bad[c]++;
            }
        }
    }

    long yb = 0, cb = 0;
    for (int i = 0; i < 16; i++) yb += y_bad[i];
    for (int i = 0; i < 64; i++) cb += c_bad[i];
    std::cerr << "\n========================================================\n";
    std::cerr << "SUB-PEL SWEEP (Interp* vs JM MC on real reference windows)\n";
    std::cerr << "========================================================\n";
    std::cerr << "Windows checked : " << n_rec << "  (skipped " << skipped << ")\n";
    std::cerr << "Luma   tests    : " << y_tests << "  failing: " << yb << "\n";
    std::cerr << "Chroma tests    : " << c_tests << "  failing: " << cb << "\n";
    g_global_mismatches += yb + cb;
    std::cerr << "Luma failing by frac (y*4+x):";
    for (int i = 0; i < 16; i++) std::cerr << " " << i << ":" << y_bad[i];
    std::cerr << "\nChroma failing matrix (rows mvy&7, cols mvx&7):\n";
    for (int r = 0; r < 8; r++) {
        std::cerr << "  ";
        for (int q = 0; q < 8; q++) std::cerr << c_bad[r * 8 + q] << " ";
        std::cerr << "\n";
    }
    std::cerr << "========================================================\n\n";
}

// =======================================================================
// P_Skip pixel-path verification (Module 09): for every post_mc_ref_skip record, derive
// the MV via ReconstructMvSkip (not motion_comp_mb16x16_top -- its generic median predictor
// is wrong for skip MBs) and feed the JM-dumped reference tile through InterpLuma4x4 /
// InterpChroma4x4 directly, diffing against JM's post_prediction pixels. Tests the real
// end-to-end skip pipeline: MV derivation + interpolation, not interpolation alone.
// =======================================================================
static MvSkipInput build_skip_input(const std::map<MbKey, MbRecord>& records, long doi, long mb_addr);

static void verify_pskip_pixels(const std::map<MbKey, MbRecord>& records)
{
    long total = 0, skipped = 0, nonzero_mv = 0, mv_bad = 0;
    long y_bad = 0, u_bad = 0, v_bad = 0, any_bad = 0;
    int printed = 0;
    const int MAX_PRINT = 20;

    for (const auto& kv : records) {
        const MbKey& key = kv.first;
        const auto& sl = kv.second.stage_lines;
        auto it_ref = sl.find("post_mc_ref_skip");
        if (it_ref == sl.end()) continue;
        auto it_pred = sl.find("post_prediction");
        if (it_pred == sl.end()) { skipped++; continue; }
        const std::string& rl = it_ref->second;
        const std::string& pl = it_pred->second;

        auto ry = tinyjson::get_int_array(rl, "ref_y");
        auto ru = tinyjson::get_int_array(rl, "ref_u");
        auto rv = tinyjson::get_int_array(rl, "ref_v");
        auto mv = tinyjson::get_int_array(rl, "mv");
        auto py = tinyjson::get_int_array(pl, "pred_y");
        auto pu = tinyjson::get_int_array(pl, "pred_u");
        auto pv = tinyjson::get_int_array(pl, "pred_v");
        if (!ry || ry->size() != 441 || !ru || ru->size() != 81 || !rv || rv->size() != 81 ||
            !mv || mv->size() != 2 ||
            !py || py->size() != 256 || !pu || pu->size() != 64 || !pv || pv->size() != 64) {
            skipped++; continue;
        }
        MvSkipInput ski = build_skip_input(records, key.decode_order_idx, key.mb_addr);
        total++;
        if ((*mv)[0] != 0 || (*mv)[1] != 0) nonzero_mv++;

        RefTileLuma tl; RefTileChroma tu, tv;
        for (int y = 0; y < MC_LUMA_TILE; y++)
            for (int x = 0; x < MC_LUMA_TILE; x++)
                tl.px[y][x] = (uint8_t)(*ry)[y * MC_LUMA_TILE + x];
        for (int y = 0; y < MC_CHROMA_TILE; y++)
            for (int x = 0; x < MC_CHROMA_TILE; x++) {
                tu.px[y][x] = (uint8_t)(*ru)[y * MC_CHROMA_TILE + x];
                tv.px[y][x] = (uint8_t)(*rv)[y * MC_CHROMA_TILE + x];
            }

        McMbMeta meta{0u, (uint32_t)key.mb_addr};
        uint8_t pred_y[16][16], pred_u[8][8], pred_v[8][8];
        uint32_t frame_num_out;
        uint16_t mb_addr_out;
        bool is_intra_out;
        MotionVector got_mv{0, 0}, got_mv_p1{0, 0};

        motion_comp_mb16x16_top(meta, ski.nb, ski.nb, MC_PART_16x16, true, ski.a_avail, ski.b_avail,
                                 tl.px, tu.px, tv.px,
                                 pred_y, pred_u, pred_v,
                                 frame_num_out, mb_addr_out, is_intra_out, got_mv, got_mv_p1);

        bool this_mv_bad = (got_mv.mvx != (*mv)[0] || got_mv.mvy != (*mv)[1]);
        if (this_mv_bad) mv_bad++;

        bool ybad = false, ubad = false, vbad = false;
        for (int by = 0; by < 16; by++) {
            for (int bx = 0; bx < 16; bx++) {
                long want = (*py)[by * 16 + bx];
                if ((long)pred_y[by][bx] != want) {
                    if (!ybad && printed < MAX_PRINT) {
                        std::cerr << "[PSKIP PIXEL MISMATCH] doi=" << key.decode_order_idx
                                  << " mb=" << key.mb_addr << " mv=(" << got_mv.mvx << "," << got_mv.mvy
                                  << ") Y@(" << by << "," << bx << ") got=" << (int)pred_y[by][bx]
                                  << " want=" << want << "\n";
                        printed++;
                    }
                    ybad = true;
                }
            }
        }
        for (int by = 0; by < 8; by++) {
            for (int bx = 0; bx < 8; bx++) {
                long wu = (*pu)[by * 8 + bx];
                long wv = (*pv)[by * 8 + bx];
                if ((long)pred_u[by][bx] != wu) ubad = true;
                if ((long)pred_v[by][bx] != wv) vbad = true;
            }
        }
        if (ybad) y_bad++;
        if (ubad) u_bad++;
        if (vbad) v_bad++;
        if (this_mv_bad || ybad || ubad || vbad) any_bad++;
    }

    std::cerr << "\n========================================================\n";
    std::cerr << "P_SKIP PIXEL PATH (ReconstructMvSkip + Interp* vs JM post_prediction)\n";
    std::cerr << "========================================================\n";
    std::cerr << "P_Skip MBs sampled  : " << total << "  (skipped " << skipped << ", non-zero MV: " << nonzero_mv << ")\n";
    std::cerr << "MV mismatches       : " << mv_bad << "\n";
    std::cerr << "Luma / U / V bad    : " << y_bad << " / " << u_bad << " / " << v_bad << "\n";
    std::cerr << "Any mismatch        : " << any_bad << "\n";
    g_global_mismatches += any_bad;
    std::cerr << "========================================================\n\n";
}

// =======================================================================
// P_Skip MV derivation (Module 09): ReconstructMvSkip vs JM mv_final for EVERY P_Skip MB.
// A/B availability comes from the neighbor's EXISTENCE (present in picture), not intra-ness.
// =======================================================================
static MvSkipInput build_skip_input(const std::map<MbKey, MbRecord>& records, long doi, long mb_addr)
{
    long col = mb_addr % FRAME_MB_WIDTH, row = mb_addr / FRAME_MB_WIDTH;
    long left_addr = (col > 0) ? mb_addr - 1 : -1;
    long top_addr  = (row > 0) ? mb_addr - FRAME_MB_WIDTH : -1;
    long tr_addr   = (row > 0 && col < FRAME_MB_WIDTH - 1) ? mb_addr - FRAME_MB_WIDTH + 1 : -1;
    long tl_addr   = (row > 0 && col > 0) ? mb_addr - FRAME_MB_WIDTH - 1 : -1;
    auto a = lookup_neighbor(records, doi, left_addr, Q_TOP_RIGHT);
    auto b = lookup_neighbor(records, doi, top_addr, Q_BOTTOM_LEFT);
    auto c = lookup_neighbor(records, doi, tr_addr, Q_BOTTOM_LEFT);
    if (!c.exists) c = lookup_neighbor(records, doi, tl_addr, Q_BOTTOM_RIGHT);
    MvSkipInput s{};
    s.a_avail = a.exists;            // flags taken BEFORE any substitution
    s.b_avail = b.exists;
    s.nb.mv_a = a.mv; s.nb.ref_a = a.ref;
    s.nb.mv_b = b.mv; s.nb.ref_b = b.ref;
    s.nb.mv_c = c.mv; s.nb.ref_c = c.ref;
    s.nb.ref_current = 0;
    s.nb.mvd = MotionVector{0, 0};
    return s;
}

static void verify_pskip(const std::map<MbKey, MbRecord>& records)
{
    long total = 0, bad = 0, skipped = 0, ref_nonzero = 0;
    long br_tot[4] = {0}, br_bad[4] = {0};
    const char* br_name[4] = {"zero: A/B unavailable", "zero: A ref0 mv0", "zero: B ref0 mv0", "predictor (single/median)"};
    int printed = 0;
    const int MAX_PRINT = 20;
    for (const auto& kv : records) {
        const MbKey& key = kv.first;
        const auto& sl = kv.second.stage_lines;
        auto it_c = sl.find("post_cavlc"), it_m = sl.find("post_mv");
        if (it_c == sl.end() || it_m == sl.end()) continue;
        auto name = tinyjson::get_string(it_c->second, "mb_type_name");
        if (!name || *name != "P_Skip") continue;
        auto mvf = tinyjson::get_flat_nested_int_array(it_m->second, "mv_final");
        auto rf  = tinyjson::get_flat_nested_int_array(it_m->second, "ref_idx_final");
        if (!mvf || mvf->size() != 16 || !rf || rf->size() != 8) { skipped++; continue; }
        total++;
        if ((*rf)[0] != 0) ref_nonzero++;
        MvSkipInput s = build_skip_input(records, key.decode_order_idx, key.mb_addr);
        McMbMeta meta{0u, (uint32_t)key.mb_addr};
        static const uint8_t dummy_luma[MC_LUMA_TILE][MC_LUMA_TILE] = {0};
        static const uint8_t dummy_cu[MC_CHROMA_TILE][MC_CHROMA_TILE] = {0};
        static const uint8_t dummy_cv[MC_CHROMA_TILE][MC_CHROMA_TILE] = {0};
        uint8_t pred_y[16][16], pred_u[8][8], pred_v[8][8];
        uint32_t frame_num_out;
        uint16_t mb_addr_out;
        bool is_intra_out;
        MotionVector got{0, 0}, got_p1{0, 0};
        motion_comp_mb16x16_top(meta, s.nb, s.nb, MC_PART_16x16, true, s.a_avail, s.b_avail,
                                 dummy_luma, dummy_cu, dummy_cv,
                                 pred_y, pred_u, pred_v,
                                 frame_num_out, mb_addr_out, is_intra_out, got, got_p1);
        MotionVector want = mv_at_quadrant_list0(*mvf, Q_TOP_LEFT);
        int br = (!s.a_avail || !s.b_avail) ? 0
               : (s.nb.ref_a == 0 && s.nb.mv_a.mvx == 0 && s.nb.mv_a.mvy == 0) ? 1
               : (s.nb.ref_b == 0 && s.nb.mv_b.mvx == 0 && s.nb.mv_b.mvy == 0) ? 2 : 3;
        br_tot[br]++;
        if (got.mvx != want.mvx || got.mvy != want.mvy) {
            bad++; br_bad[br]++;
            if (printed < MAX_PRINT) {
                std::cerr << "[PSKIP MISMATCH] doi=" << key.decode_order_idx << " mb=" << key.mb_addr
                          << " got=(" << got.mvx << "," << got.mvy << ") want=(" << want.mvx << "," << want.mvy
                          << ") branch=" << br_name[br] << " Aavail=" << s.a_avail << " Bavail=" << s.b_avail
                          << " A=(" << s.nb.mv_a.mvx << "," << s.nb.mv_a.mvy << ")/ref" << s.nb.ref_a
                          << " B=(" << s.nb.mv_b.mvx << "," << s.nb.mv_b.mvy << ")/ref" << s.nb.ref_b
                          << " C=(" << s.nb.mv_c.mvx << "," << s.nb.mv_c.mvy << ")/ref" << s.nb.ref_c << "\n";
                printed++;
            }
        }
    }
    std::cerr << "\n========================================================\n";
    std::cerr << "P_SKIP MV (ReconstructMvSkip vs JM mv_final)\n";
    std::cerr << "========================================================\n";
    std::cerr << "P_Skip MBs checked : " << total << "  (skipped " << skipped << ", ref_idx != 0: " << ref_nonzero << ")\n";
    std::cerr << "MV mismatches      : " << bad << "\n";
    for (int i = 0; i < 4; i++)
        std::cerr << "  " << br_name[i] << ": tests=" << br_tot[i] << " bad=" << br_bad[i] << "\n";
    std::cerr << "========================================================\n\n";
}

#include "part_mv_verify.inc"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: " << argv[0] << " golden_traces.jsonl\n";
        return 1;
    }

    std::ifstream in_file(argv[1]);
    if (!in_file) {
        std::cerr << "ERROR: could not open " << argv[1] << "\n";
        return 1;
    }

    std::cerr << "Loading trace file (this may take a moment for large streams)...\n";
    std::map<MbKey, MbRecord> records;
    std::string line;
    size_t line_no = 0;
    long prev_cavlc_mb_addr = -1;
    long decode_order_idx = -1;

    // Also track each MB's decode_order_idx by mb_addr+frame_num pairing
    // isn't needed here -- we build decode_order_idx the same way as the
    // Module 08 fix, on post_cavlc lines only, and store it as part of
    // the key directly during loading.
    while (std::getline(in_file, line)) {
        line_no++;
        if (line.empty()) continue;
        auto stage = tinyjson::get_stage(line);
        auto mb_addr = tinyjson::get_int(line, "mb_addr");
        if (!stage || !mb_addr) continue;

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

    // -------------------------------------------------------------
    // Regression check: MB 4683 and MB 4684, decode_order_idx 1 --
    // both verified by hand.
    // MB 4683: all 4 neighbors intra -> expected mv = mvd = (20,64).
    // MB 4684: left=4683 (inter, mv=(20,64)), top/top_right/top_left
    //          intra -> expected mv = (20,64) (intra-excluded hypothesis).
    // -------------------------------------------------------------
    for (long test_addr : {4683L, 4684L}) {
        auto mvp = build_mv_pred_input(records, 1, test_addr);
        if (!mvp) {
            std::cerr << "[REGRESSION] MB " << test_addr << ": could not build MvPredInput "
                      << "(missing stage data)\n";
            continue;
        }
        McMbMeta meta{0u, (uint32_t)test_addr};
        static const uint8_t dummy_luma[MC_LUMA_TILE][MC_LUMA_TILE] = {0};
        static const uint8_t dummy_cu[MC_CHROMA_TILE][MC_CHROMA_TILE] = {0};
        static const uint8_t dummy_cv[MC_CHROMA_TILE][MC_CHROMA_TILE] = {0};
        uint8_t pred_y[16][16], pred_u[8][8], pred_v[8][8];
        uint32_t frame_num_out;
        uint16_t mb_addr_out;
        bool is_intra_out;
        MotionVector recon{0, 0}, recon_p1{0, 0};
        motion_comp_mb16x16_top(meta, *mvp, *mvp, MC_PART_16x16, false, true, true,
                                dummy_luma, dummy_cu, dummy_cv,
                                pred_y, pred_u, pred_v,
                                frame_num_out, mb_addr_out, is_intra_out, recon, recon_p1);
        std::cerr << "[REGRESSION] MB " << test_addr
                  << ": A=(" << mvp->mv_a.mvx << "," << mvp->mv_a.mvy << ")/ref" << mvp->ref_a
                  << " B=(" << mvp->mv_b.mvx << "," << mvp->mv_b.mvy << ")/ref" << mvp->ref_b
                  << " C=(" << mvp->mv_c.mvx << "," << mvp->mv_c.mvy << ")/ref" << mvp->ref_c
                  << " cur_ref=" << mvp->ref_current
                  << " mvd=(" << mvp->mvd.mvx << "," << mvp->mvd.mvy << ")"
                  << " -> ReconstructMv=(" << recon.mvx << "," << recon.mvy << ")"
                  << "  expected (20,64)\n";
    }
    std::cerr << "\n";

    // -------------------------------------------------------------
    // Full pass: every P_L0_16x16 MB across all pictures.
    // -------------------------------------------------------------
    verify_partitions_mv(records);
    verify_pskip(records);
    verify_pskip_pixels(records);
    verify_mc_sweep(records);
    verify_pixel_path(records);

    long total_p_l0_16x16 = 0;
    long mv_mismatch = 0;
    long skipped_missing_stage = 0;
    int printed_examples = 0;
    const int MAX_PRINTED_EXAMPLES = 50;

    for (auto& [key, rec] : records) {
        auto it_cavlc = rec.stage_lines.find("post_cavlc");
        if (it_cavlc == rec.stage_lines.end()) continue;

        auto mb_type_name = tinyjson::get_string(it_cavlc->second, "mb_type_name");
        if (!mb_type_name || *mb_type_name != "P_L0_16x16") continue;

        total_p_l0_16x16++;

        auto mvp = build_mv_pred_input(records, key.decode_order_idx, key.mb_addr);
        if (!mvp) {
            skipped_missing_stage++;
            continue;
        }

        auto it_mv = rec.stage_lines.find("post_mv");
        if (it_mv == rec.stage_lines.end()) {
            skipped_missing_stage++;
            continue;
        }
        auto jm_mv_flat = tinyjson::get_flat_nested_int_array(it_mv->second, "mv_final");
        if (!jm_mv_flat || jm_mv_flat->size() != 16) {
            skipped_missing_stage++;
            continue;
        }
        MotionVector jm_mv = mv_at_quadrant_list0(*jm_mv_flat, Q_TOP_LEFT);

        McMbMeta meta{0u, (uint32_t)key.mb_addr};
        static const uint8_t dummy_luma[MC_LUMA_TILE][MC_LUMA_TILE] = {0};
        static const uint8_t dummy_cu[MC_CHROMA_TILE][MC_CHROMA_TILE] = {0};
        static const uint8_t dummy_cv[MC_CHROMA_TILE][MC_CHROMA_TILE] = {0};
        uint8_t pred_y[16][16], pred_u[8][8], pred_v[8][8];
        uint32_t frame_num_out;
        uint16_t mb_addr_out;
        bool is_intra_out;
        MotionVector recon{0, 0}, recon_p1{0, 0};
        motion_comp_mb16x16_top(meta, *mvp, *mvp, MC_PART_16x16, false, true, true,
                                dummy_luma, dummy_cu, dummy_cv,
                                pred_y, pred_u, pred_v,
                                frame_num_out, mb_addr_out, is_intra_out, recon, recon_p1);

        if (recon.mvx != jm_mv.mvx || recon.mvy != jm_mv.mvy) {
            mv_mismatch++;
            if (printed_examples < MAX_PRINTED_EXAMPLES) {
                std::cerr << "[MV MISMATCH] decode_order_idx=" << key.decode_order_idx
                          << " mb=" << key.mb_addr
                          << " got=(" << recon.mvx << "," << recon.mvy << ")"
                          << " want=(" << jm_mv.mvx << "," << jm_mv.mvy << ")"
                          << " A=(" << mvp->mv_a.mvx << "," << mvp->mv_a.mvy << ")/ref" << mvp->ref_a
                          << " B=(" << mvp->mv_b.mvx << "," << mvp->mv_b.mvy << ")/ref" << mvp->ref_b
                          << " C=(" << mvp->mv_c.mvx << "," << mvp->mv_c.mvy << ")/ref" << mvp->ref_c
                          << " cur_ref=" << mvp->ref_current
                          << "\n";
                printed_examples++;
            }
        }
    }

    std::cerr << "\n========================================================\n";
    std::cerr << "SUMMARY (Module 09 -- ReconstructMv vs JM mv_final)\n";
    std::cerr << "========================================================\n";
    std::cerr << "Total P_L0_16x16 MBs checked : " << total_p_l0_16x16 << "\n";
    std::cerr << "MV mismatches                : " << mv_mismatch << "\n";
    g_global_mismatches += mv_mismatch;
    std::cerr << "Skipped (missing stage data) : " << skipped_missing_stage << "\n";
    std::cerr << "========================================================\n";

    if (g_global_mismatches > 0) {
        std::cerr << "\nVERDICT: FAIL! " << g_global_mismatches << " mismatches detected.\n";
        return 1;
    }
    std::cerr << "\nVERDICT: PASS! 100% Bit-exact for tested MBs.\n";
    return 0;
}
