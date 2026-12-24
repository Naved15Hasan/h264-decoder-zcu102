#!/usr/bin/env python3
"""
Verification script for standalone IQIT_IP against JM 19.1 golden reference trace.
Validates 'post_iq_it' stage records:
- residual_y: 256 signed residual samples in 16x16 raster order
- residual_u: 64 signed residual samples in 8x8 raster order
- residual_v: 64 signed residual samples in 8x8 raster order
"""
import sys
import json

def verify_iqit(golden_file, sim_file):
    print(f"Verifying IQIT_IP: {sim_file} against {golden_file}...")

    def iter_iqit_stage(filename):
        with open(filename, "r") as f:
            for line_idx, line in enumerate(f, 1):
                line = line.strip()
                if not line: continue
                obj = json.loads(line)
                if obj.get("stage") == "post_iq_it":
                    yield (line_idx, obj)

    golden_gen = iter_iqit_stage(golden_file)
    sim_gen = iter_iqit_stage(sim_file)

    total_mbs = 0
    total_samples = 0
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

        s_ry = s.get("residual_y", [])
        g_ry = g.get("residual_y", [])
        s_ru = s.get("residual_u", [])
        g_ru = g.get("residual_u", [])
        s_rv = s.get("residual_v", [])
        g_rv = g.get("residual_v", [])

        total_samples += len(s_ry) + len(s_ru) + len(s_rv)

        errs = []
        if s_ry != g_ry:
            for idx, (sv, gv) in enumerate(zip(s_ry, g_ry)):
                if sv != gv:
                    y, x = divmod(idx, 16)
                    errs.append(f"residual_y mismatch at pixel ({y},{x}): sim={sv} vs golden={gv}")
                    break
            if len(s_ry) != len(g_ry):
                errs.append(f"residual_y length mismatch: sim={len(s_ry)} vs golden={len(g_ry)}")

        if s_ru != g_ru:
            for idx, (sv, gv) in enumerate(zip(s_ru, g_ru)):
                if sv != gv:
                    y, x = divmod(idx, 8)
                    errs.append(f"residual_u mismatch at pixel ({y},{x}): sim={sv} vs golden={gv}")
                    break
            if len(s_ru) != len(g_ru):
                errs.append(f"residual_u length mismatch: sim={len(s_ru)} vs golden={len(g_ru)}")

        if s_rv != g_rv:
            for idx, (sv, gv) in enumerate(zip(s_rv, g_rv)):
                if sv != gv:
                    y, x = divmod(idx, 8)
                    errs.append(f"residual_v mismatch at pixel ({y},{x}): sim={sv} vs golden={gv}")
                    break
            if len(s_rv) != len(g_rv):
                errs.append(f"residual_v length mismatch: sim={len(s_rv)} vs golden={len(g_rv)}")

        if errs:
            print(f"MISMATCH at post_iq_it (Frame {frame_num}, MB {mb_addr}, sim line {s_line}, golden line {g_line}):")
            for e in errs:
                print(f"  - {e}")
            mismatches += 1
            if mismatches >= 10:
                print("Too many mismatches. Aborting.")
                return False

    print("==================================================")
    print("IQIT_IP VERIFICATION RESULT:")
    print(f"  Total Macroblocks Verified: {total_mbs}")
    print(f"  Total Residual Samples:     {total_samples}")
    print(f"  Total Mismatches:          {mismatches}")
    print("==================================================")
    return mismatches == 0

if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(f"Usage: {sys.argv[0]} <golden_trace.jsonl> <sim_trace.jsonl>")
        sys.exit(1)
    ok = verify_iqit(sys.argv[1], sys.argv[2])
    sys.exit(0 if ok else 1)
