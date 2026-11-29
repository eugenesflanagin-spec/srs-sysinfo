#!/bin/sh
# tests/fake-pkexec.sh - a stand-in for pkexec in SRS's tests (SRS_TEST_PKEXEC, only with SRS_TESTING=1 and a made-up root):
# it RUNS NOTHING. It writes the words it was given, one call per line, to $FAKE_PKEXEC_LOG, prints a line as srs-burnerd
# would, and exits with $FAKE_PKEXEC_EXIT (default 0; 126 = "not authorised", 127 = the password prompt was dismissed, as
# pkexec does).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
[ -n "${FAKE_PKEXEC_LOG:-}" ] && printf '%s\n' "$*" >> "$FAKE_PKEXEC_LOG"
code=${FAKE_PKEXEC_EXIT:-0}
if [ "$code" = 0 ]; then echo "srs-burnerd's limits (fake pkexec): $3. The service uses them from its next request."
elif [ "$code" = 126 ] || [ "$code" = 127 ]; then echo "Error executing command as another user: Not authorized" >&2
else echo "srs-burnerd: the fake pkexec was told to fail ($code)" >&2; fi
exit "$code"
