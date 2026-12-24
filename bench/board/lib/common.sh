#!/usr/bin/env bash
# Shared helpers for the ZCU102 H.264 benchmark suite. Sourced by run_bench.sh.
# shellcheck disable=SC2034

# results.tsv: test<TAB>status<TAB>check<TAB>detail   (PASS FAIL WARN INFO SKIP)
rec() {
    local t="$1" s="$2" k="$3"; shift 3
    printf '%s\t%s\t%s\t%s\n' "$t" "$s" "$k" "$*" >> "${OUT}/results.tsv"
    local col=""
    case "$s" in PASS) col="\033[32m";; FAIL) col="\033[31m";; WARN) col="\033[33m";; esac
    printf "  ${col}%-4s\033[0m %-40s %s\n" "$s" "$k" "$*"
}
log() { printf '[%s] %s\n' "$(date +%H:%M:%S)" "$*" | tee -a "${OUT}/run.log"; }
hdr() { printf '\n\033[1m==== %s ====\033[0m\n' "$*"; printf '\n==== %s ====\n' "$*" >> "${OUT}/run.log"; }
cap() { local f="$1"; shift; { echo "\$ $*"; "$@"; echo "[rc=$?]"; } > "$f" 2>&1 || true; }

# value of key k in a "BENCH k=v k=v" line
bkv() { tr ' ' '\n' <<<"$1" | sed -n "s/^$2=//p" | head -n1; }

# manifest helpers (bench streams/manifest.csv: file,set,frames,...)
m_frames() { awk -F, -v f="$1" 'NR>1 && $1==f {print $3}' "${STREAMS}/manifest.csv"; }
m_set()    { awk -F, -v f="$1" 'NR>1 && $1==f {print $2}' "${STREAMS}/manifest.csv"; }
m_list()   { # m_list <set> [<set>...] -> file names in manifest order
    local sets=" $* "
    awk -F, -v s="${sets}" 'NR>1 && index(s, " "$2" ") {print $1}' "${STREAMS}/manifest.csv"
}

probe() { "${PROBE}" "$@"; }
dmesg_mark() { dmesg 2>/dev/null | wc -l; }

# ---- PL / HDMI state -----------------------------------------------------------
pl_magic() { probe dump 2>/dev/null | sed -n 's/^diag.magic=//p'; }

# The decoder needs a running VTC: DPB slot recycling follows the vsync tokens, so
# without HDMI timing the decoder stops after the first frames. First bring-up after a
# PL reprogram is known to fail (CPLL), hence the retries.
ensure_hdmi_live() { # ensure_hdmi_live <logfile>
    local lf="$1" a hz
    for a in 1 2 3; do
        "${BRINGUP}" --mode live >> "$lf" 2>&1 || true
        sleep 1
        hz=$(probe vtc-rate 1000 2>/dev/null | grep '\.hz=' | sed 's/.*=//' | sort -g | awk '$1>50 && $1<70' | tail -n1)
        if [ -n "${hz}" ]; then
            echo "attempt=${a} vtc_hz=${hz}" >> "$lf"
            VTC_HZ="${hz}"
            return 0
        fi
        echo "attempt=${a} no ~60 Hz VTC interrupt yet" >> "$lf"
        sleep 1
    done
    return 1
}

# ---- CPU frequency policy --------------------------------------------------------
# Pin every core to its max frequency for the run; restore on exit.
GOV_SAVE=""
set_performance() {
    local g
    for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
        [ -w "$g" ] || continue
        GOV_SAVE="${GOV_SAVE}${g}=$(cat "$g") "
        echo performance > "$g" 2>/dev/null || true
    done
}
restore_governor() {
    local kv
    for kv in ${GOV_SAVE}; do echo "${kv#*=}" > "${kv%%=*}" 2>/dev/null || true; done
}

# ---- one benchmark decode --------------------------------------------------------
# bench_decode <test> <tag> <stream> <rep> [extra h264_bench args]
# appends the BENCH line (prefixed with test/stream/rep) to ${OUT}/bench_lines.txt
bench_decode() {
    local t="$1" tag="$2" st="$3" rep="$4"; shift 4
    local d="${OUT}/${t}/${tag}"
    mkdir -p "$d"
    local base exp; base=$(basename "$st"); exp=$(m_frames "$base")
    local to=$(( ${exp:-300} / 10 + 30 ))
    local line rc
    line=$(timeout $(( to + 20 )) "${BENCH}" decode -i "$st" -n "${exp:-0}" --label "${tag}" \
             --frames-csv "$d/r${rep}.frames.csv" --timeout-s "${to}" "$@" 2> "$d/r${rep}.stderr")
    rc=$?
    [ -n "${line}" ] || line="BENCH label=${tag} result=FAIL why=no_output rc=${rc}"
    printf '%s\tstream=%s\trep=%s\t%s\n' "$t" "${base}" "${rep}" "${line}" >> "${OUT}/bench_lines.txt"
    LAST_BENCH="${line}"
    return ${rc}
}
