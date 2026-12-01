# tests/private-runtime.sh - sourced by every test that starts an SRS program (SRS 3.0): a PRIVATE runtime folder, and a
# check that the real one was not touched.
#
#   . "$HERE/private-runtime.sh" "$TMP"        (after the test's scratch folder TMP exists; HERE = the tests folder)
#   ...
#   srs_rt_check || fail=1                     (before the test's last line)
#
# What it does:
#   - XDG_RUNTIME_DIR = TMP/runtime (mode 700). SRS keeps its one-load-at-a-time lock (bench.lock) in
#     $XDG_RUNTIME_DIR/srs; a test run with the user's own runtime folder took that lock in the REAL /run/user/UID/srs,
#     where the user's own SRS window looks for it (3.0 phase 9 triple check). A test that already chose its own runtime
#     folder (private-bus.sh, or its own) keeps it, as long as it is not the real one.
#   - SRS_TEST_BENCH_LOCK = TMP/runtime/bench.lock, unless the test set its own (tests/bench-lock-test.sh tests the
#     default place itself and unsets it there).
#   - before anything runs: a read-only fingerprint of the real /run/user/UID/srs (the folder's change time and its
#     listing); srs_rt_check compares it at the end. A change is a FAILURE, unless a lock file in it names a process that
#     is still running and is not a program of this source tree or of the test's scratch folder (the user's own SRS
#     window running a benchmark at that moment: then it is said, not failed) - or only its bench.lock came or went
#     while such a program of the user's runs (its search takes the lock for each step). Nothing in the real folder is ever
#     written, removed or locked by this file.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
srs_rt_tmp=${1:-}
if [ -z "$srs_rt_tmp" ] || [ ! -d "$srs_rt_tmp" ]; then echo "private-runtime.sh: no scratch folder given" >&2; exit 2; fi
srs_rt_real=/run/user/$(id -u)/srs
srs_rt_src=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
srs_rt_fp() {
    if [ -d "$srs_rt_real" ]; then
        stat -c '%n %Z %Y %i' "$srs_rt_real" 2>/dev/null
        find "$srs_rt_real" -mindepth 1 -maxdepth 2 -printf '%P %y %s %T@ %C@ %i\n' 2>/dev/null | sort
    else echo "no $srs_rt_real"; fi
}
SRS_RT_BEFORE=$(srs_rt_fp)
if [ -z "${XDG_RUNTIME_DIR:-}" ] || [ "${XDG_RUNTIME_DIR}" = "/run/user/$(id -u)" ] || [ "${XDG_RUNTIME_DIR#/run/user/}" != "$XDG_RUNTIME_DIR" ]; then
    export XDG_RUNTIME_DIR=$srs_rt_tmp/runtime
fi
mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$(id -u)" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
[ -n "${SRS_TEST_BENCH_LOCK:-}" ] || export SRS_TEST_BENCH_LOCK=$XDG_RUNTIME_DIR/bench.lock
# srs_rt_check: 0 = the real runtime folder of SRS is as it was (or changed by the user's own running SRS); 1 = changed
srs_rt_check() {
    local now pid exe l
    now=$(srs_rt_fp)
    if [ "$now" = "$SRS_RT_BEFORE" ]; then
        printf '  ok    the real %s was not touched (its change time and listing as before)\n' "$srs_rt_real"
        return 0
    fi
    for l in "$srs_rt_real"/*.lock; do
        [ -f "$l" ] || continue
        read -r pid _ <"$l" 2>/dev/null
        case "$pid" in ''|*[!0-9]*) continue ;; esac
        exe=$(readlink "/proc/$pid/exe" 2>/dev/null) || continue
        case "$exe" in "$srs_rt_src"/*|"$srs_rt_tmp"/*) ;; *)
            printf '  ok    the real %s changed, but its lock names the running process %s (%s), not this test: the user'"'"'s own SRS\n' "$srs_rt_real" "$pid" "$exe"
            return 0 ;; esac
    done
    # (3.1.0 gate run 4: the user's own SRS ran a search on the real card during the gates - its GPU Burnin step takes
    # bench.lock and lets it go, every minute, so the lock can be gone again at this check. That is said, not failed,
    # only when nothing else in the folder changed AND a SRS program that is not of this source tree or the test's
    # scratch folder is running: a test's own program never matches)
    if [ "$(printf '%s\n' "$SRS_RT_BEFORE" | tail -n +2 | grep -v '^bench\.lock ')" = "$(printf '%s\n' "$now" | tail -n +2 | grep -v '^bench\.lock ')" ]; then
        for l in /proc/[0-9]*/exe; do
            exe=$(readlink "$l" 2>/dev/null) || continue
            case "$exe" in */srs-gui|*/sysreport-search|*/srs-sysreport) ;; *) continue ;; esac
            case "$exe" in "$srs_rt_src"/*|"$srs_rt_tmp"/*|*/.claude/worktrees/*) continue ;; esac
            pid=${l#/proc/}; pid=${pid%/exe}
            printf '  ok    the real %s: only its bench.lock came or went, while the user'"'"'s own SRS runs (%s, %s), not this test\n' "$srs_rt_real" "$pid" "$exe"
            return 0
        done
    fi
    printf '  FAIL  the real %s was changed during the test:\n' "$srs_rt_real"
    diff <(printf '%s\n' "$SRS_RT_BEFORE") <(printf '%s\n' "$now") | sed 's/^/        /'
    return 1
}
