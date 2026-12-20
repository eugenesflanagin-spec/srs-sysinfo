#!/bin/sh
# tests/bootend_fixtures/journalctl-standin.sh - a stand-in journalctl for be_from_live's unit test (SRS 4.3, Task 13).
# SRS runs it the way it runs journalctl (SRS_TEST_RESETS_JOURNALCTL, SRS_TESTING=1): a fixed argument list, a small fixed
# environment, no shell. The test makes a scratch folder D with: D/journalctl (a link to this script, so "$0" is D/journalctl),
# D/case (a link to one fixture folder: boot-check/ + dmesg.txt) and, for some tests, D/live (a link to a folder whose files
# win over the case's: list.txt, dmesg.txt, prev-*.json, and markers<index>.json for the start-ups -2 .. -6). It answers by
# which query it was asked (its arguments), from those files, and writes each argument list to D/args.log.
# A file that is in neither folder: journalctl's "not available" (exit 1, nothing on stdout); an empty file: no lines, exit 0.
# Never the real journal: every line it prints is made up.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
D=$(dirname "$0")
printf '%s\n' "$*" >>"$D/args.log"
answer() {   # answer FILE: D/live/FILE, else D/case/boot-check/FILE (dmesg.txt: D/case/dmesg.txt)
    for f in "$D/live/$1" "$D/case/boot-check/$1" "$D/case/$1"; do
        if [ -f "$f" ]; then cat "$f"; exit 0; fi
    done
    echo "Data from the specified boot is not available: $1" >&2
    exit 1
}
# the marker queries: only the lines whose MESSAGE_ID was asked for, as journalctl matches the field itself (4.3 final review,
# B6: a query that leaves an ID out does not get that ID's lines)
ids() { for a in "$@"; do case $a in MESSAGE_ID=*) printf '"MESSAGE_ID":"%s"\n' "${a#MESSAGE_ID=}" ;; esac; done; }
PAT=$(ids "$@")
answer_ids() {
    for f in "$D/live/$1" "$D/case/boot-check/$1"; do
        if [ -f "$f" ]; then printf '%s\n' "$PAT" | grep -F -f - "$f"; exit 0; fi
    done
    echo "Data from the specified boot is not available: $1" >&2
    exit 1
}
has() { case " $A " in *" $1 "*) return 0 ;; esac; return 1; }   # has WORD: one of the arguments is WORD
A="$*"
if has --list-boots; then answer list.txt; fi
if has "-b 0" && has -k; then answer dmesg.txt; fi
if has "-b -1"; then
    if has -k; then answer prev-kernel.json; fi
    if has "-p warning"; then answer prev-tail.json; fi
    if has SYSLOG_IDENTIFIER=systemd-logind; then answer prev-logind.json; fi
    if has SYSLOG_IDENTIFIER=rasdaemon; then answer prev-ras.json; fi
    if has MESSAGE_ID=98268866d1d54a499c4e98921d93bc40; then answer_ids prev-markers.json; fi
fi
for i in 2 3 4 5 6; do
    if has "-b -$i" && has MESSAGE_ID=98268866d1d54a499c4e98921d93bc40; then answer_ids "markers-$i.json"; fi
done
echo "journalctl stand-in: no answer for: $*" >&2
exit 1
