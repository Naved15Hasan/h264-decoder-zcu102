#!/usr/bin/env bash
# Benchmark cases B00..B09 for run_bench.sh. Each writes into ${OUT}/<test>/ and
# records PASS/FAIL/INFO rows; raw numbers go to ${OUT}/bench_lines.txt and CSVs.
# Statistics are computed on the host (bench/analysis/analyze.py), not here.

# ---------------------------------------------------------------------------
B00_environment() {
    local t=B00_environment d="${OUT}/B00_environment"; mkdir -p "$d"
    cap "$d/uname.txt" uname -a
    cap "$d/cmdline.txt" cat /proc/cmdline
    cap "$d/os.txt" cat /etc/os-release
    cap "$d/cpufreq.txt" sh -c 'for c in /sys/devices/system/cpu/cpu*/cpufreq; do echo "$c $(cat $c/scaling_governor) cur=$(cat $c/scaling_cur_freq) max=$(cat $c/scaling_max_freq)"; done'
    cap "$d/meminfo.txt" head -n 5 /proc/meminfo
    cap "$d/fpga_manager.txt" sh -c 'cat /sys/class/fpga_manager/fpga0/state; ls /sys/kernel/config/device-tree/overlays 2>/dev/null'
    cap "$d/rails.txt" "${BENCH}" rails
    cap "$d/kit_sha256.txt" sh -c "cd '${KIT}' && sha256sum bin/* firmware/*.bit.bin"
    probe dump > "$d/regs.txt" 2>&1
    cp "${STREAMS}/manifest.csv" "${OUT}/manifest.csv" 2>/dev/null || true
    cp "${SUITE}/VERSION" "${OUT}/VERSION" 2>/dev/null || true
    local bs; bs=$(sha256sum "${KIT}/firmware/h264_system_top.bit.bin" 2>/dev/null | cut -c1-16)
    rec $t INFO bitstream "h264_system_top.bit.bin sha256=${bs}..."
    rec $t INFO kernel "$(uname -r)"
    rec $t INFO governor "$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null || echo n/a) (performance requested)"
    local nr; nr=$(grep -c '^RAIL ' "$d/rails.txt")
    [ "${nr}" -ge 18 ] && rec $t PASS ina226_rails "${nr} INA226 channels found" \
        || rec $t WARN ina226_rails "${nr} INA226 channels (expected 18 on ZCU102; power numbers will be partial)"
    rec $t INFO ams "$(grep '^AMS' "$d/rails.txt" | cut -c1-200)"
}

# ---------------------------------------------------------------------------
B01_sanity() {
    local t=B01_sanity d="${OUT}/B01_sanity"; mkdir -p "$d"
    if ! ensure_hdmi_live "$d/bringup.log"; then
        rec $t FAIL hdmi_live "no 60 Hz VTC after 3 bring-up attempts (see bringup.log); the decoder needs vsync"
        return 1
    fi
    rec $t PASS hdmi_live "VTC ${VTC_HZ} Hz"
    local s="${STREAMS}/real_odyssey_15f.264"
    bench_decode $t sanity "$s" 1
    local r; r=$(bkv "${LAST_BENCH}" result)
    if [ "$r" = "PASS" ]; then
        rec $t PASS decode "15/15 frames, $(bkv "${LAST_BENCH}" fps_all) fps, gstat=$(bkv "${LAST_BENCH}" gstat)"
    else
        rec $t FAIL decode "$(bkv "${LAST_BENCH}" frames)/15 frames why=$(bkv "${LAST_BENCH}" why) gstat=$(bkv "${LAST_BENCH}" gstat)"
        return 1
    fi
}

# ---------------------------------------------------------------------------
# Power baselines: decoder idle on the live source (last frame repeated by the display
# path), then the internal TPG (decoder bypassed). Dynamic decode power = decode - idle.
B02_power_baseline() {
    local t=B02_power_baseline d="${OUT}/B02_power_baseline"; mkdir -p "$d"
    local secs=$(( QUICK ? 5 : 10 ))
    sleep 2
    local l
    l=$("${BENCH}" power -d "${secs}" --power-hz 20 --power-csv "$d/idle_live.power.csv" --label idle_live)
    printf '%s\tstream=-\trep=1\t%s\n' "$t" "$l" >> "${OUT}/bench_lines.txt"
    rec $t INFO idle_live "total=$(bkv "$l" p_total_mw) mW over ${secs}s"
    probe src tpg 0 > /dev/null 2>&1; sleep 2
    l=$("${BENCH}" power -d "${secs}" --power-hz 20 --power-csv "$d/tpg.power.csv" --label tpg)
    printf '%s\tstream=-\trep=1\t%s\n' "$t" "$l" >> "${OUT}/bench_lines.txt"
    rec $t INFO tpg "total=$(bkv "$l" p_total_mw) mW over ${secs}s"
    probe src live > /dev/null 2>&1; sleep 1
}

# ---------------------------------------------------------------------------
# Throughput / latency matrix: every stream, 1 warm-up + REPS timed repetitions.
B03_throughput() {
    local t=B03_throughput
    local sets="qp gop stress real derf rt power"
    [ "${QUICK}" = 1 ] && sets="qp stress real"
    local list; list=$(m_list ${sets})
    local n; n=$(echo "${list}" | grep -c . || true)
    log "B03: ${n} streams x (1 warm-up + ${REPS} reps)"
    local s base tag k nok rr
    for base in ${list}; do
        s="${STREAMS}/${base}"
        tag="${base%.264}"
        [ "${QUICK}" = 1 ] && [ "$(m_set "${base}")" = "qp" ] && case "${tag}" in qp12*|qp20*|qp28*|qp36*|qp44*) ;; *) continue;; esac
        bench_decode $t "${tag}" "$s" 0 --power --power-hz 50 > /dev/null 2>&1 || true   # warm-up (kept, flagged rep=0)
        nok=0
        for k in $(seq 1 "${REPS}"); do
            sleep 0.5
            if bench_decode $t "${tag}" "$s" "$k" --power --power-hz 50 --power-csv "${OUT}/${t}/${tag}/r${k}.power.csv"; then
                nok=$(( nok + 1 ))
            fi
            rr="${LAST_BENCH}"
            if [ "$(bkv "$rr" why)" = "stalled" ] || [ "$(bkv "$rr" why)" = "timeout" ]; then
                rec $t FAIL "${tag}.hang" "rep ${k}: $(bkv "$rr" frames)/$(bkv "$rr" expect) frames, why=$(bkv "$rr" why); stopping this stream"
                break
            fi
        done
        if [ "${nok}" = "${REPS}" ]; then
            rec $t PASS "${tag}" "${REPS}/${REPS} reps, last: $(bkv "$rr" fps_all) fps, first frame $(bkv "$rr" first_ms) ms, worst gap $(bkv "$rr" max_gap_ms) ms"
        else
            rec $t FAIL "${tag}" "${nok}/${REPS} reps passed (last: why=$(bkv "$rr" why) frames=$(bkv "$rr" frames)/$(bkv "$rr" expect) gstat=$(bkv "$rr" gstat))"
        fi
    done
}

# ---------------------------------------------------------------------------
# Steady-state power on the long clip: 3 reps at 50 Hz sampling.
B04_power_decode() {
    local t=B04_power_decode
    local s="${STREAMS}/power_film_long.264"
    [ -f "$s" ] || { rec $t SKIP power_film_long "stream missing"; return; }
    local k
    for k in 1 2 3; do
        sleep 2
        bench_decode $t power_film_long "$s" "$k" --power --power-hz 50 --power-max-samples 6000 \
            --power-csv "${OUT}/${t}/power_film_long/r${k}.power.csv" || true
        rec $t INFO "power_film_long.r${k}" "$(bkv "${LAST_BENCH}" result) $(bkv "${LAST_BENCH}" fps_all) fps, total=$(bkv "${LAST_BENCH}" p_total_mw) mW"
    done
}

# ---------------------------------------------------------------------------
# Real-time playback: the stock player paces frames from the SPS VUI; the RCA probe
# counts vid_out underflows / lock losses meanwhile (events to /dev/null: the GPIO link
# bit toggles every line and an on-disk event log grows by GB/min).
B05_realtime() {
    local t=B05_realtime d="${OUT}/B05_realtime"; mkdir -p "$d"
    local fps s exp to prc
    for fps in 24 30 60; do
        s="${STREAMS}/rt_film_${fps}fps.264"
        [ -f "$s" ] || { rec $t SKIP "rt_${fps}" "stream missing"; continue; }
        exp=$(m_frames "$(basename "$s")")
        to=$(( exp / fps + 30 ))
        probe clear > /dev/null 2>&1
        timeout "${to}" "${PLAYER}" -u "${UDMABUF}" -i "$s" --strict-diag > "$d/rt_${fps}.player.log" 2>&1 < /dev/null &
        local ppid=$!
        probe sample -d $(( (to + 5) * 1000 )) -p "${ppid}" -t 1000 -o /dev/null -s "$d/rt_${fps}.summary" > /dev/null 2>&1
        wait "${ppid}"; prc=$?
        local pace; pace=$(grep '^\[PACE\] target=' "$d/rt_${fps}.player.log" | tail -n1)
        local unf lck; unf=$(sed -n 's/^gpio2.vidout_unf.rises=//p' "$d/rt_${fps}.summary")
        lck=$(sed -n 's/^gpio2.vidout_locked.falls=//p' "$d/rt_${fps}.summary")
        printf '%s\tstream=%s\trep=1\tPACE fps=%s rc=%s unf_rises=%s lock_falls=%s %s\n' "$t" "$(basename "$s")" "${fps}" "${prc}" \
            "${unf:-?}" "${lck:-?}" "$(echo "${pace}" | tr ' ' '_')" >> "${OUT}/bench_lines.txt"
        local late; late=$(sed -n 's/.*late frames=\([0-9]*\).*/\1/p' <<<"${pace}")
        if [ "${prc}" = 0 ] && [ "${late:-1}" = 0 ] && [ "${unf:-1}" = 0 ]; then
            rec $t PASS "rt_${fps}fps" "${pace#\[PACE\] } unf=0 lock_losses=${lck:-?}"
        else
            rec $t FAIL "rt_${fps}fps" "rc=${prc} ${pace#\[PACE\] } unf=${unf:-?} lock_losses=${lck:-?}"
        fi
    done
}

# ---------------------------------------------------------------------------
# Soak: back-to-back decodes of the long clip for SOAK_MIN minutes. Throughput drift,
# temperature and fault-free operation over time (summaries only, no CSVs).
B06_soak() {
    local t=B06_soak
    local s="${STREAMS}/power_film_long.264"
    [ -f "$s" ] || s="${STREAMS}/real_odyssey_60f.264"
    local end=$(( $(date +%s) + SOAK_MIN * 60 )) k=0 bad=0
    while [ "$(date +%s)" -lt "${end}" ]; do
        k=$(( k + 1 ))
        bench_decode $t soak "$s" "$k" --power --power-hz 10 > /dev/null 2>&1 || bad=$(( bad + 1 ))
        rm -f "${OUT}/${t}/soak/r${k}.frames.csv"   # keep the SD card write volume small
        [ "$(bkv "${LAST_BENCH}" why)" = "stalled" ] && { rec $t FAIL soak_hang "run ${k} stalled"; break; }
    done
    [ "${bad}" = 0 ] && rec $t PASS soak "${k} runs in ${SOAK_MIN} min, 0 failures" \
        || rec $t FAIL soak "${bad}/${k} runs failed"
}

# ---------------------------------------------------------------------------
# Software baseline on the same SoC: ffmpeg/libavcodec on the Cortex-A53 cluster.
B07_sw_baseline() {
    local t=B07_sw_baseline d="${OUT}/B07_sw_baseline"; mkdir -p "$d"
    if ! command -v ffmpeg > /dev/null 2>&1; then
        rec $t SKIP ffmpeg "ffmpeg not installed on the board (apt install ffmpeg) - A53 software baseline skipped"
        return
    fi
    ffmpeg -hide_banner -version | head -n1 > "$d/ffmpeg_version.txt"
    local base s th pl l frames rtime
    for base in real_odyssey_60f.264 film_gop30_crf23.264 qp28_hard_gop30.264 qp12_hard_gop30.264 stress_p8x8_qpel_qp20.264; do
        s="${STREAMS}/${base}"; [ -f "$s" ] || continue
        for th in 1 4; do
            "${BENCH}" power -d 120 --power-hz 10 --label "sw_${base%.264}_t${th}" > "$d/${base%.264}_t${th}.power" 2>/dev/null &
            pl=$!
            sleep 1
            ffmpeg -hide_banner -nostdin -benchmark -threads "${th}" -i "$s" -f null - > "$d/${base%.264}_t${th}.log" 2>&1
            kill -TERM "${pl}" 2>/dev/null; wait "${pl}" 2>/dev/null
            frames=$(grep -o 'frame= *[0-9]*' "$d/${base%.264}_t${th}.log" | tail -n1 | tr -dc 0-9)
            rtime=$(grep -o 'rtime=[0-9.]*' "$d/${base%.264}_t${th}.log" | tail -n1 | cut -d= -f2)
            l=$(cat "$d/${base%.264}_t${th}.power")
            printf '%s\tstream=%s\trep=1\tSW threads=%s frames=%s rtime_s=%s %s\n' "$t" "${base}" "${th}" "${frames:-0}" "${rtime:-0}" "${l#BENCH }" >> "${OUT}/bench_lines.txt"
            rec $t INFO "${base%.264}.t${th}" "frames=${frames:-?} rtime=${rtime:-?}s -> $(awk -v f="${frames:-0}" -v r="${rtime:-0}" 'BEGIN{ if (r>0) printf "%.2f fps", f/r; else print "n/a"}')"
        done
    done
}

# ---------------------------------------------------------------------------
B08_final() {
    local t=B08_final d="${OUT}/B08_final"; mkdir -p "$d"
    dmesg 2>/dev/null | tail -n "+$(( DMESG_START + 1 ))" > "$d/dmesg_during_run.txt" || true
    local n; n=$(grep -ciE 'SError|Internal error|Oops|BUG:|axi.*(err|timeout)|xilinx_dma.*err|Unhandled fault|hung_task|EDAC|ECC' "$d/dmesg_during_run.txt" || true)
    [ "${n:-0}" = 0 ] && rec $t PASS dmesg "no kernel errors during the run" || rec $t FAIL dmesg "${n} suspicious kernel lines"
    probe dump > "$d/regs_end.txt" 2>&1
    cap "$d/rails_end.txt" "${BENCH}" rails
}

# ---------------------------------------------------------------------------
# Envelope probes (opt-in, --include-probes, always last before B08): legal Baseline
# streams the decoder rejects. Expectation: a CAVLC fault is flagged and the decoder
# stops; the question is whether a soft reset recovers it (the next player run does
# one). After each probe the sanity clip must decode again; if it does not, the PL
# needs a reprogram and the suite stops here.
B09_envelope_probes() {
    local t=B09_envelope_probes base s exp
    for base in $(m_list probe); do
        s="${STREAMS}/${base}"
        bench_decode $t "${base%.264}" "$s" 1 --idle-s 2 > /dev/null 2>&1 || true
        rec $t INFO "${base%.264}" "frames=$(bkv "${LAST_BENCH}" frames)/$(bkv "${LAST_BENCH}" expect) why=$(bkv "${LAST_BENCH}" why) gstat=$(bkv "${LAST_BENCH}" gstat) cavlc=$(bkv "${LAST_BENCH}" cavlc)"
        sleep 1
        bench_decode $t "recovery_after_${base%.264}" "${STREAMS}/real_odyssey_15f.264" 1 > /dev/null 2>&1 || true
        if [ "$(bkv "${LAST_BENCH}" result)" = PASS ]; then
            rec $t PASS "recovery_after_${base%.264}" "soft reset recovered the decoder (15/15 frames)"
        else
            rec $t FAIL "recovery_after_${base%.264}" "decoder did not recover ($(bkv "${LAST_BENCH}" frames)/15, why=$(bkv "${LAST_BENCH}" why)): reprogram the PL"
            return 1
        fi
    done
}
