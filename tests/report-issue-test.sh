#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/report-issue-test.sh - "Report a Problem" (4.2 C) without a window: `sysreport-search --report-issue` prints the
# GitHub issue-form chooser address (nothing added to it) and the two hints (the version line, a saved report with
# Redact), sends nothing and opens no browser; the GitHub issue forms are valid YAML with the "Saved SRS report
# (redacted)" box, their version placeholders follow srs.h, and config.yml keeps blank issues.
#
#   tests/report-issue-test.sh SYSREPORT-SEARCH [SRS-GUI]
#
# SAFETY: read only; throw-away HOME and XDG folders; xdg-open / a browser on PATH are stand-ins that only record that
# they were started (they never should be). The host name is compared in the throw-away folder only, never printed.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
CLI=${1:-}
GUI=${2:-}
[ -x "$CLI" ] || { echo "usage: $0 SYSREPORT-SEARCH [SRS-GUI]"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsri.XXXXXX") || exit 2
trap 'rm -rf "$TMP"' EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
URL=https://github.com/eugenesflanagin-spec/srs-sysinfo/issues/new/choose
VER=$(sed -nE 's/^#define SRS_VERSION "([^"]+)".*/\1/p' "$ROOT/srs.h")
HOST=$(hostname 2>/dev/null || cat /proc/sys/kernel/hostname)

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share
mkdir -p "$XDG_CONFIG_HOME" "$TMP/bin"
for p in xdg-open gio kde-open firefox chromium; do
    printf '#!/bin/sh\necho "$0 $*" >>"%s/started"\n' "$TMP" >"$TMP/bin/$p"; chmod +x "$TMP/bin/$p"
done
export PATH=$TMP/bin:$PATH BROWSER=$TMP/bin/firefox

echo "== sysreport-search --report-issue"
"$CLI" --report-issue >"$TMP/out" 2>"$TMP/err"; rc=$?
[ "$rc" = 0 ] && ok "exit 0" || bad "exit $rc ($(head -3 "$TMP/err"))"
[ -s "$TMP/err" ] && bad "standard error: $(head -3 "$TMP/err")" || ok "nothing on standard error"
grep -qxF "  $URL" "$TMP/out" && ok "the issue-form chooser address, on a line of its own" || bad "no address line: $(head -5 "$TMP/out")"
n=$(grep -c 'https\?://' "$TMP/out")
[ "$n" = 1 ] && ok "one web address, nothing else to open" || bad "$n web addresses"
grep 'https\?://' "$TMP/out" | grep -q '[?#&]' && bad "the address carries parameters" || ok "no parameters in the address (nothing pre-filled)"
first=$("$CLI" --version | head -1)
case $first in "sysreport-search $VER ("*) ok "--version's first line: sysreport-search $VER (...)";; *) bad "--version: $first";; esac
grep -qxF "  $first" "$TMP/out" && ok "hint 1: the version line, exactly --version's first line" || bad "no version line"
grep -q 'Menu -> Save Report\.\.\., with Menu -> Options -> Redact on' "$TMP/out" && ok "hint 2: Menu -> Save Report..., with Menu -> Options -> Redact on" || bad "no Save Report / Redact hint"
grep -q "sysreport-search -save=srs-report.txt" "$TMP/out" && ok "hint 2: the command line that saves a redacted report" || bad "no -save command"
grep -qF "sysreport-search '-save=[all]' --redact > srs-report.txt" "$TMP/out" && grep -qF "sysreport-search '-save=[all]' --redact > srs-report.txt" "$ROOT/.github/ISSUE_TEMPLATE/hardware_wrong.yml" \
    && ok "the every-item command is the hardware form's own" || bad "the every-item command differs from hardware_wrong.yml's"
grep -q 'serial numbers, MAC addresses and your PC.s name' "$TMP/out" && ok "says what Redact hides" || bad "no 'what it hides'"
grep -q 'IP addresses' "$TMP/out" && ok "says what it does not hide (IP addresses, Wi-Fi names)" || bad "no 'not hidden'"
tr '\n' ' ' <"$TMP/out" | grep -qF 'folder paths (which can hold your user name) are not hidden' && ok "says folder paths can hold the user name" || bad "no 'folder paths ... user name'"
grep -qi 'sends nothing' "$TMP/out" && ok "says SRS sends nothing itself" || bad "no 'sends nothing'"
if [ ${#HOST} -lt 4 ]; then ok "skip the host-name check (a name this short also matches ordinary words)"
elif grep -qiwF -- "$HOST" "$TMP/out"; then bad "the output names this PC's host name"; else ok "no host name in the output"; fi
[ -e "$TMP/started" ] && bad "a browser / xdg-open was started: $(cat "$TMP/started")" || ok "no browser or xdg-open started"
"$CLI" --report-issue --open >/dev/null 2>"$TMP/err2"; rc=$?
[ "$rc" = 2 ] && grep -q 'report-issue' "$TMP/err2" && ok "--report-issue with anything after it: usage error (exit 2)" || bad "extra argument: exit $rc"
"$CLI" --help >"$TMP/help"
grep -q '^usage: sysreport-search \[-h\] \[--version\] \[--report-issue\]' "$TMP/help" && grep -q '^  --report-issue$' "$TMP/help" \
    && ok "--help lists --report-issue" || bad "--help: $(grep -n 'report-issue' "$TMP/help" | head -2)"
if [ -n "$GUI" ] && [ -x "$GUI" ]; then
    "$GUI" --report-issue >"$TMP/gout" 2>/dev/null
    cmp -s "$TMP/out" "$TMP/gout" && ok "srs-gui --report-issue (command-line mode) prints the same" || bad "srs-gui --report-issue differs"
fi

echo "== the GitHub issue forms (.github/ISSUE_TEMPLATE)"
T=$ROOT/.github/ISSUE_TEMPLATE
if python3 -I -c 'import yaml' 2>/dev/null; then
    python3 -I - "$T" "$VER" <<'EOF' || fail=1
import sys, yaml, pathlib
d, ver = pathlib.Path(sys.argv[1]), sys.argv[2]
bad = 0
def ok(m): print("  ok    " + m)
def no(m):
    global bad; bad = 1; print("  FAIL  " + m)
forms = {}
for f in sorted(d.glob("*.yml")):
    try:
        forms[f.name] = yaml.safe_load(f.read_text(encoding="utf-8"))
    except Exception as e:
        no(f"{f.name}: not valid YAML ({e})"); continue
    ok(f"{f.name}: valid YAML")
cfg = forms.pop("config.yml", None)
if cfg is None: no("config.yml is missing")
else:
    (ok if cfg.get("blank_issues_enabled") is True else no)("config.yml: blank_issues_enabled: true")
    links = cfg.get("contact_links") or []
    (ok if all(isinstance(l, dict) and {"name", "url", "about"} <= set(l) for l in links) else no)(f"config.yml: {len(links)} contact link(s), each with name, url, about")
for name, f in forms.items():
    if not (isinstance(f, dict) and f.get("name") and f.get("description") and isinstance(f.get("body"), list)):
        no(f"{name}: needs name, description and a body list"); continue
    ids = [b.get("id") for b in f["body"] if b.get("id")]
    (ok if len(ids) == len(set(ids)) else no)(f"{name}: every id once")
    for b in f["body"]:
        if b.get("type") not in ("markdown", "input", "textarea", "dropdown", "checkboxes"): no(f"{name}: unknown type {b.get('type')}")
        if b.get("type") != "markdown" and not (b.get("attributes") or {}).get("label"): no(f"{name}: {b.get('id')} has no label")
    v = [b for b in f["body"] if b.get("id") == "version"]
    if v:
        ph = v[0]["attributes"].get("placeholder", "")
        (ok if ph.startswith(f"sysreport-search {ver} ") else no)(f"{name}: the version placeholder follows srs.h ({ph})")
def report_box(name, required):
    f = forms.get(name)
    if not f: no(f"{name} is missing"); return
    box = [b for b in f["body"] if (b.get("attributes") or {}).get("label") == "Saved SRS report (redacted)"]
    if len(box) != 1: no(f"{name}: {len(box)} 'Saved SRS report (redacted)' boxes (want 1)"); return
    b = box[0]; a = b["attributes"]; desc = a.get("description", "")
    (ok if b["type"] == "textarea" else no)(f"{name}: the report box is a textarea")
    req = bool((b.get("validations") or {}).get("required"))
    (ok if req == required else no)(f"{name}: the report box is {'required' if required else 'optional'}")
    (ok if "Menu -> Save Report" in desc and "Redact" in desc else no)(f"{name}: says how in the window (Menu -> Save Report, Options -> Redact)")
    (ok if "sysreport-search" in desc and "-save" in desc else no)(f"{name}: says how on the command line (sysreport-search -save)")
    return a
a = report_box("bug_report.yml", False)
if a is not None:
    (ok if a.get("render") == "text" else no)("bug_report.yml: the report box has render: text")
a = report_box("hardware_wrong.yml", True)
if a is not None:
    (ok if "[all]" in a.get("description", "") else no)("hardware_wrong.yml: the report box asks for every item ([all])")
sys.exit(bad)
EOF
else
    echo "  skip  python3 has no yaml module: grep-level checks only"
    for f in bug_report hardware_wrong; do
        grep -q 'label: Saved SRS report (redacted)' "$T/$f.yml" && ok "$f.yml: the report box" || bad "$f.yml: no report box"
        grep -q "placeholder: sysreport-search $VER " "$T/$f.yml" && ok "$f.yml: version placeholder" || bad "$f.yml: version placeholder"
    done
    grep -q '^blank_issues_enabled: true' "$T/config.yml" && ok "config.yml" || bad "config.yml"
fi
grep -q "placeholder: sysreport-search $VER " "$T/suggest_explanation.yml" && ok "suggest_explanation.yml: version placeholder follows srs.h" || bad "suggest_explanation.yml: version placeholder"

[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
