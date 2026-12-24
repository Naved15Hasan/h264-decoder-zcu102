#!/usr/bin/env python3
"""
bench/analysis/analyze.py -- turn board + host benchmark data into one report.

  python3 bench/analysis/analyze.py [<bench_report_*.tar.gz | bench_<ts>/ dir>]
          [--host bench/results/host] [--out bench/results/report] [--impl impl_v5_2]

Inputs (each optional; the report says what is missing):
  board  : tarball / directory written by bench/board/run_bench.sh on the ZCU102
  host   : bench/results/host/<impl>/   Vivado post-route reports (impl_metrics.tcl)
           bench/results/host/sim/sim_cycles.csv   Verilator engine cycles (sim_cycles.sh)
           bench/results/host/sw_host/host_sw.csv  ffmpeg on the host CPU
Outputs (in --out): report.md, summary.json, tables/*.csv, fig/*.png

Statistics: per stream, the timed repetitions (rep >= 1; rep 0 is the warm-up)
are summarised as mean and a 95 % Student-t confidence interval; per-frame
intervals are pooled across repetitions for percentiles.
"""
import argparse
import csv
import io
import json
import math
import os
import re
import statistics
import sys
import tarfile
from collections import defaultdict

MBS_PER_FRAME = 120 * 68           # 1080p: 8160 macroblocks (1088 coded lines)
CORE_HZ = 200e6
VSYNC_MS = 1000.0 / 60.0

# H.264 Annex A, Table A-1 (MaxMBPS in MB/s, MaxBR in kbit/s for Baseline, cpbBrVclFactor 1000)
LEVELS = [
    ("4",   245760, 20000),
    ("4.1", 245760, 50000),
    ("4.2", 522240, 50000),
    ("5",   589824, 135000),
    ("5.1", 983040, 240000),
]

# ZCU102 INA226 monitors (UG1182 / zynqmp-zcu102 device tree): (mux channel, i2c addr) -> rail
# channel 0 = PS PMBus, channel 1 = PL PMBus.  bus_mv is the nominal rail voltage, used to
# sanity-check the mapping against what the board reported.
RAILS = {
    (0, 0x40): ("VCCPSINTFP", "PS", 850),  (0, 0x41): ("VCCINTLP", "PS", 850),
    (0, 0x42): ("VCCPSAUX", "PS", 1800),   (0, 0x43): ("VCCPSPLL", "PS", 1200),
    (0, 0x44): ("MGTRAVCC", "PS", 850),    (0, 0x45): ("MGTRAVTT", "PS", 1800),
    (0, 0x46): ("VCCO_PSDDR_504", "PS-DDR", 1200), (0, 0x47): ("VCCOPS", "PS", 1800),
    (0, 0x4A): ("VCCOPS3", "PS", 1800),    (0, 0x4B): ("VCCPSDDRPLL", "PS", 1800),
    (1, 0x40): ("VCCINT", "PL", 850),      (1, 0x41): ("VCCBRAM", "PL", 850),
    (1, 0x42): ("VCCAUX", "PL", 1800),     (1, 0x43): ("VCC1V2", "PL-DDR", 1200),
    (1, 0x44): ("VCC3V3", "BOARD", 3300),  (1, 0x45): ("VADJ_FMC", "BOARD", 1800),
    (1, 0x46): ("MGTAVCC", "PL-GT", 900),  (1, 0x47): ("MGTAVTT", "PL-GT", 1200),
}
# probe order on the stock ZCU102 kernel (fallback when the i2c path is unavailable)
PROBE_ORDER = [(0, a) for a in (0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x4A, 0x4B)] + \
              [(1, a) for a in range(0x40, 0x48)]
PL_GROUPS = ("PL", "PL-DDR", "PL-GT")

# palette (reference categorical slots, light mode) + text inks
C1, C2, C3, C4, C5 = "#257de0", "#f47230", "#00b894", "#f2a600", "#6a4ce2"
INK, INK2, GRID = "#191919", "#666666", "#e6e6e6"


# ------------------------------------------------------------------ helpers --
def tcrit95(n):
    """two-sided 95 % Student-t critical value for n samples"""
    if n < 2:
        return float("nan")
    try:
        from scipy import stats
        return float(stats.t.ppf(0.975, n - 1))
    except Exception:
        table = {1: 12.71, 2: 4.30, 3: 3.18, 4: 2.78, 5: 2.57, 6: 2.45, 7: 2.36, 8: 2.31, 9: 2.26}
        return table.get(n - 1, 1.96)


def mean_ci(xs):
    xs = [x for x in xs if x is not None and not math.isnan(x)]
    if not xs:
        return None, None, 0
    m = statistics.fmean(xs)
    if len(xs) < 2:
        return m, None, len(xs)
    h = tcrit95(len(xs)) * statistics.stdev(xs) / math.sqrt(len(xs))
    return m, h, len(xs)


def pct(xs, p):
    if not xs:
        return None
    s = sorted(xs)
    k = (len(s) - 1) * p / 100.0
    f, c = math.floor(k), math.ceil(k)
    return s[f] if f == c else s[f] + (s[c] - s[f]) * (k - f)


def fnum(x, fmt="%.2f", dash="–"):
    return dash if x is None or (isinstance(x, float) and math.isnan(x)) else fmt % x


def pm(m, h, fmt="%.2f"):
    if m is None:
        return "–"
    return (fmt % m) + ("" if h is None else (" ± " + fmt % h))


def parse_kv_line(line):
    d = {}
    for tok in line.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            d[k] = v
    return d


def fl(d, k):
    try:
        return float(d[k])
    except (KeyError, ValueError):
        return None


# ------------------------------------------------------------ board loading --
class Board:
    """read-only view over a board result (tarball or directory)"""

    def __init__(self, path):
        self.files = {}
        if path is None:
            return
        if os.path.isdir(path):
            for root, _, fs in os.walk(path):
                for f in fs:
                    full = os.path.join(root, f)
                    self.files[os.path.relpath(full, path)] = full
            self._read = lambda k: open(self.files[k], "rb").read()
        else:
            tf = tarfile.open(path)
            members = {m.name: m for m in tf.getmembers() if m.isfile()}
            # strip the bench_<ts>/ top directory
            for name, m in members.items():
                self.files[name.split("/", 1)[1] if "/" in name else name] = m
            self._read = lambda k: tf.extractfile(self.files[k]).read()

    def has(self, k):
        return k in self.files

    def text(self, k):
        return self._read(k).decode("utf-8", "replace") if self.has(k) else ""

    def glob(self, prefix, suffix):
        return sorted(k for k in self.files if k.startswith(prefix) and k.endswith(suffix))


def rail_map_from_csv_header(text):
    """'# rail iio:deviceN label=.. bus=3-0040 mux_ch=0 bus_mv=850' -> {id: (name, group, ok)}"""
    out = {}
    ids = []
    for line in text.splitlines():
        if not line.startswith("# rail "):
            continue
        p = line.split()
        rid = p[2]
        kv = parse_kv_line(" ".join(p[3:]))
        ids.append((rid, kv))
    for i, (rid, kv) in enumerate(ids):
        key = None
        lab = kv.get("label", "-")
        try:
            ch = int(kv.get("mux_ch", "-1"))
            addr = int(kv.get("bus", "x-0").split("-")[1], 16)
            if ch >= 0:
                key = (ch, addr)
        except (ValueError, IndexError):
            pass
        if key is None and len(ids) == len(PROBE_ORDER):
            key = PROBE_ORDER[i]          # fallback: stock probe order (validated by voltage below)
        name, group, nom = RAILS.get(key, (rid, "UNMAPPED", None))
        bus = fl(kv, "bus_mv")
        ok = nom is None or bus is None or abs(bus - nom) <= 0.1 * nom
        if lab and lab != "-":
            name = "%s(%s)" % (name, lab)
        out[rid] = (name, group if ok else "UNVERIFIED", ok)
    return out


def load_board(b):
    res = {"present": bool(b.files)}
    if not b.files:
        return res
    res["meta"] = b.text("meta.txt")
    res["version"] = b.text("VERSION")
    res["results"] = [l.split("\t") for l in b.text("results.tsv").splitlines() if l.strip()]
    manifest = {}
    mt = b.text("manifest.csv")
    if mt:
        for r in csv.DictReader(io.StringIO(mt)):
            manifest[r["file"]] = r
    res["manifest"] = manifest
    lines = []
    for l in b.text("bench_lines.txt").splitlines():
        parts = l.split("\t")
        if len(parts) < 4:
            continue
        rec = {"test": parts[0], "stream": parts[1].split("=", 1)[1], "rep": int(parts[2].split("=", 1)[1])}
        rec["kind"] = parts[3].split()[0]
        rec.update(parse_kv_line(parts[3]))
        lines.append(rec)
    res["lines"] = lines
    # rail identification from any power CSV
    rmap = {}
    for k in b.glob("", ".power.csv"):
        rmap = rail_map_from_csv_header(b.text(k))
        if rmap:
            break
    res["rails"] = rmap
    return res


def frame_times(b, test, tag, rep):
    k = "%s/%s/r%d.frames.csv" % (test, tag, rep)
    t = b.text(k)
    if not t:
        return []
    out = []
    for r in csv.DictReader(io.StringIO(t)):
        out.append(int(r["t_ns"]) / 1e6)
    return out


def rail_power(rec, rmap):
    """per-group average mW from a BENCH line's p_<rail>= fields"""
    groups = defaultdict(float)
    rails = {}
    for k, v in rec.items():
        if k.startswith("p_") and k not in ("p_samples", "p_total_mw"):
            rid = k[2:]
            try:
                mw = float(v)
            except ValueError:
                continue
            name, group, _ = rmap.get(rid, (rid, "UNMAPPED", True))
            groups[group] += mw
            rails[name] = mw
    return dict(groups), rails


# ------------------------------------------------------------- host loading --
def load_host(host_dir, impl):
    h = {"impl": None, "sim": None, "sw": None}
    idir = os.path.join(host_dir, impl)
    if os.path.isdir(idir):
        im = {"dir": idir}
        p = os.path.join(idir, "clock_summary.csv")
        if os.path.exists(p):
            im["clocks"] = list(csv.DictReader(open(p)))
        p = os.path.join(idir, "util_cells.csv")
        if os.path.exists(p):
            im["cells"] = list(csv.DictReader(open(p)))
        p = os.path.join(idir, "util.rpt")
        if os.path.exists(p):
            t = open(p).read()
            tot = {}
            for lab, key in (("CLB LUTs", "lut"), ("CLB Registers", "ff"), ("Block RAM Tile", "bram"),
                             ("URAM", "uram"), ("DSPs", "dsp")):
                m = re.search(r"^\|\s*%s\*?\s*\|\s*([0-9.]+)\s*\|.*?\|\s*([0-9.]+)\s*\|\s*([0-9.<]+)\s*\|$" % re.escape(lab), t, re.M)
                if m:
                    tot[key] = (float(m.group(1)), float(m.group(2)), m.group(3))
            im["totals"] = tot
        p = os.path.join(idir, "power_vectorless.rpt")
        if os.path.exists(p):
            t = open(p).read()
            pw = {}
            for lab, key in (("Total On-Chip Power \\(W\\)", "total"), ("Dynamic \\(W\\)", "dynamic"),
                             ("Device Static \\(W\\)", "static"), ("Confidence Level", "confidence")):
                m = re.search(r"\|\s*%s\s*\|\s*([^|]+?)\s*\|" % lab, t)
                if m:
                    pw[key] = m.group(1)
            # hierarchical breakdown: decoder blocks
            hier = {}
            for m in re.finditer(r"^\|\s+(u_[a-z0-9_]+)\s*\|\s*([0-9.<]+)\s*\|", t, re.M):
                hier.setdefault(m.group(1), m.group(2))
            # on-chip components (Clocks, CLB Logic, Signals, BRAM, DSPs, GTH, PS8 ...)
            comp = {}
            sec = re.search(r"1\.1 On-Chip Components.*?\n(.*?)\n\n", t, re.S)
            if sec:
                for m in re.finditer(r"^\|\s*([A-Za-z0-9 /_-]+?)\s*\|\s*([0-9.<]+)\s*\|", sec.group(1), re.M):
                    if m.group(1) not in ("On-Chip",):
                        comp[m.group(1)] = m.group(2)
            pw["hier"] = hier
            pw["components"] = comp
            im["power"] = pw
        p = os.path.join(idir, "power_sweep.csv")
        if os.path.exists(p):
            im["sweep"] = list(csv.DictReader(open(p)))
        p = os.path.join(idir, "power_saif.rpt")
        if os.path.exists(p):
            t = open(p).read()
            m = re.search(r"\|\s*Total On-Chip Power \(W\)\s*\|\s*([0-9.]+)", t)
            m2 = re.search(r"\|\s*Design Nets Matched\s*\|\s*([^|]+?)\s*\|", t)
            im["saif"] = {"total": m.group(1) if m else None, "matched": m2.group(1) if m2 else None}
        p = os.path.join(idir, "design_analysis.rpt")
        if os.path.exists(p):
            t = open(p).read()
            m = re.search(r"\|\s*clk_out1_system_bd_clk_wiz_0_0\s*\|\s*5\.000ns\s*\|(.*)\|", t)
            hdr = re.search(r"\|\s*End Point Clock\s*\|\s*Requirement\s*\|(.*)\|", t)
            if m and hdr:
                levels = [x.strip() for x in hdr.group(1).split("|")]
                counts = [x.strip() for x in m.group(1).split("|")]
                im["logic_levels"] = list(zip(levels, counts))
        h["impl"] = im
    p = os.path.join(host_dir, "sim", "sim_cycles.csv")
    if os.path.exists(p):
        h["sim"] = list(csv.DictReader(open(p)))
    p = os.path.join(host_dir, "sw_host", "host_sw.csv")
    if os.path.exists(p):
        txt = open(p).read()
        cpu = re.search(r"cpu=(.*?) nproc", txt)
        rows = list(csv.DictReader(l for l in txt.splitlines() if not l.startswith("#")))
        h["sw"] = {"cpu": cpu.group(1) if cpu else "host CPU", "rows": rows}
    return h


# ----------------------------------------------------------------- analysis --
def analyse_board(b, B):
    out = {"streams": {}, "power": {}, "realtime": [], "sw": [], "soak": {}}
    if not B["present"]:
        return out
    rmap = B["rails"]
    man = B["manifest"]
    # idle baselines
    for rec in B["lines"]:
        if rec["test"] == "B02_power_baseline" and rec.get("result") == "PASS":
            g, rails = rail_power(rec, rmap)
            out["power"][rec["label"]] = {"total": fl(rec, "p_total_mw"), "groups": g, "rails": rails}
    idle = out["power"].get("idle_live")

    by = defaultdict(list)
    for rec in B["lines"]:
        if rec["test"] in ("B03_throughput", "B04_power_decode") and rec["kind"] == "BENCH" and rec["rep"] >= 1:
            by[(rec["test"], rec["stream"])].append(rec)
    for (test, stream), recs in sorted(by.items()):
        tag = stream[:-4]
        m = man.get(stream, {})
        frames_exp = int(m.get("frames") or recs[0].get("expect") or 0)
        ok = [r for r in recs if r.get("result") == "PASS"]
        fps = [fl(r, "fps_all") for r in ok]
        fss = [fl(r, "fps_ss") for r in ok]
        first = [fl(r, "first_ms") for r in ok]
        intervals, per_frame = [], []
        for r in ok:
            ft = frame_times(b, test, tag, r["rep"])
            if len(ft) > 1:
                iv = [ft[i] - ft[i - 1] for i in range(1, len(ft))]
                intervals += iv
                if not per_frame:
                    per_frame = [ft[0]] + iv
        bytes_ = int(m.get("bytes") or recs[0].get("file_bytes") or 0)
        e = {
            "test": test, "set": m.get("set", "?"), "frames": frames_exp, "bytes": bytes_,
            "reps": len(recs), "pass": len(ok),
            "fps": mean_ci(fps), "fps_ss": mean_ci(fss), "first_ms": mean_ci(first),
            "cv_pct": (100 * statistics.stdev(fps) / statistics.fmean(fps)) if len(fps) > 1 else None,
            "iv_p50": pct(intervals, 50), "iv_p95": pct(intervals, 95), "iv_p99": pct(intervals, 99),
            "iv_max": max(intervals) if intervals else None, "per_frame": per_frame,
            "bits_per_frame": 8.0 * bytes_ / frames_exp if frames_exp else None,
            "vui_fps": float(m["vui_fps"]) if m.get("vui_fps") else None,
            "content": m.get("content", ""), "purpose": m.get("purpose", ""),
            "faults": sorted({r.get("gstat") for r in recs if r.get("gstat") not in (None, "0x00")}),
            "why": sorted({r.get("why") for r in recs if r.get("why") != "complete"}),
        }
        f = e["fps"][0]
        e["mbps_mb_s"] = f * MBS_PER_FRAME if f else None
        e["bitrate_processed_mbps"] = (e["bits_per_frame"] * f / 1e6) if f and e["bits_per_frame"] else None
        e["bitrate_at_30_mbps"] = e["bits_per_frame"] * 30 / 1e6 if e["bits_per_frame"] else None
        # display-bound: steady frame period sits on the 60 Hz vsync
        e["display_bound"] = bool(e["iv_p50"] and abs(e["iv_p50"] - VSYNC_MS) / VSYNC_MS < 0.03)
        # power during decode
        pw = [fl(r, "p_total_mw") for r in ok if fl(r, "p_total_mw")]
        if pw:
            g_all = defaultdict(list)
            for r in ok:
                g, _ = rail_power(r, rmap)
                for k, v in g.items():
                    g_all[k].append(v)
            e["power_total_mw"] = mean_ci(pw)
            e["power_groups"] = {k: statistics.fmean(v) for k, v in g_all.items()}
            pl = sum(e["power_groups"].get(k, 0) for k in PL_GROUPS)
            e["power_pl_mw"] = pl
            if idle and f:
                pl_idle = sum(idle["groups"].get(k, 0) for k in PL_GROUPS)
                e["dyn_pl_mw"] = pl - pl_idle
                e["dyn_total_mw"] = e["power_total_mw"][0] - idle["total"]
                e["mj_per_frame_pl_dyn"] = e["dyn_pl_mw"] / f
                e["mj_per_frame_pl_total"] = pl / f
                e["nj_per_mb_pl_dyn"] = e["dyn_pl_mw"] / f / MBS_PER_FRAME * 1e6
        out["streams"]["%s:%s" % (test, tag)] = e

    for rec in B["lines"]:
        if rec["test"] == "B05_realtime":
            p = rec.get("PACE", "") if False else None
            raw = " ".join("%s=%s" % (k, v) for k, v in rec.items())
            m = re.search(r"target=([0-9.]+)_fps_achieved=([0-9.]+)_fps_over_(\d+)_frames.*?late_frames=(\d+)_\(max_([0-9.]+)_ms\)", raw)
            out["realtime"].append({
                "stream": rec["stream"], "fps": rec.get("fps"), "rc": rec.get("rc"),
                "unf": rec.get("unf_rises"), "lock_falls": rec.get("lock_falls"),
                "target": m.group(1) if m else None, "achieved": m.group(2) if m else None,
                "frames": m.group(3) if m else None, "late": m.group(4) if m else None,
                "max_late_ms": m.group(5) if m else None,
            })
        elif rec["test"] == "B07_sw_baseline" and rec["kind"] == "SW":
            fr, rt = fl(rec, "frames"), fl(rec, "rtime_s")
            out["sw"].append({"stream": rec["stream"], "threads": rec.get("threads"),
                              "fps": fr / rt if fr and rt else None, "p_total_mw": fl(rec, "p_total_mw")})
    soak = [r for r in B["lines"] if r["test"] == "B06_soak"]
    if soak:
        fps = [fl(r, "fps_all") for r in soak if r.get("result") == "PASS"]
        t0 = [r.get("temps_end", "") for r in soak]
        out["soak"] = {"runs": len(soak), "pass": len(fps), "fps": mean_ci(fps),
                       "fps_first": fps[0] if fps else None, "fps_last": fps[-1] if fps else None,
                       "temps_last": t0[-1] if t0 else ""}
    return out


def level_capacity(streams):
    """Highest Annex A level whose MaxMBPS the decoder sustains on every passing
    throughput stream whose bitrate (at 30 fps) is within that level's MaxBR."""
    rows = []
    th = [e for e in streams.values() if e["test"] == "B03_throughput" and e["fps"][0]]
    for name, maxmbps, maxbr in LEVELS:
        elig = [e for e in th if e["bitrate_at_30_mbps"] and e["bitrate_at_30_mbps"] * 1000 <= maxbr]
        if not elig:
            rows.append((name, maxmbps, maxbr, None, None, None))
            continue
        rate = lambda e: e["fps_ss"][0] or e["fps"][0]     # sustained = steady-state rate
        worst = min(elig, key=rate)
        need_fps = maxmbps / MBS_PER_FRAME
        rows.append((name, maxmbps, maxbr, rate(worst) * MBS_PER_FRAME, need_fps, worst))
    return rows


# ------------------------------------------------------------------ figures --
def setup_mpl():
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    plt.rcParams.update({
        "font.size": 9, "axes.edgecolor": INK2, "axes.labelcolor": INK, "xtick.color": INK2,
        "ytick.color": INK2, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.6,
        "axes.spines.top": False, "axes.spines.right": False, "figure.dpi": 130,
        "legend.frameon": False, "lines.linewidth": 2,
    })
    return plt


def fig_qp_ladder(A, H, figdir, plt):
    qp = sorted([e for k, e in A["streams"].items() if e["set"] == "qp" and e["test"] == "B03_throughput"],
                key=lambda e: e["bitrate_at_30_mbps"] or 0)
    sim = sim_engine_fps(H)
    if not qp and not sim:
        return None
    fig, ax = plt.subplots(figsize=(6.4, 3.6))
    if qp:
        x = [e["bitrate_at_30_mbps"] for e in qp]
        y = [e["fps"][0] for e in qp]
        err = [e["fps"][1] or 0 for e in qp]
        ax.errorbar(x, y, yerr=err, color=C1, marker="o", ms=5, capsize=2, label="board (system, 60 Hz display-coupled)")
    pts = []
    for name, e in sim.items():
        if name.startswith("qp") and e.get("bitrate_at_30_mbps"):
            idr = CORE_HZ / e["first_cyc"] if e.get("first_cyc") else None
            pts.append((e["bitrate_at_30_mbps"], e["fps"], idr))
    if pts:
        pts.sort()
        # markers carry the data; the thin dotted connector is only a reading aid (no data between rungs)
        ax.plot([a for a, _, _ in pts], [b for _, b, _ in pts], color=C2, marker="s", ms=6, lw=0.8, ls=":",
                label="cycle model, P-frames (steady)")
        xi = [a for a, _, c in pts if c]; yi = [c for _, _, c in pts if c]
        ax.plot(xi, yi, color=C5, marker="D", ms=5, lw=0.8, ls=":", label="cycle model, IDR picture (frame 1)")
    for f, lab in ((30, "30 fps"), (60, "60 fps")):
        ax.axhline(f, color=INK2, lw=0.8, ls="--")
        ax.text(0.01, f + 1, lab, color=INK2, fontsize=8, transform=ax.get_yaxis_transform())
    for br, lab in ((20, "L4 MaxBR"), (50, "L4.1/4.2 MaxBR")):
        ax.axvline(br, color=GRID, lw=1.2)
        ax.text(br * 1.03, 3, lab, color=INK2, fontsize=7, rotation=90, va="bottom")
    ax.set_xscale("log")
    ax.set_xlabel("stream bitrate if played at 30 fps (Mbit/s, log)")
    ax.set_ylabel("decoded frames per second")
    ax.set_title("Throughput vs bitrate - constant-QP ladder (QP 44 -> 12), 1080p", color=INK, fontsize=10, loc="left")
    ax.set_ylim(bottom=0)
    ax.legend(loc="lower left", fontsize=8, framealpha=0.95)
    p = os.path.join(figdir, "throughput_vs_bitrate.png")
    fig.tight_layout(); fig.savefig(p); plt.close(fig)
    return p


def fig_interval_cdf(A, figdir, plt):
    picks = [k for k in A["streams"] if A["streams"][k]["test"] == "B03_throughput"]
    want = ["real_odyssey_60f", "film_gop30_crf23", "qp12_hard_gop30", "stress_static_skip"]
    sel = [k for w in want for k in picks if k.endswith(":" + w)]
    if not sel:
        return None
    fig, ax = plt.subplots(figsize=(6.4, 3.4))
    for k, col in zip(sel, (C1, C2, C3, C4)):
        e = A["streams"][k]
        iv = sorted(e["per_frame"][1:])
        if not iv:
            continue
        ax.plot(iv, [(i + 1) / len(iv) for i in range(len(iv))], color=col, label=k.split(":")[1])
    ax.axvline(VSYNC_MS, color=INK2, lw=0.8, ls="--")
    ax.text(VSYNC_MS + 0.3, 0.05, "60 Hz vsync", color=INK2, fontsize=8)
    ax.axvline(1000 / 30, color=INK2, lw=0.8, ls=":")
    ax.text(1000 / 30 + 0.3, 0.05, "30 fps budget", color=INK2, fontsize=8)
    ax.set_xlabel("frame-to-frame commit interval (ms)")
    ax.set_ylabel("fraction of frames")
    ax.set_title("Per-frame decode interval distribution (rep 1)", color=INK, fontsize=10, loc="left")
    ax.legend(fontsize=8, loc="lower right")
    p = os.path.join(figdir, "interval_cdf.png")
    fig.tight_layout(); fig.savefig(p); plt.close(fig)
    return p


def fig_trace(A, figdir, plt):
    k = next((k for k in A["streams"] if k.endswith(":power_film_long")), None) or \
        next((k for k in A["streams"] if k.endswith(":real_odyssey_60f")), None)
    if not k or len(A["streams"][k]["per_frame"]) < 3:
        return None
    e = A["streams"][k]
    iv = e["per_frame"][1:]
    fig, ax = plt.subplots(figsize=(6.4, 2.8))
    ax.plot(range(2, len(iv) + 2), iv, color=C1, lw=1)
    ax.axhline(VSYNC_MS, color=INK2, lw=0.8, ls="--")
    ax.axhline(1000 / 30, color=INK2, lw=0.8, ls=":")
    ax.set_xlabel("frame number")
    ax.set_ylabel("interval (ms)")
    ax.set_title("Per-frame interval trace - %s" % k.split(":")[1], color=INK, fontsize=10, loc="left")
    p = os.path.join(figdir, "interval_trace.png")
    fig.tight_layout(); fig.savefig(p); plt.close(fig)
    return p


def fig_power(A, figdir, plt):
    states = []
    for lab, title in (("idle_live", "idle (live, no stream)"), ("tpg", "TPG only")):
        if lab in A["power"]:
            states.append((title, A["power"][lab]["groups"]))
    for k in ("B04_power_decode:power_film_long", "B03_throughput:real_odyssey_60f", "B03_throughput:qp12_hard_gop30"):
        e = A["streams"].get(k)
        if e and e.get("power_groups"):
            states.append(("decode " + k.split(":")[1], e["power_groups"]))
    if not states:
        return None
    groups = ["PL", "PL-DDR", "PL-GT", "PS", "PS-DDR", "BOARD"]
    cols = [C1, C3, C5, C2, C4, INK2]
    fig, ax = plt.subplots(figsize=(6.4, 3.2))
    y = list(range(len(states)))
    left = [0.0] * len(states)
    for g, c in zip(groups, cols):
        w = [s[1].get(g, 0) / 1000 for s in states]
        ax.barh(y, w, left=left, color=c, edgecolor="white", linewidth=2, height=0.55, label=g)
        left = [a + b for a, b in zip(left, w)]
    for yi, tot in zip(y, left):
        ax.text(tot + 0.05, yi, "%.2f W" % tot, va="center", color=INK, fontsize=8)
    ax.set_yticks(y)
    ax.set_yticklabels([s[0] for s in states])
    ax.invert_yaxis()
    ax.set_xlabel("measured power (W, INA226)")
    ax.set_title("Board power by rail group", color=INK, fontsize=10, loc="left")
    ax.legend(ncol=6, fontsize=7, loc="upper center", bbox_to_anchor=(0.5, -0.25))
    p = os.path.join(figdir, "power_by_state.png")
    fig.tight_layout(); fig.savefig(p); plt.close(fig)
    return p


def fig_area(H, figdir, plt):
    im = H.get("impl") or {}
    cells = [c for c in im.get("cells", []) if c["block"] not in ("decoder_total", "system_bd", "dbg_hub", "csc")
             and c["instance"] != "NOT_FOUND"]
    if not cells:
        return None
    cells.sort(key=lambda c: float(c["clb_lut"]), reverse=True)
    fig, axs = plt.subplots(1, 2, figsize=(7.2, 3.6), sharey=True)
    names = [c["block"] for c in cells]
    axs[0].barh(names, [float(c["clb_lut"]) / 1000 for c in cells], color=C1, height=0.6)
    axs[0].set_xlabel("CLB LUTs (thousands)")
    axs[1].barh(names, [float(c["bram_tile"]) for c in cells], color=C3, height=0.6)
    axs[1].set_xlabel("BRAM tiles (36 Kb)")
    axs[0].invert_yaxis()
    fig.suptitle("Post-route area by decoder block (xczu9eg)", x=0.02, ha="left", color=INK, fontsize=10)
    p = os.path.join(figdir, "area_by_block.png")
    fig.tight_layout(); fig.savefig(p); plt.close(fig)
    return p


def sim_engine_fps(H):
    """per stream: steady-state engine fps (frames 2..N) and bit-exactness"""
    out = {}
    if not H.get("sim"):
        return out
    by = defaultdict(list)
    for r in H["sim"]:
        by[r["stream"]].append(r)
    man = {}
    mp = os.path.join(REPO, "bench", "corpus", "streams", "manifest.csv")
    if os.path.exists(mp):
        man = {r["file"][:-4]: r for r in csv.DictReader(open(mp))}
    for s, rows in by.items():
        rows.sort(key=lambda r: int(r["frame"]))
        cyc = [int(r["frame_cyc"]) for r in rows]
        steady = cyc[1:] if len(cyc) > 1 else cyc
        m = man.get(s, {})
        bpf = 8.0 * int(m["bytes"]) / int(m["frames"]) if m.get("bytes") else None
        out[s] = {
            "frames": len(rows), "first_cyc": cyc[0] if cyc else None,
            "cyc_steady": statistics.fmean(steady) if steady else None,
            "cyc_max": max(steady) if steady else None,
            "fps": CORE_HZ / statistics.fmean(steady) if steady else None,
            "fps_worst": CORE_HZ / max(steady) if steady else None,
            "exact": sum(1 for r in rows if r["md5_match"] == "True"),
            "md5_known": sum(1 for r in rows if r["md5_match"] in ("True", "False")),
            "bitrate_at_30_mbps": bpf * 30 / 1e6 if bpf else None,
        }
    # Display-scan floor: in v5.2 a DPB slot is reused only after the display path has
    # scanned it, so light streams all commit at the same period (the scan time). Streams
    # within 0.5 % of the smallest steady period are bounded by it, not by decode work:
    # their engine capacity is only known to be >= that rate.
    steadies = [v["cyc_steady"] for v in out.values() if v["cyc_steady"] and v["frames"] > 1]
    floor = min(steadies) if steadies else None
    for v in out.values():
        v["scan_bound"] = bool(floor and v["cyc_steady"] and v["frames"] > 1 and v["cyc_steady"] <= floor * 1.005)
        v["floor_cyc"] = floor
    return out


# ------------------------------------------------------------------- report --
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def write_report(args, B, A, H, out):
    figdir = os.path.join(out, "fig")
    tabdir = os.path.join(out, "tables")
    os.makedirs(figdir, exist_ok=True)
    os.makedirs(tabdir, exist_ok=True)
    figs = {}
    try:
        plt = setup_mpl()
        figs["qp"] = fig_qp_ladder(A, H, figdir, plt)
        figs["cdf"] = fig_interval_cdf(A, figdir, plt)
        figs["trace"] = fig_trace(A, figdir, plt)
        figs["power"] = fig_power(A, figdir, plt)
        figs["area"] = fig_area(H, figdir, plt)
    except ImportError:
        print("matplotlib not available: figures skipped", file=sys.stderr)
    sim = sim_engine_fps(H)
    L = []
    w = L.append
    w("# ZCU102 H.264 decoder - benchmark report\n")
    if B["present"]:
        meta = {}
        for l in (B["meta"] + "\n" + B["version"]).splitlines():
            toks = l.split()
            # "PASS=31 FAIL=3" carries two keys on one line; "options=quick:0 reps:5" is one key
            for t in (toks if len(toks) > 1 and all("=" in t for t in toks) else [l] if "=" in l else []):
                k, v = t.split("=", 1)
                meta[k.strip()] = v.strip()
        w("- Board run: `%s` (%s), options `%s`" % (meta.get("timestamp_utc", "?"), meta.get("hostname", "?"), meta.get("options", "?")))
        w("- Bitstream sha256 `%s`, bench bundle `%s` @ `%s`" % (meta.get("bitstream_sha256", "?")[:16],
                                                                meta.get("suite", "?"), meta.get("repo_head", "?")))
        w("- Board checks: %s PASS / %s FAIL\n" % (meta.get("PASS", "?"), meta.get("FAIL", "?")))
    else:
        w("> **No board result supplied** - board sections below are empty. Run `bench/board/run_bench.sh` on the ZCU102 and pass its tarball.\n")
    w("Methodology, definitions and how to reproduce every number: [bench/README.md](../../README.md).\n")

    # ---------------- headline
    w("## 1. Headline\n")
    th = [e for e in A["streams"].values() if e["test"] == "B03_throughput" and e["fps"][0]]
    rows = []
    if th:
        real = [e for e in th if e["set"] in ("real", "gop", "rt", "derf")]
        film = [e for e in th if e["content"] == "film"]
        allf = [e["fps"][0] for e in th]
        rows.append(("System throughput, film content (min / median over clips)",
                     "%.1f / %.1f fps" % (min(e["fps"][0] for e in film), statistics.median(e["fps"][0] for e in film)) if film else "–"))
        rows.append(("System throughput, all streams (min / max)", "%.1f / %.1f fps" % (min(allf), max(allf))))
        worst = min(th, key=lambda e: e["fps"][0])
        rows.append(("Worst stream", "%s: %.1f fps at %.0f Mbit/s@30" % (
            [k for k, v in A["streams"].items() if v is worst][0].split(":")[1], worst["fps"][0], worst["bitrate_at_30_mbps"] or 0)))
        lat = [e["first_ms"][0] for e in th if e["first_ms"][0]]
        rows.append(("First-frame latency (DMA start -> frame 1 committed), median", "%.1f ms" % statistics.median(lat)))
        db = sum(1 for e in th if e["display_bound"])
        rows.append(("Streams whose steady rate sits on the 60 Hz vsync (display-bound)", "%d of %d" % (db, len(th))))
    lv = level_capacity(A["streams"])
    sustained = [r for r in lv if r[3] and r[3] >= r[1]]
    if lv and any(r[3] for r in lv):
        best = sustained[-1][0] if sustained else "below 4"
        rows.append(("Highest H.264 level sustained in real time on the corpus (Table A-1 MaxMBPS)", "Level %s (1080p, Baseline)" % best))
    pe = A["streams"].get("B04_power_decode:power_film_long")
    if pe and pe.get("dyn_pl_mw") is not None:
        rows.append(("Dynamic PL power while decoding (decode - idle, PL rails)", "%.0f mW" % pe["dyn_pl_mw"]))
        rows.append(("Energy per frame, PL dynamic / PL total", "%.2f / %.2f mJ" % (pe["mj_per_frame_pl_dyn"], pe["mj_per_frame_pl_total"])))
        rows.append(("Energy per macroblock, PL dynamic", "%.1f nJ/MB" % pe["nj_per_mb_pl_dyn"]))
    im = H.get("impl") or {}
    core = next((c for c in im.get("clocks", []) if c["clock"].startswith("clk_out1_system_bd_clk_wiz")), None)
    if core:
        rows.append(("Decoder core clock / post-route WNS / Fmax estimate",
                     "%.0f MHz / %+.3f ns / %.1f MHz" % (1000 / float(core["period_ns"]), float(core["wns_ns"]), float(core["fmax_mhz"]))))
    dec = next((c for c in im.get("cells", []) if c["block"] == "decoder_total"), None)
    if dec:
        rows.append(("Decoder area (post-route)", "%s LUT, %s FF, %s BRAM tiles, %s DSP" % (
            dec["clb_lut"], dec["clb_ff"], dec["bram_tile"], dec["dsp"])))
    if sim:
        ex = sum(v["exact"] for v in sim.values()); kn = sum(v["md5_known"] for v in sim.values())
        rows.append(("Bit-exact frames vs ffmpeg reference (Verilator, current RTL)", "%d / %d" % (ex, kn)))
    w("| Metric | Value |\n|---|---|")
    for a, bb in rows:
        w("| %s | %s |" % (a, bb))
    w("")

    # ---------------- throughput table
    if th:
        w("## 2. Throughput, latency and jitter (board, B03)\n")
        w("Per stream: %s timed repetitions after a warm-up. fps = frames / (last commit - DMA start); "
          "steady = (N-1)/(t_N - t_1). Interval percentiles pool all frames of all repetitions. "
          "**DB** = steady period on the 60 Hz vsync, so the engine is at least that fast (see section 4).\n" % (th[0]["reps"]))
        w("| stream | set | frames | Mbit/s@30 | fps (95% CI) | steady fps | CV % | first frame ms | interval p50/p95/p99/max ms | MB/s | DB | engine fps (sim) |")
        w("|---|---|---:|---:|---:|---:|---:|---:|---|---:|:-:|---:|")
        tcsv = [["stream", "set", "frames", "bytes", "mbps_at_30", "reps", "pass", "fps", "fps_ci95", "fps_ss", "cv_pct",
                 "first_ms", "iv_p50_ms", "iv_p95_ms", "iv_p99_ms", "iv_max_ms", "mb_per_s", "display_bound",
                 "engine_fps_sim", "power_total_mw", "dyn_pl_mw", "mj_per_frame_pl_dyn"]]
        for k, e in sorted(A["streams"].items(), key=lambda kv: (kv[1]["set"], kv[0])):
            if e["test"] != "B03_throughput":
                continue
            tag = k.split(":")[1]
            sf = sim.get(tag, {}).get("fps")
            w("| %s | %s | %d | %s | %s | %s | %s | %s | %s / %s / %s / %s | %s | %s | %s |" % (
                tag, e["set"], e["frames"], fnum(e["bitrate_at_30_mbps"], "%.1f"), pm(*e["fps"][:2]),
                fnum(e["fps_ss"][0]), fnum(e["cv_pct"], "%.2f"), fnum(e["first_ms"][0], "%.1f"),
                fnum(e["iv_p50"], "%.1f"), fnum(e["iv_p95"], "%.1f"), fnum(e["iv_p99"], "%.1f"), fnum(e["iv_max"], "%.1f"),
                fnum(e["mbps_mb_s"], "%.0f"), "✓" if e["display_bound"] else "", fnum(sf, "%.1f")))
            if e["pass"] != e["reps"] or e["faults"] or e["why"]:
                w("|  ↳ **%d/%d reps passed** faults=%s why=%s ||||||||||||" % (e["pass"], e["reps"], e["faults"], e["why"]))
            tcsv.append([tag, e["set"], e["frames"], e["bytes"], fnum(e["bitrate_at_30_mbps"], "%.3f", ""), e["reps"], e["pass"],
                         fnum(e["fps"][0], "%.3f", ""), fnum(e["fps"][1], "%.3f", ""), fnum(e["fps_ss"][0], "%.3f", ""),
                         fnum(e["cv_pct"], "%.3f", ""), fnum(e["first_ms"][0], "%.3f", ""), fnum(e["iv_p50"], "%.3f", ""),
                         fnum(e["iv_p95"], "%.3f", ""), fnum(e["iv_p99"], "%.3f", ""), fnum(e["iv_max"], "%.3f", ""),
                         fnum(e["mbps_mb_s"], "%.0f", ""), int(e["display_bound"]), fnum(sf, "%.3f", ""),
                         fnum((e.get("power_total_mw") or (None,))[0], "%.1f", ""), fnum(e.get("dyn_pl_mw"), "%.1f", ""),
                         fnum(e.get("mj_per_frame_pl_dyn"), "%.3f", "")])
        csv.writer(open(os.path.join(tabdir, "throughput.csv"), "w", newline="")).writerows(tcsv)
        w("")
        for key, cap in (("qp", "Throughput vs bitrate"), ("cdf", "Interval distribution"), ("trace", "Interval trace")):
            if figs.get(key):
                w("![%s](fig/%s)\n" % (cap, os.path.basename(figs[key])))

    # ---------------- level capacity
    if lv and any(r[3] for r in lv):
        w("## 3. Capacity against H.264 Annex A levels (Table A-1)\n")
        w("A level is sustained when, on every corpus stream whose bitrate (played at 30 fps) is within the level's MaxBR, "
          "the measured steady-state macroblock rate reaches the level's MaxMBPS. 1080p = 8160 MB/frame.\n")
        w("| Level | MaxMBPS (MB/s) | = 1080p fps | MaxBR (Mbit/s) | worst eligible stream | measured MB/s | verdict |")
        w("|---|---:|---:|---:|---|---:|---|")
        for name, maxmbps, maxbr, meas, need, worst in lv:
            wn = [k for k, v in A["streams"].items() if v is worst][0].split(":")[1] if worst else "–"
            verdict = "–" if meas is None else ("sustained" if meas >= maxmbps else "not sustained (%.0f%%)" % (100 * meas / maxmbps))
            w("| %s | %d | %.1f | %.0f | %s | %s | %s |" % (name, maxmbps, maxmbps / MBS_PER_FRAME, maxbr / 1000, wn, fnum(meas, "%.0f"), verdict))
        w("")

    # ---------------- engine vs system
    if sim:
        w("## 4. Decode engine capacity (cycle-accurate model) vs system throughput\n")
        w("The Verilator model runs the current RTL with an ideal AXI memory and a vsync every 50 us, so it measures the "
          "decode engine alone at %.0f MHz. On the board, DPB slot reuse waits for the 60 Hz scan-out, which caps system "
          "throughput at 60 fps, and real DDR4 (shared with display reads) adds latency the model doesn't have.\n" % (CORE_HZ / 1e6))
        fl_ = next((v["floor_cyc"] for v in sim.values() if v.get("floor_cyc")), None)
        if fl_:
            w("**Display-scan floor.** The smallest steady period across streams is %.0f cycles (%.2f ms, %.2f fps at %.0f MHz). "
              "Streams that sit on it (marked ≥) are limited by the slot hand-off to the display path, not by decoding, so "
              "their engine capacity is only bounded from below. Only streams above the floor measure the engine itself.\n"
              % (fl_, fl_ / CORE_HZ * 1e3, CORE_HZ / fl_, CORE_HZ / 1e6))
        w("**Coverage.** The model decodes only the first frames of each stream (column *sim frames*); the board decodes the "
          "whole clip. *board fps, same frames* is the board's steady rate over exactly the simulated frames (2..N), so it is "
          "the like-for-like comparison; *board fps, whole clip* also includes later, possibly denser content.\n")
        w("| stream | sim frames | frame-1 cycles | steady cycles/frame | engine fps @200 MHz (mean / worst) | bit-exact | board fps, same frames | board fps, whole clip |")
        w("|---|---:|---:|---:|---:|---:|---:|---:|")
        scsv = [["stream", "frames", "first_cyc", "cyc_steady", "cyc_max", "fps", "fps_worst", "exact", "md5_known"]]
        for s, v in sorted(sim.items()):
            be = A["streams"].get("B03_throughput:" + s, {})
            bf = be.get("fps", (None,))[0]
            pf = be.get("per_frame") or []
            n = v["frames"]
            bsame = (1000.0 * (n - 1) / sum(pf[1:n])) if n > 1 and len(pf) >= n and sum(pf[1:n]) > 0 else None
            ge = "≥ " if v.get("scan_bound") else ""
            w("| %s | %d | %s | %s | %s%s / %s%s | %d/%d | %s | %s |" % (s, v["frames"], fnum(v["first_cyc"], "%.0f"),
              fnum(v["cyc_steady"], "%.0f"), ge, fnum(v["fps"], "%.1f"), ge, fnum(v["fps_worst"], "%.1f"), v["exact"], v["md5_known"],
              fnum(bsame, "%.1f"), fnum(bf, "%.1f")))
            scsv.append([s, v["frames"], v["first_cyc"], fnum(v["cyc_steady"], "%.0f", ""), v["cyc_max"],
                         fnum(v["fps"], "%.3f", ""), fnum(v["fps_worst"], "%.3f", ""), v["exact"], v["md5_known"]])
        csv.writer(open(os.path.join(tabdir, "engine_sim.csv"), "w", newline="")).writerows(scsv)
        w("")

    # ---------------- real time
    if A["realtime"]:
        w("## 5. Paced real-time playback (B05)\n")
        w("Stock `h264_player_hw` pacing from the SPS VUI; `rca_probe` counts v_axi4s_vid_out underflows and lock losses.\n")
        w("| stream | target fps | achieved fps | frames | late frames | max late ms | vid_out underflows | lock losses | rc |")
        w("|---|---:|---:|---:|---:|---:|---:|---:|---:|")
        for r in A["realtime"]:
            w("| %s | %s | %s | %s | %s | %s | %s | %s | %s |" % (r["stream"], r["target"] or r["fps"], r["achieved"] or "–",
              r["frames"] or "–", r["late"] or "–", r["max_late_ms"] or "–", r["unf"], r["lock_falls"], r["rc"]))
        w("")

    # ---------------- power
    if A["power"] or any(e.get("power_groups") for e in A["streams"].values()):
        w("## 6. Power and energy (measured, INA226)\n")
        w("Rails are identified by PMBus mux channel and I2C address (UG1182), cross-checked against the reported bus voltage. "
          "PL = VCCINT+VCCBRAM+VCCAUX, PL-DDR = VCC1V2 (PL DDR4), PL-GT = MGTAVCC+MGTAVTT (HDMI transceivers). "
          "Dynamic decode power = decode window average minus the idle-live baseline (same bitstream, HDMI running, no stream).\n")
        if figs.get("power"):
            w("![power](fig/%s)\n" % os.path.basename(figs["power"]))
        unv = [v for v in B["rails"].values() if not v[2]]
        if unv:
            w("> **%d rails failed the voltage cross-check** (grouped as UNVERIFIED): %s\n" % (len(unv), ", ".join(v[0] for v in unv)))
        w("| state / stream | total mW | PL mW | PL-DDR mW | PL-GT mW | PS mW | dyn PL mW | fps | mJ/frame (PL dyn) | nJ/MB (PL dyn) |")
        w("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
        for lab, p in A["power"].items():
            g = p["groups"]
            w("| %s | %.0f | %.0f | %.0f | %.0f | %.0f | | | | |" % (lab, p["total"] or 0, g.get("PL", 0), g.get("PL-DDR", 0), g.get("PL-GT", 0),
              g.get("PS", 0) + g.get("PS-DDR", 0)))
        for k, e in sorted(A["streams"].items()):
            if not e.get("power_groups"):
                continue
            g = e["power_groups"]
            w("| %s | %.0f | %.0f | %.0f | %.0f | %.0f | %s | %.1f | %s | %s |" % (k.split(":")[1] + (" (B04)" if e["test"].startswith("B04") else ""),
              e["power_total_mw"][0], g.get("PL", 0), g.get("PL-DDR", 0), g.get("PL-GT", 0), g.get("PS", 0) + g.get("PS-DDR", 0),
              fnum(e.get("dyn_pl_mw"), "%.0f"), e["fps"][0] or 0, fnum(e.get("mj_per_frame_pl_dyn"), "%.2f"), fnum(e.get("nj_per_mb_pl_dyn"), "%.1f")))
        w("")
        if B["rails"]:
            w("<details><summary>Rail map used</summary>\n\n| iio device | rail | group | voltage check |\n|---|---|---|---|")
            for rid, (n, g, ok) in sorted(B["rails"].items(), key=lambda kv: int(re.sub(r"\D", "", kv[0]) or 0)):
                w("| %s | %s | %s | %s |" % (rid, n, g, "ok" if ok else "MISMATCH"))
            w("\n</details>\n")

    # ---------------- comparison
    sw_host = H.get("sw")
    if A["sw"] or sw_host or th:
        w("## 7. Comparison with software decoding\n")
        w("Same streams, libavcodec (ffmpeg) to a null sink. The hardware number is the board system throughput (B03).\n")
        w("| stream | PL decoder fps | A53 1 thread | A53 4 threads | host 1 thread | host all threads | A53 4T power mW |")
        w("|---|---:|---:|---:|---:|---:|---:|")
        streams = sorted({r["stream"] for r in A["sw"]} | ({r["stream"] for r in sw_host["rows"]} if sw_host else set()))
        # drop host rows for streams no longer in the corpus (stale host_sw.csv) and envelope probes
        man = B["manifest"] if B["present"] and B["manifest"] else {}
        if man:
            streams = [s for s in streams if s in man and man[s].get("set") != "probe"]
        for s in streams:
            hw = A["streams"].get("B03_throughput:" + s[:-4], {}).get("fps", (None,))[0]
            a1 = next((r for r in A["sw"] if r["stream"] == s and r["threads"] == "1"), {})
            a4 = next((r for r in A["sw"] if r["stream"] == s and r["threads"] == "4"), {})
            h1 = h4 = None
            if sw_host:
                v1 = [float(r["fps"]) for r in sw_host["rows"] if r["stream"] == s and r["threads"] == "1"]
                vn = [float(r["fps"]) for r in sw_host["rows"] if r["stream"] == s and r["threads"] != "1"]
                h1 = statistics.median(v1) if v1 else None
                h4 = statistics.median(vn) if vn else None
            w("| %s | %s | %s | %s | %s | %s | %s |" % (s[:-4], fnum(hw, "%.1f"), fnum(a1.get("fps"), "%.1f"), fnum(a4.get("fps"), "%.1f"),
              fnum(h1, "%.0f"), fnum(h4, "%.0f"), fnum(a4.get("p_total_mw"), "%.0f")))
        if sw_host:
            w("\nHost CPU: %s.\n" % sw_host["cpu"])
        w("")

    # ---------------- implementation
    if im:
        w("## 8. Implementation: timing, area, estimated power (Vivado 2024.1, post-route)\n")
        w("Source: `%s` produced by `bench/host/impl_metrics.tcl` from the routed checkpoint of the deployed bitstream.\n" %
          os.path.relpath(im["dir"], REPO))
        if im.get("clocks"):
            w("| clock | period ns | WNS ns | TNS ns | WHS ns | failing ep | Fmax est. MHz |\n|---|---:|---:|---:|---:|---:|---:|")
            names = {"clk_out1_system_bd_clk_wiz_0_0": "decoder core (clk_wiz out1)", "vid_phy_controller_0_txoutclk": "HDMI tx video",
                     "mmcm_clkout0": "MIG DDR4 ui", "clk_pl_0": "PS pl_clk0 (AXI-lite)"}
            for c in im["clocks"]:
                if c["clock"] in names:
                    w("| %s | %s | %s | %s | %s | %s | %s |" % (names[c["clock"]], c["period_ns"], c["wns_ns"], c["tns_ns"], c["whs_ns"],
                      c["failing_setup_ep"], c["fmax_mhz"]))
            w("\nFmax estimate = 1 / (period - WNS) of the worst path; it is the clock the current placement would close at, not a re-implementation result.\n")
        if im.get("logic_levels"):
            w("Logic-level distribution of the 5000 worst core-clock paths: " +
              ", ".join("%s lvl: %s" % (a, b) for a, b in im["logic_levels"] if b and b != "0") + "\n")
        tot = im.get("totals", {})
        if tot:
            w("| resource | used | available | util % |\n|---|---:|---:|---:|")
            for k, lab in (("lut", "CLB LUT"), ("ff", "CLB FF"), ("bram", "BRAM tile"), ("uram", "URAM"), ("dsp", "DSP48E2")):
                if k in tot:
                    w("| %s | %.0f | %.0f | %s |" % (lab, tot[k][0], tot[k][1], tot[k][2]))
            w("")
        if im.get("cells"):
            w("| block | CLB LUT | LUT as mem | FF | BRAM tile | DSP | CARRY8 |\n|---|---:|---:|---:|---:|---:|---:|")
            for c in im["cells"]:
                if c["instance"] != "NOT_FOUND":
                    w("| %s | %s | %s | %s | %s | %s | %s |" % (c["block"], c["clb_lut"], c["lut_mem"], c["clb_ff"], c["bram_tile"], c["dsp"], c["carry8"]))
            w("")
            if figs.get("area"):
                w("![area](fig/%s)\n" % os.path.basename(figs["area"]))
        pw = im.get("power")
        if pw:
            w("**Estimated on-chip power (vectorless, Vivado defaults):** total %s W, dynamic %s W, device static %s W, confidence %s. "
              % (pw.get("total"), pw.get("dynamic"), pw.get("static"), pw.get("confidence")))
            if im.get("sweep"):
                w("Sweeping the default toggle rate 5-30 %% moves the total only between %s and %s W, i.e. the estimate is dominated by "
                  "fixed blocks (PS8, GTH, MMCMs, MIG), not decoder activity." % (min(r["total_w"] for r in im["sweep"]), max(r["total_w"] for r in im["sweep"])))
            if im.get("saif"):
                w(" SAIF-annotated estimate: %s W (%s nets matched)." % (im["saif"]["total"], im["saif"]["matched"]))
            w(" Use the INA226 measurement in section 6 as the reference; the estimate includes the PS, which the PL rail groups exclude.\n")
            if pw.get("components"):
                w("| on-chip component | W |\n|---|---:|")
                for k, v in pw["components"].items():
                    w("| %s | %s |" % (k, v))
                w("")

    # ---------------- checks
    if B["present"]:
        fails = [r for r in B["results"] if len(r) > 1 and r[1] == "FAIL"]
        w("## 9. Board checks\n")
        w("%d checks recorded, %d FAIL.\n" % (len(B["results"]), len(fails)))
        if fails:
            w("| test | check | detail |\n|---|---|---|")
            for r in fails:
                w("| %s | %s | %s |" % (r[0], r[2], r[3] if len(r) > 3 else ""))
            w("")
        if A["soak"]:
            s = A["soak"]
            w("Soak: %d runs, %d passed, fps %s (first %s, last %s), temps at end %s.\n" % (
                s["runs"], s["pass"], pm(*s["fps"][:2]), fnum(s["fps_first"]), fnum(s["fps_last"]), s["temps_last"]))
        probes = [r for r in B["results"] if r and r[0] == "B09_envelope_probes"]
        if probes:
            w("### Envelope probes (B09, opt-in)\n")
            w("Legal Baseline streams outside the decoder's envelope. The expected outcome is a flagged CAVLC fault "
              "(the decoder stops rather than producing wrong pixels) followed by a clean recovery on the sanity clip.\n")
            w("| check | result | detail |\n|---|---|---|")
            for r in probes:
                w("| %s | %s | %s |" % (r[2] if len(r) > 2 else "", r[1] if len(r) > 1 else "", r[3] if len(r) > 3 else ""))
            w("")

    open(os.path.join(out, "report.md"), "w").write("\n".join(L) + "\n")

    def clean(o):
        if isinstance(o, dict):
            return {str(k): clean(v) for k, v in o.items() if k != "per_frame"}
        if isinstance(o, (list, tuple)):
            return [clean(v) for v in o]
        if isinstance(o, float) and math.isnan(o):
            return None
        return o
    summ = {"board": clean(A), "levels": clean([(r[0], r[1], r[2], r[3], r[4]) for r in lv]),
            "engine_sim": clean(sim), "impl": clean({k: v for k, v in (im or {}).items() if k != "dir"})}
    json.dump(summ, open(os.path.join(out, "summary.json"), "w"), indent=1, default=str)
    return os.path.join(out, "report.md")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("board", nargs="?", help="bench_report_*.tar.gz or bench_<ts> directory")
    ap.add_argument("--host", default=os.path.join(REPO, "bench", "results", "host"))
    ap.add_argument("--impl", default="impl_v5_2")
    ap.add_argument("--out", default=os.path.join(REPO, "bench", "results", "report"))
    a = ap.parse_args()
    b = Board(a.board)
    B = load_board(b)
    A = analyse_board(b, B)
    H = load_host(a.host, a.impl)
    p = write_report(a, B, A, H, a.out)
    print("report: %s" % p)


if __name__ == "__main__":
    main()
