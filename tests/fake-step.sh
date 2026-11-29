#!/usr/bin/env bash
# tests/fake-step.sh - a scripted stand-in for a search's step test ("sysreport-search gpu-burn --json-live ..."), for
# tests/burner-search-test.sh (SRS 3.0 phase 6). It loads NOTHING: it prints what gpu-burn --json-live would print
# and ends the way the test asks, so every way a step can end is tried without a GPU.
#
# The search runner starts it (SRS_TEST_STEP_CMD) with gpu-burn's arguments and SRS_BURNER_STEP=VALUE (the value under
# test). FAKE_STEP_PLAN names a file of lines "VALUE ACTION" (the first line for that value wins; # comments); a value
# not listed passes. FAKE_STEP_LOG gets one line per run: "VALUE ARGS...". ACTION is one of
#   pass                 samples, then a JSON result "pass", exit 0
#   exit N [END]         a JSON result with exit N (END = the "end" word, e.g. no-answer, device-lost), exit N
#   errors0              exit 0, but the JSON counts 3 wrong results
#   nojson               exit 0 and no JSON at all
#   crash                ends itself with SIGSEGV
#   hang                 never ends by itself and ignores SIGTERM (the runner's deadline and SIGKILL end it)
#   gone                 the made-up card disappears from FAKE_SYSFS_ROOT, then it waits (as a lost GPU would)
#   svcreset             a GPU reset event for the card into SRS's GPU service's test feed (FAKE_UEVENTS), then passes
#   kmsg                 a ring timeout line for the card into the made-up kernel log (SRS_TEST_KMSG), then passes
#   kmsgflood N          (Codex review run 3 F2) a ring timeout, then one more every 0.4 s for N s (a helper in a session
#                        of its own; its PID in FAKE_STEP_PIDS), then passes
#   kmsglong             (Codex review run 3 F8) one kernel line of 9000 characters (the runner's reader drops it), passes
#   kmsgother N          N ring timeout lines of ANOTHER card (0000:0c:00.0) into the made-up kernel log, then passes
#   svcother [N]         N (default 1) GPU reset events of ANOTHER card (0000:0c:00.0) into the service's test feed, then passes
#   ctlreason            exit 13 with a reason of 250 control characters (each one is six characters once escaped)
#   floor N              writes voltage_floor_mv = N into the service's limits file (FAKE_LIMITS), then passes
#   once                 passes the first time it runs at this value, then fails with wrong results (exit 11): a
#                        value that passed during the search and fails its final check
#   later ACTION [N]     passes the first time it runs at this value; every later run (the final check) does ACTION
#                        (svcother N, svcreset or kmsg) instead
#   floorfail N          writes voltage_floor_mv = N into the service's limits file, then fails with wrong results
#                        (exit 11): the step back to the last good value is refused (below the floor)
#   (3.0 triple check:)
#   termflag             never ends by itself; on SIGTERM it notes the moment in FAKE_STEP_PIDS's folder (got-term) and
#                        goes on (the runner's SIGKILL ends it)
#   orphan               passes and exits, leaving a helper in its process group that keeps the pipe open, writes to it
#                        and ignores SIGTERM (its PID in FAKE_STEP_PIDS)
#   orphansid            the same, but the helper is in a session of its own (the runner cannot end it as part of the group)
#   nonl                 the result line without its final newline
#   toolline             passes, then a line that merely contains "tool" and "fail"
#   domain               a ring timeout of the card 10000:03:00.0 (a 5-digit PCI domain) into the made-up kernel log, passes
#   kmsgparser [N]       N (default 3) lines "Failed to initialize parser -125!" with no card address (a program that keeps
#                        using the GPU context an earlier reset took away) into the made-up kernel log, then passes (RTM
#                        review M27)
#   stagesclk N          the made-up card's core clock offset N MHz is STAGED (not committed), as another program would,
#                        then it passes (RTM review L85)
#   rostate / roruns     makes the user's state folder / the runs folder read-only (chmod 500), then passes
#   drift                the made-up card's voltage offset changes to 0 mV behind the search's back (staged and
#                        committed table), then passes: the pass cannot be confirmed
#   (3.0, the overclock and the efficiency search:)
#   speed G [W]          passes, with the speed G GFLOPS (and W watts drawn) in its samples and its result: scripted speeds
#                        (a "faster clock, lower speed" case; a table of power limits)
#   nospeed              passes, but its result reports no speed
#   nowatts              passes, but its samples report no power draw
#   (3.0 phase 8 triple check:)
#   sclkdrift G          the made-up card's core clock offset goes back to 0 MHz behind the search's back (staged and
#                        committed table), then it passes with the speed G: a slower step that cannot be confirmed
#   capmin N             the made-up card's lowest power limit becomes N W (as if the driver changed it), then passes:
#                        the next lower row is refused by SRS's GPU service (a limit)
#   (3.0, "Find best VRAM speed": run with --load vram, the result has GPU Burnin's VRAM fields; a value not listed passes
#   with a bandwidth that rises with the memory clock, VALUE / 2 GB/s, and a 256 MiB probe)
#   bw G [P]             passes with the bandwidth G GB/s (its probe P MiB, default 256): scripted bandwidths
#   nobw                 passes, but its result reports no bandwidth
#   mclkdrift G          the made-up card's highest memory clock goes back to 1375 MHz behind the search's back (staged and
#                        committed table), then it passes with the bandwidth G: a step that cannot be confirmed
#   ras N                the made-up card's memory error counters (ras/umc_err_count) count N more corrected errors, then
#                        it passes (with a rising bandwidth)
#   (3.0 phase 9 triple check:)
#   incomplete           exit 13 with the end word "incomplete" (too short to read every part back)
#   nopasses             passes, but its result says 0 whole passes and no closing check
#   reps N               passes with a probe of N copies per timed run (default 64, or the --probe-reps it was given)
#   rasgone / rasjunk    the counters' file is removed / becomes garbage, then it passes
#   rasdown N / rasset N the counters' corrected count becomes N (lower / any), then it passes
#   rasinacc             the counters' file says "Query currently inaccessible", then it passes
#   stagevo N            the made-up card's voltage offset N mV is STAGED (not committed: only pp_od_clk_voltage, not its
#                        .committed copy), as another program would, then it passes
# FAKE_STEP_PIDS gets this stand-in's process id (the test ends a "hang" or "gone" one itself).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
v=${SRS_BURNER_STEP:-?}
secs=1 pci=0000:03:00.0 load=compute reps_arg=
args=("$@")
for ((i = 0; i < ${#args[@]}; i++)); do
    case "${args[$i]}" in
        --seconds) secs=${args[$((i + 1))]} ;;
        --pci) pci=${args[$((i + 1))]} ;;
        --load) load=${args[$((i + 1))]} ;;
        --probe-reps) reps_arg=${args[$((i + 1))]} ;;
    esac
done
[ -n "${FAKE_STEP_LOG:-}" ] && echo "$v $*" >>"$FAKE_STEP_LOG"
[ -n "${FAKE_STEP_PIDS:-}" ] && echo "$$" >>"$FAKE_STEP_PIDS"
act=pass n=0 end=
if [ -n "${FAKE_STEP_PLAN:-}" ] && [ -f "$FAKE_STEP_PLAN" ]; then
    line=$(grep -v '^#' "$FAKE_STEP_PLAN" | awk -v v="$v" '$1 == v { $1 = ""; sub(/^ /, ""); print; exit }')
    [ -n "$line" ] && read -r act n end <<<"$line"
fi
if [ "$act" = later ]; then   # later ACTION [N]: pass the first time, then ACTION
    f=$(dirname "$FAKE_STEP_PLAN")/later.$v
    if [ -e "$f" ]; then act=$n n=${end:-1}; else : >"$f"; act=pass; fi
fi
sample() {
    if [ "$load" = vram ]; then printf '{"event":"sample","t_s":%s,"planned_seconds":%s,"iterations":%s,"errors":0,"gflops":0.0,"gbs":%s,"edge_c":61,"junction_c":74,"power_w":%s,"clock_mhz":2900}\n' "$1" "$secs" "$((10 * ${1%.*} + 1))" "$FS_BW" "$FS_W"
    else printf '{"event":"sample","t_s":%s,"planned_seconds":%s,"iterations":%s,"errors":0,"gflops":%s,"edge_c":61,"junction_c":74,"power_w":%s,"clock_mhz":2900}\n' "$1" "$secs" "$((10 * ${1%.*} + 1))" "$FS_G" "$FS_W"; fi
}
result() {   # result RESULT EXIT END ERRORS REASON
    if [ "$load" = vram ]; then   # GPU Burnin's VRAM pattern load: its wrong values, the fill, the bandwidth probe
        printf '{"tool":"srs gpu-burn","version":"test","result":"%s","exit":%s,"reason":"%s","end":"%s","backend":"vulkan","device":"Made-up GPU","pci":"%s","load":"vram","seconds":%s.0,"planned_seconds":%s,"limit_c":95,"iterations":%s,"errors":%s,"gflops_avg":0.0,"pattern_gbs_avg":%s,"fill_mb":11264,"fill_parts":22,"passes":%s,"closing_check":%s,"bandwidth_gbs":%s,"probe_mb":%s,"probe_runs":7,"probe_reps":%s,"max":{"edge_c":63,"junction_c":77,"power_w":%s,"clock_mhz":2950},"devices":[],"kernel_watch":"on","kernel_events":[],"kernel_events_other_cards":0,"kernel_other":[]}\n' \
            "$1" "$2" "$5" "$3" "$pci" "$secs" "$secs" "$FS_ITER" "$4" "$FS_BW" "$FS_PASSES" "$FS_CLOSING" "$FS_BW" "$FS_PROBE" "$FS_REPS" "$FS_WMAX"
        return
    fi
    printf '{"tool":"srs gpu-burn","version":"test","result":"%s","exit":%s,"reason":"%s","end":"%s","backend":"vulkan","device":"Made-up GPU","pci":"%s","seconds":%s.0,"planned_seconds":%s,"precision":"fp32","limit_c":95,"iterations":42,"errors":%s,"gflops_avg":%s,"max":{"edge_c":63,"junction_c":77,"power_w":%s,"clock_mhz":2950},"devices":[],"kernel_watch":"on","kernel_events":[],"kernel_events_other_cards":0,"kernel_other":[]}\n' \
        "$1" "$2" "$5" "$3" "$pci" "$secs" "$secs" "$4" "$FS_GA" "$FS_WMAX"
}
run_load() { local t=0; sample 0.5; while [ "$t" -lt "$secs" ]; do sleep 1; t=$((t + 1)); sample "$t.0"; done; }
FS_G=123.4 FS_W=250 FS_GA=120.5 FS_WMAX=260   # the speed and the power draw the samples and the result report
FS_BW=null FS_PROBE=256   # the VRAM load's bandwidth: by default one that rises with the memory clock (VALUE / 2)
FS_ITER=45 FS_PASSES=2 FS_CLOSING=true FS_REPS=${reps_arg:-64}   # ... two whole passes over 22 parts, the closing check, 64 copies per run
case "$v" in *[!0-9]*|'') ;; *) FS_BW=$((v / 2)).5 ;; esac
case "$act" in
    speed) FS_G=$n FS_GA=$n; [ -n "$end" ] && FS_W=$end FS_WMAX=$end; act=pass ;;   # (the highest draw = the scripted one)
    nospeed) FS_GA=0; act=pass ;;
    nowatts) FS_W=null; act=pass ;;
    bw) FS_BW=$n; [ -n "$end" ] && FS_PROBE=$end; act=pass ;;
    nobw) FS_BW=null; act=pass ;;
    nopasses) FS_ITER=9 FS_PASSES=0 FS_CLOSING=false; act=pass ;;
    reps) FS_REPS=$n; act=pass ;;
esac
RASF=${FAKE_SYSFS_ROOT:-/nonexistent}/sys/class/drm/card0/device/ras/umc_err_count
case "$act" in
    pass) run_load; result pass 0 completed 0 ""; exit 0 ;;
    exit)
        run_load
        case "$n" in 11) result fail 11 compute-errors 7 "7 wrong results" ;; 14) result fail 14 completed 0 "a GPU reset in the kernel log (ring-timeout)" ;;
                     15) result ended-early 15 temperature-limit 0 "the GPU's hotspot (junction) temperature reached 95 C (limit 95 C)" ;; 10) result stopped 10 stopped 0 "" ;;
                     12) result not-started 12 not-started 0 "no device" ;; 13) result ended-early 13 "${end:-runtime-error}" 0 "the GPU did not answer" ;;
                     *) ;; esac
        exit "$n" ;;
    errors0) run_load; result fail 0 completed 3 ""; exit 0 ;;
    nojson) run_load; exit 0 ;;
    crash) sample 0.5; kill -SEGV $$ ;;
    hang) trap '' TERM; sample 0.5; while :; do sleep 1; done ;;
    gone) sample 0.5; mv "$FAKE_SYSFS_ROOT/sys/class/drm/card0" "$FAKE_SYSFS_ROOT/sys/class/drm/gone-card0"; while :; do sleep 1; done ;;
    svcreset)
        sample 0.5
        printf 'change@/devices/pci0000:00/0000:00:01.1/%s/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:00:01.1/%s/drm/card0|SUBSYSTEM=drm|WEDGED=none|PID=4242|TASK=kwin_wayland|SEQNUM=%s\n' \
            "$pci" "$pci" "$RANDOM" >>"$FAKE_UEVENTS"
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    kmsgflood)   # (Codex review run 3 F2) a ring timeout, then one more every 0.4 s for N s from a helper, then passes
        # (the helper first, in a session of its own: the runner ends the step test's whole process group at the first line;
        # its cmdline names fake-step, so the test's cleanup finds it by its PID)
        setsid bash -c 'end=$((SECONDS + $1)); while [ "$SECONDS" -lt "$end" ]; do
              printf "3,9002,9000000000,-;amdgpu %s: [drm] *ERROR* ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3\n" "$2" >>"$3"; sleep 0.4; done' fake-step-flood "${n:-10}" "$pci" "$SRS_TEST_KMSG" </dev/null >/dev/null 2>&1 &
        [ -n "${FAKE_STEP_PIDS:-}" ] && echo "$!" >>"$FAKE_STEP_PIDS"
        sample 0.5
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    kmsglong)   # (Codex review run 3 F8) a kernel line far longer than the runner's reader takes (it drops it: lost), then passes
        sample 0.5
        printf '3,9003,9000000000,-;amdgpu %s: [drm] *ERROR* %s\n' "$pci" "$(head -c 9000 /dev/zero | tr '\0' x)" >>"$SRS_TEST_KMSG"
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    kmsg)
        sample 0.5
        printf '3,9001,9000000000,-;amdgpu %s: [drm] *ERROR* ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3\n' "$pci" >>"$SRS_TEST_KMSG"
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    kmsgother)
        sample 0.5
        for ((k = 0; k < ${n:-40}; k++)); do
            printf '3,%s,9000000000,-;amdgpu 0000:0c:00.0: [drm] *ERROR* ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3\n' "$((8000 + k))" >>"$SRS_TEST_KMSG"
        done
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    svcother)
        sample 0.5
        for ((k = 0; k < ${n:-1}; k++)); do
            printf 'change@/devices/pci0000:00/0000:00:01.2/0000:0c:00.0/drm/card1|ACTION=change|DEVPATH=/devices/pci0000:00/0000:00:01.2/0000:0c:00.0/drm/card1|SUBSYSTEM=drm|WEDGED=none|SEQNUM=%s\n' \
                "$((RANDOM + k))" >>"$FAKE_UEVENTS"
        done
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    ctlreason)
        run_load
        r=$(printf '\\u0001%.0s' $(seq 1 250))
        result ended-early 13 runtime-error 0 "$r"; exit 13 ;;
    once)
        f=$(dirname "$FAKE_STEP_PLAN")/once.$v
        if [ -e "$f" ]; then run_load; result fail 11 compute-errors 5 "5 wrong results"; exit 11; fi
        : >"$f"; run_load; result pass 0 completed 0 ""; exit 0 ;;
    floor) printf 'voltage_floor_mv = %s\n' "$n" >|"$FAKE_LIMITS"; run_load; result pass 0 completed 0 ""; exit 0 ;;
    floorfail) printf 'voltage_floor_mv = %s\n' "$n" >|"$FAKE_LIMITS"; run_load; result fail 11 compute-errors 7 "7 wrong results"; exit 11 ;;
    termflag) d=$(dirname "$FAKE_STEP_PIDS"); trap ': >"$d/got-term"' TERM; sample 0.5; while :; do sleep 0.2; done ;;
    orphan|orphansid)
        helper() { trap '' TERM; echo "$BASHPID" >>"$FAKE_STEP_PIDS"; while :; do sample 1.0 2>/dev/null || exit 0; sleep 0.05; done; }
        if [ "$act" = orphansid ]; then setsid bash -c "$(declare -f sample helper); secs=$secs FAKE_STEP_PIDS='$FAKE_STEP_PIDS'; helper" fake-step-helper & else helper & fi
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    nonl) run_load; printf '%s' "$(result pass 0 completed 0 "")"; exit 0 ;;
    toolline) run_load; result pass 0 completed 0 ""; printf 'warning: "tool" is not a key here, "errors":5, "result":"fail"\n'; exit 0 ;;
    domain)
        sample 0.5
        printf '3,9002,9000000000,-;amdgpu 10000:03:00.0: [drm] *ERROR* ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3\n' >>"$SRS_TEST_KMSG"
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    kmsgparser)
        sample 0.5
        [ "$n" -gt 0 ] 2>/dev/null || n=3
        for ((k = 0; k < n; k++)); do
            printf '3,%s,9000000000,-;[drm:amdgpu_cs_ioctl [amdgpu]] *ERROR* Failed to initialize parser -125!\n' "$((7000 + k))" >>"$SRS_TEST_KMSG"
        done
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    stagesclk)
        f=$FAKE_SYSFS_ROOT/sys/class/drm/card0/device/pp_od_clk_voltage
        [ -f "$f" ] && sed -i "/^OD_SCLK_OFFSET:/{n;s/.*/${n}Mhz/}" "$f"
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    drift)
        for f in "$FAKE_SYSFS_ROOT"/sys/class/drm/card0/device/pp_od_clk_voltage "$FAKE_SYSFS_ROOT"/sys/class/drm/card0/device/pp_od_clk_voltage.committed; do
            [ -f "$f" ] && sed -i '/^OD_VDDGFX_OFFSET:/{n;s/.*/0mV/}' "$f"
        done
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    sclkdrift)
        for f in "$FAKE_SYSFS_ROOT"/sys/class/drm/card0/device/pp_od_clk_voltage "$FAKE_SYSFS_ROOT"/sys/class/drm/card0/device/pp_od_clk_voltage.committed; do
            [ -f "$f" ] && sed -i '/^OD_SCLK_OFFSET:/{n;s/.*/0Mhz/}' "$f"
        done
        FS_G=$n FS_GA=$n; run_load; result pass 0 completed 0 ""; exit 0 ;;
    mclkdrift)
        for f in "$FAKE_SYSFS_ROOT"/sys/class/drm/card0/device/pp_od_clk_voltage "$FAKE_SYSFS_ROOT"/sys/class/drm/card0/device/pp_od_clk_voltage.committed; do
            [ -f "$f" ] && sed -i '/^OD_MCLK:/{n;n;s/.*/1: 1375MHz/}' "$f"
        done
        FS_BW=$n; run_load; result pass 0 completed 0 ""; exit 0 ;;
    ras)
        r=$FAKE_SYSFS_ROOT/sys/class/drm/card0/device/ras/umc_err_count
        ce=$(sed -n 's/^ce: //p' "$r"); printf 'ue: 0\nce: %s\nde: 0\n' "$((ce + n))" >|"$r"
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    incomplete) run_load; result ended-early 13 incomplete 0 "the run was too short to read all of the filled video memory back: 9 of 22 parts checked"; exit 13 ;;
    rasgone) rm -f "$RASF"; run_load; result pass 0 completed 0 ""; exit 0 ;;
    rasjunk) printf 'garbage\n' >|"$RASF"; run_load; result pass 0 completed 0 ""; exit 0 ;;
    rasdown|rasset) mkdir -p "$(dirname "$RASF")"; printf 'ue: 0\nce: %s\nde: 0\n' "$n" >|"$RASF"; run_load; result pass 0 completed 0 ""; exit 0 ;;
    rasinacc) printf 'Query currently inaccessible\n' >|"$RASF"; run_load; result pass 0 completed 0 ""; exit 0 ;;
    stagevo)
        f=$FAKE_SYSFS_ROOT/sys/class/drm/card0/device/pp_od_clk_voltage
        [ -f "$f" ] && sed -i "/^OD_VDDGFX_OFFSET:/{n;s/.*/${n}mV/}" "$f"
        run_load; result pass 0 completed 0 ""; exit 0 ;;
    capmin) printf '%s000000\n' "$n" >|"$FAKE_SYSFS_ROOT/sys/class/drm/card0/device/hwmon/hwmon4/power1_cap_min"; run_load; result pass 0 completed 0 ""; exit 0 ;;
    rostate) chmod 500 "$XDG_STATE_HOME/srs"; run_load; result pass 0 completed 0 ""; exit 0 ;;
    roruns) chmod 500 "$XDG_STATE_HOME/srs/burner-runs"; run_load; result pass 0 completed 0 ""; exit 0 ;;
    *) echo "fake-step: unknown action $act" >&2; exit 99 ;;
esac
