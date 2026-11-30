#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""tools/gen_explain.py - put SRS's explanation list (data/explain/AREA.txt) into explain_data.inc, compiled into SRS
("Problems and errors", SRS 3.1). The text files are the source; the .inc holds each file's text as a C string, unchanged,
and explain.c reads it with the same loader as `sysreport-search explain --data DIR`.

    python3 tools/gen_explain.py            write explain_data.inc
    python3 tools/gen_explain.py --check    fail (exit 1) when explain_data.inc is not what the files make
Run from the repository root (make check-explain runs --check).

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
"""
import glob
import os
import sys


def c_string(text):
    out = []
    for line in text.splitlines(keepends=True):
        s = line.replace("\\", "\\\\").replace('"', '\\"').replace("\t", "\\t").replace("\n", "\\n")
        if any(ord(c) < 32 for c in s):
            raise SystemExit("control character in the explanation list")
        out.append('"%s"' % s)
    return "\n    ".join(out) if out else '""'


def make():
    files = sorted(glob.glob("data/explain/*.txt"))
    if not files:
        raise SystemExit("no data/explain/AREA.txt (run from the repository root)")
    o = ["/* explain_data.inc - made by tools/gen_explain.py from data/explain/AREA.txt; do not edit by hand.",
         " * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */"]
    for f in files:
        text = open(f, encoding="utf-8").read()
        o.append('{ "%s",\n    %s },' % (os.path.basename(f), c_string(text)))
    return "\n".join(o) + "\n"


def main():
    want = make()
    if len(sys.argv) > 1 and sys.argv[1] == "--check":
        have = open("explain_data.inc", encoding="utf-8").read() if os.path.exists("explain_data.inc") else ""
        if have != want:
            print("explain_data.inc is out of date: run python3 tools/gen_explain.py (or make explain-data)")
            return 1
        print("ok    explain_data.inc matches data/explain/AREA.txt")
        return 0
    open("explain_data.inc", "w", encoding="utf-8").write(want)
    print("wrote explain_data.inc")
    return 0


if __name__ == "__main__":
    sys.exit(main())
