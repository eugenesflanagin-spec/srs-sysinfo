# tests/memtest-lib.sh - the common library of the Memory Test's shell tests (SRS 4.0): sourced by memtest-cli-test.sh (and by
# the window's and the gates' scripts). It never runs anything itself.
#
#   dflsig LIST cmd...   LIST (e.g. INT,HUP,TERM) back to the default action for cmd only (chain A's list form; no GNU env
#                        option needed, and never `env --default-signal`)
#   mt_run cmd...        exports SRS_TESTING=1 and SRS_TEST_MEMTEST_MB (MT_MB, default 32), asserts both are set and sane, and
#                        only then runs cmd: a test that lost them can never become a real-size run (M11). Every SRS call of a
#                        memtest test script goes through it, except the ones that test the interlock itself.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
dflsig() { python3 -I -c 'import os,signal,sys; [signal.signal(getattr(signal, "SIG" + n), signal.SIG_DFL) for n in sys.argv[1].split(",")]; os.execvp(sys.argv[2], sys.argv[2:])' "$@"; }

mt_run() {
    export SRS_TESTING=1 SRS_TEST_MEMTEST_MB=${MT_MB:-32}
    if [ "${SRS_TESTING:-}" != 1 ] || ! [[ "${SRS_TEST_MEMTEST_MB:-}" =~ ^[0-9]+$ ]] || [ "$SRS_TEST_MEMTEST_MB" -lt 16 ] || [ "$SRS_TEST_MEMTEST_MB" -gt 64 ]; then
        echo "mt_run: test mode is not set up (SRS_TESTING=1, SRS_TEST_MEMTEST_MB 16..64): nothing was run" >&2
        return 99
    fi
    "$@"
}
