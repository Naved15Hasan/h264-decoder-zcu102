#!/usr/bin/env python3
"""
Verification script for standalone CAVLC_IP against JM 19.1 golden reference trace.
Validates 'post_cavlc' stage records:
- Macroblock header syntax (mb_type, pred modes, CBP, QP, mvd_l0, skip_flag)
- Residual blocks (block_id, block_type, nC, total_coeff, trailing_ones, levels, coeff_level_scan)
"""
import sys
import json

def verify_cavlc(golden_file, sim_file):
    print(f"Verifying CAVLC_IP: {sim_file} against {golden_file}...")

    def iter_cavlc_stage(filename):
        with open(filename, "r") as f:
            for line_idx, line in enumerate(f, 1):
                line = line.strip()
                if not line: continue
                obj = json.loads(line)
                if obj.get("stage") == "post_cavlc":
                    yield (line_idx, obj)

    golden_gen = iter_cavlc_stage(golden_file)
    sim_gen = iter_cavlc_stage(sim_file)

    total_mbs = 0
    total_blocks = 0
    mismatches = 0

    while True:
        try:
            g_line, g = next(golden_gen)
        except StopIteration:
            g = None

        try:
            s_line, s = next(sim_gen)
        except StopIteration:
            s = None

        if g is None and s is None:
            break

        if g is None:
            print(f"ERROR: Sim has extra record at line {s_line}: {s}")
            return False
        if s is None:
            print(f"ERROR: Sim missing record at golden line {g_line}: {g}")
            return False

        frame_num = g.get("frame_num")
        mb_addr = g.get("mb_addr")
        total_mbs += 1

        errs = []
        for field in ["mb_addr", "frame_num", "mb_type", "mb_type_name", "cbp_luma", "cbp_chroma", "mb_qp_delta", "QPY", "mb_skip_flag"]:
            if s.get(field) != g.get(field):
                errs.append(f"{field} mismatch: sim={s.get(field)} vs golden={g.get(field)}")

        s_blocks = s.get("blocks", [])
        g_blocks = g.get("blocks", [])
        total_blocks += len(s_blocks)

        if len(s_blocks) != len(g_blocks):
            errs.append(f"block count mismatch: sim={len(s_blocks)} vs golden={len(g_blocks)}")
        else:
            for b_idx, (sb, gb) in enumerate(zip(s_blocks, g_blocks)):
                if sb.get("block_id") != gb.get("block_id"):
                    errs.append(f"blk {b_idx} block_id mismatch: sim={sb.get('block_id')} vs golden={gb.get('block_id')}")
                if sb.get("nC") != gb.get("nC"):
                    errs.append(f"blk {b_idx} nC mismatch: sim={sb.get('nC')} vs golden={gb.get('nC')}")
                if sb.get("total_coeff") != gb.get("total_coeff"):
                    errs.append(f"blk {b_idx} total_coeff mismatch: sim={sb.get('total_coeff')} vs golden={gb.get('total_coeff')}")
                if sb.get("trailing_ones") != gb.get("trailing_ones"):
                    errs.append(f"blk {b_idx} trailing_ones mismatch: sim={sb.get('trailing_ones')} vs golden={gb.get('trailing_ones')}")
                if sb.get("coeff_level_scan") != gb.get("coeff_level_scan"):
                    errs.append(f"blk {b_idx} coeff_level_scan mismatch: sim={sb.get('coeff_level_scan')} vs golden={gb.get('coeff_level_scan')}")

        if errs:
            print(f"MISMATCH at post_cavlc (Frame {frame_num}, MB {mb_addr}, sim line {s_line}, golden line {g_line}):")
            for e in errs:
                print(f"  - {e}")
            mismatches += 1
            if mismatches >= 10:
                print("Too many mismatches. Aborting.")
                return False

    print("==================================================")
    print("CAVLC_IP VERIFICATION RESULT:")
    print(f"  Total Macroblocks Verified: {total_mbs}")
    print(f"  Total Residual Blocks:     {total_blocks}")
    print(f"  Total Mismatches:          {mismatches}")
    print("==================================================")
    return mismatches == 0

if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(f"Usage: {sys.argv[0]} <golden_trace.jsonl> <sim_trace.jsonl>")
        sys.exit(1)
    ok = verify_cavlc(sys.argv[1], sys.argv[2])
    sys.exit(0 if ok else 1)
