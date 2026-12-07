#!/bin/sh
# tests/fake-pkexec.sh - a stand-in for pkexec in SRS's tests (SRS_TEST_PKEXEC, honoured only with SRS_TESTING=1 and a
# made-up root). It never runs a real program. It writes the words it was given, one call per line, to $FAKE_PKEXEC_LOG,
# then:
#  - FAKE_PKEXEC_EXIT=N (not 0): exits N at once, as pkexec does when the password is not given (126 = "not authorised",
#    127 = the password prompt was dismissed), with pkexec's own line on stderr;
#  - its first word is srs-burnerd (owner F1, Limits and LACT...: srs-burnerd --set-limit NAME=VALUE): runs nothing and
#    prints a line as srs-burnerd would; (4.0 A, the CO Search tab) srs-burnerd --setup --accept-cpu-agreement=V: runs nothing and
#    prints a line as the set-up would (the made-up service's cpu.conf is the test's own to change);
#  - its first word is systemctl (owner F4, the conflicting programs: systemctl disable --now -- UNITS): runs it only when
#    it is the test's stand-in $FAKE_PKEXEC_SYSTEMCTL (so the stand-in's state changes as a real call would);
#  - anything else is refused (exit 99).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
[ -n "${FAKE_PKEXEC_LOG:-}" ] && printf '%s\n' "$*" >> "$FAKE_PKEXEC_LOG"
code=${FAKE_PKEXEC_EXIT:-0}
if [ "$code" != 0 ]; then
    if [ "$code" = 126 ] || [ "$code" = 127 ]; then echo "Error executing command as another user: Not authorized" >&2
    else echo "fake-pkexec: told to fail ($code)" >&2; fi
    exit "$code"
fi
case "${1##*/}" in
    srs-burnerd)
        if [ "${2:-}" = "--setup" ]; then
            echo "srs-burnerd's set-up (fake pkexec): $3. Nothing was changed."
            exit 0
        fi
        echo "srs-burnerd's limits (fake pkexec): $3. The service uses them from its next request."
        exit 0 ;;
    *systemctl*)
        if [ -n "${FAKE_PKEXEC_SYSTEMCTL:-}" ] && [ "$1" = "$FAKE_PKEXEC_SYSTEMCTL" ]; then
            shift
            exec "$FAKE_PKEXEC_SYSTEMCTL" "$@"
        fi ;;
esac
echo "fake-pkexec: REFUSED (not the test's stand-in): $1" >&2
exit 99
