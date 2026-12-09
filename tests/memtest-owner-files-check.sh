#!/bin/sh
# tests/memtest-owner-files-check.sh - optional, on the owner's PC only: import every TestMem5 .cfg in $SRS_TM5_DIR
# read-only and print pass or fail per file (the file's number in the folder, never its name or contents).
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
# Without SRS_TM5_DIR it only says so and exits 0 (so `make test-memtest` stays green everywhere).
if [ -z "$SRS_TM5_DIR" ]; then echo "skip (SRS_TM5_DIR not set)"; exit 0; fi
[ -d "$SRS_TM5_DIR" ] || { echo "SRS_TM5_DIR is not a folder"; exit 1; }
BIN="${1:-dist/test/memtest-profile-unit}"
[ -x "$BIN" ] || { echo "build first: make test-memtest"; exit 1; }
n=0; bad=0
for f in "$SRS_TM5_DIR"/*.cfg; do
    [ -f "$f" ] || continue
    n=$((n + 1))
    if "$BIN" --import-check "$f" >/dev/null 2>&1; then echo "file $n: pass"; else echo "file $n: FAIL"; bad=$((bad + 1)); fi
done
echo "$n files, $bad failed"
[ "$bad" -eq 0 ]
