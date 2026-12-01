# shellcheck shell=bash
# What the package tests expect of SRS's built-in explanations (3.1, Problems and errors). The list in data/explain/
# is compiled into the programs (explain_data.inc), so no package installs a data folder for it; the tests check that
# the installed programs load every entry and explain a real sample line. Counted from the source here, so a new
# entry needs no change in the tests.
#   explain_expect DIR   (DIR = a data/explain folder) sets EXPLAIN_N (the number of entries), EXPLAIN_ID (the first
#                        entry of usb.txt) and EXPLAIN_LINE (that entry's first sample line); empty when DIR is missing
# Sourced by test-in-container.sh, test-appimage.sh and build-flatpak.sh.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
explain_expect() {
  EXPLAIN_N= EXPLAIN_ID= EXPLAIN_LINE=
  [ -f "$1/usb.txt" ] || return 0
  EXPLAIN_N=$(cat "$1"/*.txt | grep -c '^id:')
  EXPLAIN_ID=$(awk '/^id: / { print $2; exit }' "$1/usb.txt")
  EXPLAIN_LINE=$(awk '/^id: / { e = 1 } e && /^sample: / { sub(/^sample: /, ""); print; exit }' "$1/usb.txt")
}
