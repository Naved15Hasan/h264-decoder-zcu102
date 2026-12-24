#!/usr/bin/env python3
"""
validate_stream.py -- gate a .264 file against what the ZCU102 decoder supports.

The PL decoder implements H.264 Constrained-Baseline-style decoding with hard
limits; a stream outside them can hang it (F12: >1 slice per picture), which
costs a PL reprogram on the board. Every stream that enters the benchmark kit
must pass this check.

Checked from the bitstream itself (own Annex-B / SPS / PPS / slice-header parse,
no ffprobe dependency for the hard limits):
  * profile_idc 66 (Baseline) -- constraint_set1 (Constrained Baseline) reported
  * chroma 4:2:0 8-bit, frame_mbs_only_flag = 1
  * picture size 1920x1080 (120 x 68 MBs, crop to 1080)
  * max_num_ref_frames <= 1
  * entropy_coding_mode_flag = 0 (CAVLC), num_slice_groups = 1 (no FMO),
    weighted_pred_flag = 0, redundant_pic_cnt_present = 0
  * exactly one slice per picture (first_mb_in_slice == 0 for every VCL NAL)
  * only I and P slices
  * staged size (non-VCL stripped + 10 B tail) <= 32 MiB DMA buffer
  * every slice NAL (RBSP, emulation-prevention removed) <= 2 MiB - 4 KiB: the
    decoder latches a fixed 2,097,152-byte slice budget (F18) and faults past it
Not checkable without a full macroblock parse (so not checked): sub-8x8 inter
partitions (sub_mb_type 1-3), which the decoder rejects by design (D1).
Also reports frame count, IDR count, average bitrate at the VUI frame rate.

usage: validate_stream.py <file.264> [...] [--json] [--max-bytes N]
exit status: 0 if every file passes, 1 otherwise.
"""
import json
import os
import sys

DMA_BUF_BYTES = 32 * 1024 * 1024
TAIL = 10
SLICE_BUDGET = 2097152          # h264_decoder_top.v latched_slice_size (F18)
SLICE_MARGIN = 4096             # header bytes + rounding; stay clearly below the budget


class BitReader:
    def __init__(self, data):
        # strip emulation-prevention bytes (00 00 03 -> 00 00)
        out = bytearray()
        zeros = 0
        for b in data:
            if zeros >= 2 and b == 3:
                zeros = 0
                continue
            out.append(b)
            zeros = zeros + 1 if b == 0 else 0
        self.d = bytes(out)
        self.p = 0

    def u(self, n):
        v = 0
        for _ in range(n):
            byte = self.d[self.p >> 3] if (self.p >> 3) < len(self.d) else 0
            v = (v << 1) | ((byte >> (7 - (self.p & 7))) & 1)
            self.p += 1
        return v

    def ue(self):
        z = 0
        while self.u(1) == 0:
            z += 1
            if z > 31:
                raise ValueError("bad exp-golomb")
        return (1 << z) - 1 + self.u(z)

    def se(self):
        k = self.ue()
        return (k + 1) // 2 if k & 1 else -(k // 2)


def nal_units(buf):
    """yield (offset, nal_bytes_without_startcode)"""
    i, n = 0, len(buf)
    starts = []
    while i + 3 <= n:
        if buf[i] == 0 and buf[i + 1] == 0 and buf[i + 2] == 1:
            starts.append((i, 3))
            i += 3
        elif i + 4 <= n and buf[i] == 0 and buf[i + 1] == 0 and buf[i + 2] == 0 and buf[i + 3] == 1:
            starts.append((i, 4))
            i += 4
        else:
            i += 1
    for k, (s, l) in enumerate(starts):
        e = starts[k + 1][0] if k + 1 < len(starts) else n
        yield s, buf[s + l:e]


def skip_scaling_list(br, size):
    last, nxt = 8, 8
    for _ in range(size):
        if nxt != 0:
            nxt = (last + br.se() + 256) % 256
        last = nxt if nxt != 0 else last


def parse_sps(rbsp):
    br = BitReader(rbsp)
    s = {}
    s["profile_idc"] = br.u(8)
    cs = br.u(8)
    s["constraint_set1"] = (cs >> 6) & 1
    s["level_idc"] = br.u(8)
    s["sps_id"] = br.ue()
    s["chroma_format_idc"] = 1
    if s["profile_idc"] in (100, 110, 122, 244, 44, 83, 86, 118, 128, 138, 139, 134, 135):
        s["chroma_format_idc"] = br.ue()
        if s["chroma_format_idc"] == 3:
            br.u(1)
        s["bit_depth_luma"] = br.ue() + 8
        s["bit_depth_chroma"] = br.ue() + 8
        br.u(1)
        if br.u(1):
            for i in range(8 if s["chroma_format_idc"] != 3 else 12):
                if br.u(1):
                    skip_scaling_list(br, 16 if i < 6 else 64)
    s["log2_max_frame_num"] = br.ue() + 4
    s["poc_type"] = br.ue()
    if s["poc_type"] == 0:
        s["log2_max_poc_lsb"] = br.ue() + 4
    elif s["poc_type"] == 1:
        br.u(1); br.se(); br.se()
        for _ in range(br.ue()):
            br.se()
    s["max_num_ref_frames"] = br.ue()
    br.u(1)
    s["width_mbs"] = br.ue() + 1
    s["height_map_units"] = br.ue() + 1
    s["frame_mbs_only"] = br.u(1)
    if not s["frame_mbs_only"]:
        br.u(1)
    br.u(1)  # direct_8x8_inference
    crop = [0, 0, 0, 0]
    if br.u(1):
        crop = [br.ue(), br.ue(), br.ue(), br.ue()]
    s["crop"] = crop
    s["width"] = s["width_mbs"] * 16 - 2 * (crop[0] + crop[1])
    s["height"] = s["height_map_units"] * 16 * (2 - s["frame_mbs_only"]) - 2 * (crop[2] + crop[3])
    s["fps"] = None
    if br.u(1):  # vui
        if br.u(1):
            if br.u(8) == 255:
                br.u(16); br.u(16)
        if br.u(1):
            br.u(1)
        if br.u(1):
            br.u(3); br.u(1)
            if br.u(1):
                br.u(8); br.u(8); br.u(8)
        if br.u(1):
            br.ue(); br.ue()
        if br.u(1):
            nu = br.u(32)
            ts = br.u(32)
            if nu:
                s["fps"] = ts / (2.0 * nu)
    return s


def parse_pps(rbsp):
    br = BitReader(rbsp)
    p = {"pps_id": br.ue(), "sps_id": br.ue()}
    p["entropy_coding_mode"] = br.u(1)
    p["bottom_field_pic_order"] = br.u(1)
    p["num_slice_groups"] = br.ue() + 1
    if p["num_slice_groups"] > 1:
        return p  # FMO: rejected anyway, stop parsing
    p["num_ref_idx_l0_default"] = br.ue() + 1
    p["num_ref_idx_l1_default"] = br.ue() + 1
    p["weighted_pred"] = br.u(1)
    p["weighted_bipred_idc"] = br.u(2)
    br.se(); br.se(); br.se()
    br.u(1)
    br.u(1)
    p["redundant_pic_cnt_present"] = br.u(1)
    return p


SLICE_NAMES = {0: "P", 1: "B", 2: "I", 3: "SP", 4: "SI"}


def rbsp_len(nal):
    n, zeros = 0, 0
    for b in nal:
        if zeros >= 2 and b == 3:
            zeros = 0
            continue
        n += 1
        zeros = zeros + 1 if b == 0 else 0
    return n


def validate(path, max_bytes=DMA_BUF_BYTES):
    buf = open(path, "rb").read()
    errs, warns = [], []
    big_slices, max_slice = 0, 0
    sps, pps = None, None
    vcl = idr = 0
    slice_types = {}
    staged = 0
    multi = 0
    for off, nal in nal_units(buf):
        if not nal:
            continue
        t = nal[0] & 0x1F
        if t in (6, 9, 12):
            continue  # stripped by the player / bench tool
        staged += len(nal) + 4
        if t == 7:
            s = parse_sps(nal[1:])
            if sps and (s["width_mbs"], s["height_map_units"]) != (sps["width_mbs"], sps["height_map_units"]):
                errs.append("resolution changes mid-stream")
            sps = s
        elif t == 8:
            pps = parse_pps(nal[1:])
        elif t in (1, 5):
            vcl += 1
            idr += t == 5
            br = BitReader(nal[1:9])
            first_mb = br.ue()
            st = br.ue() % 5
            slice_types[SLICE_NAMES.get(st, str(st))] = slice_types.get(SLICE_NAMES.get(st, str(st)), 0) + 1
            if first_mb != 0:
                multi += 1
            sl = rbsp_len(nal)
            max_slice = max(max_slice, sl)
            if sl > SLICE_BUDGET - SLICE_MARGIN:
                big_slices += 1
        elif t in (2, 3, 4):
            errs.append("data partitioning NAL (type %d) present" % t)
        elif t in (14, 15, 20):
            errs.append("SVC/MVC NAL (type %d) present" % t)
    staged += TAIL
    if sps is None:
        errs.append("no SPS")
    if pps is None:
        errs.append("no PPS")
    if sps:
        if sps["profile_idc"] != 66:
            errs.append("profile_idc=%d (need 66 Baseline)" % sps["profile_idc"])
        if sps.get("chroma_format_idc", 1) != 1:
            errs.append("chroma_format_idc=%d (need 4:2:0)" % sps["chroma_format_idc"])
        if not sps["frame_mbs_only"]:
            errs.append("interlaced (frame_mbs_only=0)")
        if (sps["width"], sps["height"]) != (1920, 1080) or (sps["width_mbs"], sps["height_map_units"]) != (120, 68):
            errs.append("size %dx%d (%dx%d MBs); decoder is fixed at 1920x1080" %
                        (sps["width"], sps["height"], sps["width_mbs"], sps["height_map_units"]))
        if sps["max_num_ref_frames"] > 1:
            errs.append("max_num_ref_frames=%d (need <=1)" % sps["max_num_ref_frames"])
        if not sps["constraint_set1"]:
            warns.append("constraint_set1_flag=0 (Baseline, not flagged Constrained Baseline)")
    if pps:
        if pps["entropy_coding_mode"]:
            errs.append("CABAC (entropy_coding_mode_flag=1)")
        if pps["num_slice_groups"] > 1:
            errs.append("FMO (num_slice_groups=%d)" % pps["num_slice_groups"])
        elif pps.get("weighted_pred"):
            errs.append("weighted prediction")
        elif pps.get("redundant_pic_cnt_present"):
            errs.append("redundant pictures")
    if multi:
        errs.append("%d slice NALs with first_mb_in_slice>0 (multi-slice hangs the decoder, F12)" % multi)
    bad = {k: v for k, v in slice_types.items() if k not in ("I", "P")}
    if bad:
        errs.append("slice types %s (only I/P)" % bad)
    if big_slices:
        errs.append("%d slice(s) larger than the decoder's %d-byte slice budget (max %d B; F18, CAVLC fault 6)"
                    % (big_slices, SLICE_BUDGET, max_slice))
    if staged > max_bytes:
        errs.append("staged size %d B > %d B DMA buffer" % (staged, max_bytes))
    fps = sps["fps"] if sps and sps.get("fps") else None
    frames = vcl  # single slice per picture -> one VCL NAL per frame
    res = {
        "file": os.path.basename(path),
        "bytes": len(buf),
        "staged_bytes": staged,
        "max_slice_bytes": max_slice,
        "frames": frames,
        "idr": idr,
        "slice_types": slice_types,
        "vui_fps": fps,
        "level_idc": sps["level_idc"] if sps else None,
        "avg_bits_per_frame": (8.0 * len(buf) / frames) if frames else None,
        "mbps_at_vui_fps": (8.0 * len(buf) / frames * fps / 1e6) if frames and fps else None,
        "pass": not errs,
        "errors": errs,
        "warnings": warns,
    }
    return res


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    as_json = "--json" in sys.argv
    max_bytes = DMA_BUF_BYTES
    for i, a in enumerate(sys.argv):
        if a == "--max-bytes" and i + 1 < len(sys.argv):
            max_bytes = int(sys.argv[i + 1])
            args = [x for x in args if x != sys.argv[i + 1]]
    if not args:
        print(__doc__)
        return 2
    ok = True
    out = []
    for p in args:
        try:
            r = validate(p, max_bytes)
        except Exception as e:  # malformed stream
            r = {"file": os.path.basename(p), "pass": False, "errors": ["parse error: %s" % e], "warnings": []}
        ok &= r["pass"]
        out.append(r)
        if not as_json:
            tag = "PASS" if r["pass"] else "FAIL"
            extra = ""
            if r.get("frames"):
                extra = " frames=%d idr=%d bytes=%d slices=%s" % (r["frames"], r["idr"], r["bytes"], r["slice_types"])
                if r.get("mbps_at_vui_fps"):
                    extra += " %.2f Mb/s@%.3gfps" % (r["mbps_at_vui_fps"], r["vui_fps"])
            print("[%s] %s%s" % (tag, r["file"], extra))
            for e in r["errors"]:
                print("    error: " + e)
            for w in r["warnings"]:
                print("    warn : " + w)
    if as_json:
        print(json.dumps(out, indent=1))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
