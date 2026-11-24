#!/usr/bin/env python3
"""tools/check-licence-strings.py - no stale "GPL v2" wording in SRS's own files.

SRS is GPL-3.0-or-later from 3.0 on (releases up to 2.7 stay GPL-2.0-or-later). This script fails when one
of SRS's own files still names version 2 of the GPL as SRS's licence, and when one of the places that must
name the new licence (LICENSE, the packages, the metainfo, About, --version) does not.

What may still say "GPL-2...":
  * history: CHANGELOG.md from the first 2.x heading down, and the release notes of the 1.x / 2.x releases;
  * notes about other people's work (hwdata, s-tui, stress, memtest86+, ryzen_smu, Zstandard) and about
    Linux System Audit (LSA), whose engine came into SRS as GPL-2.0-or-later code;
  * a sentence that says earlier SRS releases were GPL-2.0-or-later.
Each exception is one line of ALLOW below: a file pattern, a pattern the text around the match must fit,
and the reason. A whole file is never exempt except the LSA transition package and the old release notes.

    python3 tools/check-licence-strings.py            exit 0 = clean, 1 = stale strings or a missing new one
    python3 tools/check-licence-strings.py --list     also print every allowed match with its reason
Run by `make check-licence`. Needs only Python 3; reads the PDF guide too when pdftotext is installed.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
"""
import fnmatch
import hashlib
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SELF = "tools/check-licence-strings.py"

# --- what counts as a stale string (case-insensitive; \s+ also crosses a line break) ---
STALE = [
    # GPL-2, GPL-2.0, GPL-2+, GPLv2, GPL v2, GPL2 - but not LGPL-2.1 / AGPL
    r"(?<![A-Za-z])GPL(?:\s*-?\s*|\s+version\s+)v?2(?![0-9])",
    # "General Public License v2.0", "... License, version 2", "... License (version 2"
    r"General\s+Public\s+License[\s,(]+(?:v|version\s+)\s*2(?![0-9])",
    r"version\s+2\s+of\s+the\s+(?:GNU|License)",
    r"Version\s+2,\s+June\s+1991",
    # GPL v2's warranty sections (v3: 15 and 16)
    r"GPL[^.\n]{0,60}sections?\s+11\s*(?:-|and)\s*12",
    r"General\s+Public\s+License[^.]{0,60}sections?\s+11\s*(?:-|and)\s*12",
]
STALE_RE = re.compile("|".join("(?:%s)" % p for p in STALE), re.I)

# --- files that are history or another project's package: not scanned at all ---
SKIP_FILES = [
    ("LICENSE", "the licence text itself; checked below to be the GPL v3 text"),
    (SELF, "this script (it has to name the strings it looks for)"),
    ("packaging/release-notes/v[12].*.md", "release notes of the 1.x / 2.x releases: history, those releases stay GPL-2.0-or-later"),
    ("packaging/aur-lsa-transition/*", "the last AUR package of Linux System Audit (LSA), a separate GPL-2.0-or-later project of the same author"),
]
# --- history inside a file: from the first line that fits the pattern to the end ---
HISTORY_FROM = {
    "CHANGELOG.md": (r"^## +v?[12]\.", "changelog entries of the 1.x / 2.x releases: history"),
}
# --- allowed matches: (file pattern, pattern for the text around the match, reason) ---
EARLIER = r"earlier|before\s+3\.0|up\s+to\s+2\.7|2\.7(?:\.0)?\s+and\s+(?:older|earlier)|until\s+3\.0|was\s+GPL|were\s+GPL|stays?\s+under|from\s+GPL"
ALLOW = [
    ("*", EARLIER, "says that earlier SRS releases were / stay GPL-2.0-or-later"),
    ("CREDITS.md", r"hwdata|PCI ID Repository|Linux USB ID list", "licence of the hwdata / pci.ids / usb.ids / pnp.ids lists (not part of SRS)"),
    ("CREDITS.md", r"Zstandard", "licence of the system's Zstandard library (loaded at run time, not shipped)"),
    ("CREDITS.md", r"s-tui|stress by Amos Waterland", "licence of s-tui / stress (ideas only, no code copied)"),
    ("CREDITS.md", r"memtest86\+|ryzen_smu", "licence of memtest86+ (facts only) / the ryzen_smu driver (not shipped)"),
    ("CREDITS.md", r"Linux kernel's amdgpu driver", "licence of the Linux kernel (facts only: file formats and message wording, no code copied)"),
    ("CREDITS.md", r"QTuxTimings|TuxTimings", "licence of the TuxTimings kernel module (facts only, never loaded or shipped by SRS)"),
    ("CREDITS.md", r"Linux System Audit|\bLSA\b", "Cache & Memory engine from LSA, the author's own GPL-2.0-or-later project"),
    ("CHANGELOG.md", r"Linux System Audit|\bLSA\b", "Cache & Memory engine from LSA, in the 3.0 entry"),
    ("README.md", r"s-tui|stress\b.*Amos Waterland|hwdata|memtest86\+|ryzen_smu|Linux System Audit|\bLSA\b", "third-party / LSA licence note"),
    ("EVIDENCE.md", r"Linux System\s+Audit|\(LSA\)|\bLSA\b", "provenance of the Cache & Memory engine (LSA, GPL-2.0-or-later)"),
    ("bench_cachemem.c", r"\bLSA\b|Linux System Audit", "provenance notice of the LSA engine, kept as it came"),
    ("gui.c", r"hwdata pci\.ids", "licence of hwdata's pci.ids / usb.ids, shown in the Windows About text"),
    ("lists.c", r"pci\.ids|usb\.ids|hwdata", "licence of the downloadable hardware lists"),
    ("packaging/debian/copyright", r"\bLSA\b|Linux System Audit", "provenance of the LSA engine"),
    ("docs/*", r"hwdata|pci\.ids|usb\.ids|pnp\.ids|s-tui|stress\b|memtest86\+|ryzen_smu|Linux System Audit|\bLSA\b", "third-party / LSA licence note in the guide"),
]
# generated guide files have their own line breaks: look at the text around the match, not at its line
GENERATED = ["docs/html/*", "docs/*.pdf"]
WINDOW = 160

# --- places that must name the new licence: (file, pattern, what it is) ---
SPDX = r"GPL-3\.0-or-later"
REQUIRED = [
    ("README.md", r"SRS is Copyright \(C\) 2026 by Eugene Flanagin\. Licensed under the GNU General Public License v3\.0 or\s+later \(GPL-3\.0-or-later\)\.", "copyright line"),
    ("CREDITS.md", r"SRS is Copyright \(C\) 2026 by Eugene Flanagin\. Licensed under the GNU General Public License v3\.0 or\s+later \(GPL-3\.0-or-later\)\.", "copyright line"),
    ("packaging/arch/PKGBUILD", r"^license=\('GPL-3\.0-or-later'\)$", "license="),
    ("packaging/rpm/srs-sysinfo.spec", r"^License:\s+GPL-3\.0-or-later$", "License:"),
    ("packaging/debian/copyright", r"^Files: \*\nCopyright: [^\n]*\nLicense: GPL-3\+$", "Files: * stanza"),
    ("packaging/debian/copyright", r"common-licenses/GPL-3\b", "path of the licence text"),
    ("packaging/appimage/io.github.eugenesflanagin_spec.srs_sysinfo.metainfo.xml", r"<project_license>GPL-3\.0-or-later</project_license>", "project_license"),
    ("sec_siv.c", r'"Licensed under"[^\n]*GPL-3\.0-or-later', "About text"),
    ("cli.c", r"--version[^\n]*" + SPDX, "--version text"),
    ("cli.c", r"GNU GPL v3", "risk notice of the load tests"),
    ("srs.rc", r'"LegalCopyright"[^\n]*' + SPDX, "Windows version resource"),
    ("packaging/man/srs-gui.1", r"GNU GPL v3", "risk notice in the man page"),
    ("packaging/man/srs-gui.1", r"^\.SH COPYRIGHT\n[^\n]*GPL\\-3\.0\\-or\\-later", "COPYRIGHT section"),
    ("packaging/man/sysreport-search.1", r"^\.SH COPYRIGHT\n[^\n]*GPL\\-3\.0\\-or\\-later", "COPYRIGHT section"),
    ("packaging/man/srs-root.1", r"^\.SH COPYRIGHT\n[^\n]*GPL\\-3\.0\\-or\\-later", "COPYRIGHT section"),
    ("packaging/man/srs-sysreport.1", r"^\.SH COPYRIGHT\n[^\n]*GPL\\-3\.0\\-or\\-later", "COPYRIGHT section"),
    ("packaging/INSTALL.txt.in", r"\(GPL-3\.0-or-later\)", "licence line of the tarball's INSTALL.txt"),
    ("power.c", r"General Public License v3\.0 or later", "Power & Cost notice"),
    ("docs/CLI-REFERENCE.md", SPDX, "--version example"),
    ("docs/USER-GUIDE.md", SPDX, "About section"),
]
# sha256 of the FSF's gpl-3.0.txt (the current text with https links, and the older one with http links)
GPL3_SHA256 = {
    "3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986",
    "8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903",
}
OWN_HEADER = re.compile(r"SRS\s+is\s+Copyright\s+\(C\)\s+2026\s+by\s+Eugene\s+Flanagin\.\s+Licensed\s+under\s+"
                        r"(?!GPL-3\.0-or-later\b|the\s+GNU\s+General\s+Public\s+License\s+v3\.0\s+or\s+later\s+\(GPL\\?-3\.0\\?-or\\?-later\))")


def tracked_files():
    try:
        out = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z"], capture_output=True, check=True).stdout
        files = [f for f in out.decode("utf-8").split("\0") if f]
        if files:
            return files
    except (OSError, subprocess.CalledProcessError):
        pass
    files = []  # a source tarball: no git, walk the tree
    for d, dirs, names in os.walk(ROOT):
        dirs[:] = [x for x in dirs if x not in (".git", "dist", ".claude")]
        for n in names:
            files.append(str((Path(d) / n).relative_to(ROOT)))
    return sorted(files)


def fits(rel, patterns):
    return any(fnmatch.fnmatchcase(rel, p) for p in patterns)


def read_text(rel):
    p = ROOT / rel
    if rel.endswith(".pdf"):
        if not shutil.which("pdftotext"):
            return None
        r = subprocess.run(["pdftotext", "-layout", str(p), "-"], capture_output=True)
        return r.stdout.decode("utf-8", "replace") if r.returncode == 0 else None
    try:
        data = p.read_bytes()
    except OSError:
        return None
    if b"\0" in data[:8192]:
        return None  # binary
    return data.decode("utf-8", "replace")


def main():
    show = "--list" in sys.argv[1:]
    bad, allowed, skipped_pdf = [], [], False
    files = tracked_files()
    for rel in files:
        if not (ROOT / rel).is_file():
            continue  # deleted in the working tree
        if fits(rel, [p for p, _ in SKIP_FILES]):
            continue
        text = read_text(rel)
        if text is None:
            skipped_pdf |= rel.endswith(".pdf")
            continue
        end = len(text)
        if rel in HISTORY_FROM:
            m = re.search(HISTORY_FROM[rel][0], text, re.M)
            if m:
                end = m.start()
        generated = fits(rel, GENERATED)
        for m in STALE_RE.finditer(text, 0, end):
            a = text.rfind("\n", 0, m.start()) + 1
            b = text.find("\n", m.end())
            b = len(text) if b < 0 else b
            line_no = text.count("\n", 0, m.start()) + 1
            ctx = text[max(0, m.start() - WINDOW):m.end() + WINDOW] if generated else text[a:b]
            why = next((r for pat, rx, r in ALLOW if fnmatch.fnmatchcase(rel, pat) and re.search(rx, ctx, re.I | re.S)), None)
            shown = " ".join(text[a:b].split())[:150]
            (allowed if why else bad).append((rel, line_no, " ".join(m.group(0).split()), shown, why))
        # an SRS header line that names another licence than GPL-3.0-or-later
        for m in OWN_HEADER.finditer(text, 0, end):
            line_no = text.count("\n", 0, m.start()) + 1
            a = text.rfind("\n", 0, m.start()) + 1
            b = text.find("\n", m.end())
            item = (rel, line_no, "SRS header without GPL-3.0-or-later", " ".join(text[a:b].split())[:150], None)
            if item[:2] not in [x[:2] for x in bad]:
                bad.append(item)

    missing = []
    for rel, rx, what in REQUIRED:
        p = ROOT / rel
        if not p.is_file() or not re.search(rx, p.read_text(encoding="utf-8", errors="replace"), re.M):
            missing.append("%s: %s does not name GPL-3.0-or-later (expected /%s/)" % (rel, what, rx))
    lic = ROOT / "LICENSE"
    if not lic.is_file():
        missing.append("LICENSE: missing")
    else:
        data = lic.read_bytes()
        if hashlib.sha256(data).hexdigest() not in GPL3_SHA256:
            missing.append("LICENSE: not the FSF's GPL v3 text (sha256 %s)" % hashlib.sha256(data).hexdigest())

    if show:
        for rel, n, hit, line, why in allowed:
            print("allowed  %s:%d: \"%s\" - %s" % (rel, n, hit, why))
        for pat, why in SKIP_FILES:
            print("skipped  %s - %s" % (pat, why))
        for rel, (rx, why) in HISTORY_FROM.items():
            print("skipped  %s from /%s/ down - %s" % (rel, rx, why))
    for rel, n, hit, line, _ in bad:
        print("STALE    %s:%d: \"%s\" in: %s" % (rel, n, hit, line))
    for msg in missing:
        print("MISSING  " + msg)
    if skipped_pdf:
        print("note: pdftotext not found, the PDF guide was not read")
    print("check-licence: %d files read, %d stale, %d missing, %d allowed third-party / history notes"
          % (len(files), len(bad), len(missing), len(allowed)))
    return 1 if bad or missing else 0


if __name__ == "__main__":
    sys.exit(main())
