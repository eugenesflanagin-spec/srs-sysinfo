#!/usr/bin/env python3
"""tools/check-licence-strings.py - no stale "GPL v2" wording in SRS's own files.

SRS is GPL-3.0-or-later from 3.0 on (releases up to 2.7 stay GPL-2.0-or-later). This script fails when one
of SRS's own files still names version 2 of the GPL as SRS's licence, when one of the places that must
name the new licence (LICENSE, the packages incl. the snap and the Flatpak, the metainfo, About, --version)
does not, and when a notice of somebody else's work (amdgpu_top, elksmart-comm, LSA, PenguinBurner by jpietek) has gone missing.

What may still say "GPL-2...":
  * history: CHANGELOG.md from the first 2.x heading down, and the release notes of the 1.x / 2.x releases;
  * notes about other people's work (hwdata, s-tui, stress, memtest86+, ryzen_smu, Zstandard) and about
    Linux System Audit (LSA), whose engine came into SRS as GPL-2.0-or-later code;
  * in the documents named in EARLIER_FILES only: a sentence that says which earlier releases (2.7 and
    earlier) were GPL-2.0-or-later.
Each exception is one line of ALLOW below: a file pattern, a pattern the line of the match must fit, and
the reason. A whole file is never exempt except the LSA transition package and the old release notes.

    python3 tools/check-licence-strings.py              exit 0 = clean, 1 = stale strings or a missing one
    python3 tools/check-licence-strings.py --list       also print every allowed match with its reason
    python3 tools/check-licence-strings.py --self-test  put known mistakes into copies of the files (in
                                                        memory) and fail unless each one is reported
Run by `make check-licence` (both). Needs only Python 3; reads the PDF guide too when pdftotext is installed.
In a git checkout it reads the tracked files and the new files git does not ignore; in a source tarball,
every file.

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

# --- what counts as a stale string (case-insensitive) ---
GAP = r"(?:\s|\*|#|//)+"            # blanks, line breaks and the comment marks a wrapped notice has between words
PUNCT = r"(?:\s|\*|#|//|[,(])+"     # the same plus "," and "("
LIC = r"Licen[cs]e"                 # American and British spelling
STALE = [
    # GPL-2, GPL-2.0, GPL-2+, GPLv2, GPL v2, GPL2, "GPL, version 2", "GPL (version 2" - but not LGPL-2.1 / AGPL
    r"(?<![A-Za-z])GPL(?:\s|[,(])*\\?-?\s*(?:version" + GAP + r")?v?\s*2(?![0-9])",
    # "General Public License v2.0", "... Licence, version 2", "... License (version 2"
    r"General" + GAP + "Public" + GAP + LIC + PUNCT + r"(?:v|version" + GAP + r")\s*2(?![0-9])",
    r"version" + GAP + "2" + GAP + "of" + GAP + "the" + GAP + "(?:GNU|" + LIC + ")",
    r"Version" + GAP + "2," + GAP + "June" + GAP + "1991",
    # the FSF's postal addresses of the GPL v2 notice (the v3 notice has none)
    r"51" + GAP + "Franklin|675" + GAP + "Mass|59" + GAP + "Temple" + GAP + "Place",
    # GPL v2's warranty sections (v3: 15 and 16)
    r"GPL[\s\S]{0,80}?sections?\s+11\s*(?:-|and)\s*12",
    r"General" + GAP + "Public" + GAP + LIC + r"[\s\S]{0,80}?sections?\s+11\s*(?:-|and)\s*12",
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
# --- "earlier releases were GPL-2.0-or-later": only in these documents, and only with the releases named ---
EARLIER_FILES = ["CHANGELOG.md", "README.md", "CREDITS.md", "docs/USER-GUIDE.md", "docs/GLOSSARY.md",
                 "docs/html/SRS-User-Guide.html", "docs/SRS-User-Guide.pdf", "packaging/debian/copyright",
                 "packaging/release-notes/v3.*.md"]
EARLIER = (r"2\.7(?:\.0)?\s+and\s+(?:all\s+)?earlier\s+releases\s+were\s+(?:published\s+under\s+)?GPL"
           r"|releases\s+up\s+to\s+2\.7\s+were\s+GPL")
# --- allowed matches: (file pattern, pattern for the line of the match, reason) ---
ALLOW = [(f, EARLIER, "says that SRS 2.7 and earlier releases were GPL-2.0-or-later") for f in EARLIER_FILES] + [
    ("CREDITS.md", r"hwdata|PCI ID Repository|Linux USB ID list", "licence of the hwdata / pci.ids / usb.ids / pnp.ids lists (not part of SRS)"),
    ("CREDITS.md", r"Zstandard", "licence of the system's Zstandard library (loaded at run time, not shipped)"),
    ("CREDITS.md", r"s-tui|stress by Amos Waterland", "licence of s-tui / stress (ideas only, no code copied)"),
    ("CREDITS.md", r"memtest86\+|ryzen_smu", "licence of memtest86+ (facts only) / the ryzen_smu driver (not shipped)"),
    ("CREDITS.md", r"Linux kernel's amdgpu driver", "licence of the Linux kernel (facts only: file formats and message wording, no code copied)"),
    ("CREDITS.md", r"The Linux kernel source \(|NVIDIA's open GPU kernel modules", "licence of the Linux kernel / NVIDIA's open kernel modules (3.1: read for the explanations' message texts; facts only, no code copied)"),
    ("CREDITS.md", r"QTuxTimings|TuxTimings", "licence of the TuxTimings kernel module (facts only, never loaded or shipped by SRS)"),
    ("CREDITS.md", r"^\| zenthusiast by linuxxxer", "licence of zenthusiast (4.0 chain D: limit units and PM-table positions as a second source; facts only, no code copied)"),
    ("CREDITS.md", r"^\| The Linux kernel source and documentation \(", "licence of the Linux kernel (4.0 chain D: what the cpufreq / amd_pstate files mean; facts only, no code copied)"),
    ("CREDITS.md", r"Linux System Audit|\bLSA\b", "Cache & Memory engine from LSA, the author's own GPL-2.0-or-later project"),
    ("CHANGELOG.md", r"Linux System Audit|\bLSA\b", "Cache & Memory engine from LSA, in the 3.0 entry"),
    ("EVIDENCE.md", r"Linux System\s+Audit|\(LSA\)|\bLSA\b", "provenance of the Cache & Memory engine (LSA, GPL-2.0-or-later)"),
    ("bench_cachemem.c", r"\bLSA\b|Linux System Audit", "provenance notice of the LSA engine, kept as it came"),
    ("gui.c", r"hwdata pci\.ids", "licence of hwdata's pci.ids / usb.ids, shown in the Windows About text"),
    ("lists.c", r"pci\.ids|usb\.ids|hwdata", "licence of the downloadable hardware lists"),
    ("packaging/debian/copyright", r"\bLSA\b|Linux System Audit", "provenance of the LSA engine"),
]
# generated guide files have their own line breaks: look at the text around the match, not at its line
GENERATED = ["docs/html/*", "docs/*.pdf"]
WINDOW = 120

# --- places that must name the new licence, and notices of other people's work that must stay ---
SPDX = r"GPL-3\.0-or-later"
OWN_LINE = (r"SRS is Copyright \(C\) 2026 by Eugene Flanagin\. Licensed under the GNU General Public License v3\.0 or\s+later"
            r" \(GPL-3\.0-or-later\)\.")
MAN_SEC = r"^\.SH COPYRIGHT\n[^\n]*GPL\\-3\.0\\-or\\-later"
UMIO = r"MIT licence, Copyright \(c\) 2023 Umio Yasuno"
# the credit to jpietek in the files derived from PenguinBurner by way of Tux Burner (RTM review L73); a C comment may
# break the line anywhere ("by\n * jpietek")
_J = r"(?:\s+\*)?\s+"
JPIETEK = _J.join(["fork", "of", "PenguinBurner", "by", "jpietek"])
# the three files ported from PenguinBurner's daemon are GPL-3.0-only (the owner's decision of 2026-11-28, RTM review
# L71: the strictest label of PenguinBurner 0.8.3's daemon, its burnerd/Cargo.toml); every other file of SRS is
# GPL-3.0-or-later, so no other file may say GPL-3.0-only of itself
ONLY_FILES = ("srs_burnerd.c", "burnerd_req.c", "burnerd_api.c")
SPDX_ONLY = r"\A/\* SPDX-License-Identifier: GPL-3\.0-only \*/\n"
ONLY_HEADER = r"SRS\s+is\s+Copyright\s+\(C\)\s+2026\s+by\s+Eugene\s+Flanagin\.\s+Licensed\s+under\s+GPL-3\.0-only\s+\(this\s+file;"
ONLY_ELSEWHERE = re.compile(r"SPDX-License-Identifier:\s*GPL-3\.0-only|Licensed\s+under\s+GPL-3\.0-only\s+\(this\s+file")
REQUIRED = [
    ("README.md", OWN_LINE, "copyright line"),
    ("CREDITS.md", OWN_LINE, "copyright line"),
    ("packaging/arch/PKGBUILD", r"^license=\('GPL-3\.0-or-later' 'GPL-3\.0-only'[ )]", "license= (GPL-3.0-or-later, and GPL-3.0-only for three files)"),
    ("packaging/rpm/srs-sysinfo.spec", r"^License:\s+GPL-3\.0-or-later AND GPL-3\.0-only( AND |$)", "License: (GPL-3.0-or-later AND GPL-3.0-only ...)"),
    ("packaging/debian/copyright", r"^Files: \*\nCopyright: [^\n]*\nLicense: GPL-3\+$", "Files: * stanza"),
    ("packaging/debian/copyright", r"common-licenses/GPL-3\b", "path of the licence text"),
    # (3.0 release prep L3, the assistant's call queued for the owner: the AppImage, Flatpak and snap ship no srs-burnerd, so
    # no GPL-3.0-only part, but they do ship the MIT, 0BSD and CC-BY-4.0 parts - the full expression of what they contain)
    ("packaging/appimage/io.github.eugenesflanagin_spec.srs_sysinfo.metainfo.xml",
     r"<project_license>GPL-3\.0-or-later AND MIT AND 0BSD AND CC-BY-4\.0</project_license>", "project_license"),
    ("sec_siv.c", r'"Licensed under"[^\n]*GPL-3\.0-or-later', "About text"),
    ("cli.c", r"--version[^\n]*" + SPDX, "--version text"),
    ("cli.c", r"GNU GPL v3", "risk notice of the load tests"),
    ("power.c", r"General Public License v3\.0 or later", "Power & Cost notice"),
    ("srs.rc", r'"LegalCopyright"[^\n]*' + SPDX, "Windows version resource"),
    ("packaging/man/srs-gui.1", r"GNU GPL v3", "risk notice in the man page"),
    ("packaging/man/srs-gui.1", MAN_SEC, "COPYRIGHT section"),
    ("packaging/man/sysreport-search.1", MAN_SEC, "COPYRIGHT section"),
    ("packaging/man/srs-root.1", MAN_SEC, "COPYRIGHT section"),
    ("packaging/man/srs-sysreport.1", MAN_SEC, "COPYRIGHT section"),
    ("packaging/INSTALL.txt.in", r"\(GPL-3\.0-or-later\)", "licence line of the tarball's INSTALL.txt"),
    # the store packaging (3.0, from the VM / sandbox notice branch): the snap's own licence field, and the Flatpak
    # puts the licence text where Flathub wants it (its metainfo is the AppImage's one above)
    ("snap/snapcraft.yaml", r"^license: GPL-3\.0-or-later AND MIT AND 0BSD AND CC-BY-4\.0$", "license: of the snap"),
    ("packaging/flatpak/io.github.eugenesflanagin_spec.srs_sysinfo.yml",
     r'install -Dm644 LICENSE "\$\{FLATPAK_DEST\}/share/licenses/\$\{FLATPAK_ID\}/LICENSE"', "licence text in the Flatpak"),
    ("docs/CLI-REFERENCE.md", SPDX, "--version example"),
    ("docs/USER-GUIDE.md", SPDX, "About section"),
    # notices of other people's work: they stay as they are
    ("ir.c", r"Copyright \(c\) 2024, Přemysl Eric Janouch <p@janouch\.name>", "elksmart-comm copyright line (0BSD)"),
    ("ir.c", r"Permission to use, copy, modify, and/or distribute this software for any\s+\*\s+purpose with or without fee is hereby granted\.",
     "elksmart-comm 0BSD permission text"),
    ("ir.c", r"THE SOFTWARE IS PROVIDED \"AS IS\" AND THE AUTHOR DISCLAIMS ALL WARRANTIES", "elksmart-comm 0BSD disclaimer"),
    ("gpu_top.c", UMIO, "amdgpu_top credit (MIT)"),
    ("gpu_top_amd.c", UMIO, "amdgpu_top credit (MIT)"),
    ("gpu_top_gui.c", UMIO, "amdgpu_top credit (MIT)"),
    ("gpu_top.h", UMIO, "amdgpu_top credit (MIT)"),
    ("gpu_top_int.h", UMIO, "amdgpu_top credit (MIT)"),
    ("bench_cachemem.c", r"Linux System Audit \(LSA\) 0\.2\.0, the same author's\s+\*\s+GPL-2\.0-or-later project", "LSA provenance notice"),
    ("CREDITS.md", r"### MIT licence - amdgpu_top[^\n]*\n(?:[^\n]*\n){1,4}?Copyright \(c\) 2023 Umio Yasuno", "MIT licence text of amdgpu_top"),
    ("CREDITS.md", r"### 0BSD licence - elksmart-comm", "0BSD licence text of elksmart-comm"),
    ("CREDITS.md", r"GPL-2\.0-or-later \(LSA\); in SRS under GPL-3\.0-or-later", "licence column of the Cache & Memory row"),
    # PenguinBurner by jpietek (by way of Tux Burner): the ported service files and the ones based on Tux Burner keep the
    # credit in their headers; CREDITS has the row, debian/copyright the stanza of the ported files
    ("srs_burnerd.c", JPIETEK, "PenguinBurner / jpietek credit (ported from server.rs)"),
    ("burnerd_req.c", JPIETEK, "PenguinBurner / jpietek credit (ported from api.rs)"),
    ("burnerd_api.c", JPIETEK, "PenguinBurner / jpietek credit (ported from api.rs / gpu_rpc.rs)"),
    ("burnerd_write.c", JPIETEK, "PenguinBurner / jpietek credit (based on Tux Burner)"),
    ("burner_plan.c", JPIETEK, "PenguinBurner / jpietek credit (based on Tux Burner)"),
    ("gpu_tune_run.c", JPIETEK, "PenguinBurner / jpietek credit (based on Tux Burner)"),
    ("burner_search.c", JPIETEK, "PenguinBurner / jpietek credit (based on Tux Burner)"),
    ("CREDITS.md", r"^\| Tux Burner by Eugene Flanagin [^\n]*a fork of PenguinBurner by jpietek \(<https://github\.com/jpietek/PenguinBurner>\)",
     "the Tux Burner / PenguinBurner row"),
    ("packaging/debian/copyright", r"^Files: srs_burnerd\.c burnerd_req\.c burnerd_api\.c\nCopyright: jpietek and the PenguinBurner contributors",
     "stanza of the files ported from PenguinBurner"),
    # L71: those three files are GPL-3.0-only, and every place that gives SRS's licence says so
    ("srs_burnerd.c", SPDX_ONLY, "SPDX line GPL-3.0-only (first line)"),
    ("burnerd_req.c", SPDX_ONLY, "SPDX line GPL-3.0-only (first line)"),
    ("burnerd_api.c", SPDX_ONLY, "SPDX line GPL-3.0-only (first line)"),
    ("srs_burnerd.c", ONLY_HEADER, "copyright line with GPL-3.0-only (this file)"),
    ("burnerd_req.c", ONLY_HEADER, "copyright line with GPL-3.0-only (this file)"),
    ("burnerd_api.c", ONLY_HEADER, "copyright line with GPL-3.0-only (this file)"),
    ("packaging/debian/copyright", r"^Files: srs_burnerd\.c burnerd_req\.c burnerd_api\.c\n(?:[^\n]*\n){0,3}?License: GPL-3$",
     "License: GPL-3 (version 3 only) in the stanza of the ported files"),
    ("packaging/debian/copyright", r"^License: GPL-3\n This program[^\n]*\n[^\n]*\n the Free Software Foundation, version 3 of the License\.$",
     "the GPL-3 (version 3 only) licence paragraph"),
    ("CREDITS.md", r"\*\*`srs_burnerd\.c`, `burnerd_req\.c` and `burnerd_api\.c` are GPL-3\.0-only\*\*", "GPL-3.0-only of the three ported files"),
    ("CREDITS.md", r"^Three files of SRS's GPU service `srs-burnerd` \(`srs_burnerd\.c`, `burnerd_req\.c`, `burnerd_api\.c`\) are \*\*GPL-3\.0-only\*\*",
     "the GPL-3.0-only sentence under the copyright line"),
    ("README.md", r"^Three files of SRS's GPU service `srs-burnerd` \(`srs_burnerd\.c`, `burnerd_req\.c`, `burnerd_api\.c`\) are \*\*GPL-3\.0-only\*\*",
     "the GPL-3.0-only sentence of the Licence section"),
    ("packaging/man/srs-burnerd.8", r"^SRS is Copyright \(C\) 2026 by Eugene Flanagin\. Licensed under GPL-3\.0-or-later, except three files of this\n"
     r"program \(srs_burnerd\.c, burnerd_req\.c, burnerd_api\.c\), which are GPL-3\.0-only", "COPYRIGHT section: the three GPL-3.0-only files"),
]
# sha256 of the FSF's gpl-3.0.txt (the current text with https links, and the older one with http links)
GPL3_SHA256 = {
    "3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986",
    "8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903",
}
OWN_HEADER = re.compile(r"SRS\s+is\s+Copyright\s+\(C\)\s+2026\s+by\s+Eugene\s+Flanagin\.\s+Licensed\s+under\s+"
                        r"(?!GPL-3\.0-or-later\b|the\s+GNU\s+General\s+Public\s+License\s+v3\.0\s+or\s+later\s+\(GPL\\?-3\.0\\?-or\\?-later\))")


def tracked_files():
    try:  # tracked files plus new files that git does not ignore
        out = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
                             capture_output=True, check=True).stdout
        files = sorted({f for f in out.decode("utf-8").split("\0") if f})
        if files:
            return files
    except (OSError, subprocess.CalledProcessError):
        pass
    files = []  # a source tarball: no git, walk the tree
    for d, dirs, names in os.walk(ROOT):
        dirs[:] = [x for x in dirs if x not in (".git", "dist", ".claude", "debian", "pkg", "src")]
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
        if r.returncode:
            return None
        # a page break is layout, not text: drop the page footers and form feeds, so a sentence that runs onto the
        # next page reads as one (3.0: the --version example in the CLI reference broke at a page end)
        t = r.stdout.decode("utf-8", "replace").replace("\f", "")
        return re.sub(r"(?m)^[ \t]*SRS User Guide \u00b7 page \d+[ \t]*\n", "", t)
    try:
        data = p.read_bytes()
    except OSError:
        return None
    if b"\0" in data[:8192]:
        return None  # binary
    return data.decode("utf-8", "replace")


def scan(rel, text):
    """-> (bad, allowed): lists of (file, line, match, line text, reason)"""
    bad, allowed = [], []
    if fits(rel, [p for p, _ in SKIP_FILES]):
        return bad, allowed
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
    # GPL-3.0-only of a file itself: only the three files ported from PenguinBurner's daemon (L71)
    if rel not in ONLY_FILES:
        for m in ONLY_ELSEWHERE.finditer(text, 0, end):
            line_no = text.count("\n", 0, m.start()) + 1
            bad.append((rel, line_no, "GPL-3.0-only outside srs_burnerd.c, burnerd_req.c and burnerd_api.c", " ".join(m.group(0).split())[:150], None))
    # an SRS header line that names another licence than GPL-3.0-or-later
    for m in OWN_HEADER.finditer(text, 0, end):
        if rel in ONLY_FILES and re.match(r"GPL-3\.0-only\s+\(this\s+file;", text[m.end():]):
            continue
        line_no = text.count("\n", 0, m.start()) + 1
        a = text.rfind("\n", 0, m.start()) + 1
        b = text.find("\n", m.end())
        if (rel, line_no) not in [x[:2] for x in bad]:
            bad.append((rel, line_no, "SRS header without GPL-3.0-or-later", " ".join(text[a:b].split())[:150], None))
    return bad, allowed


def required_missing(override=None):
    """override: {file: text} used instead of the file on disk (self-test)"""
    override = override or {}
    missing = []
    for rel, rx, what in REQUIRED:
        p = ROOT / rel
        text = override.get(rel)
        if text is None:
            text = p.read_text(encoding="utf-8", errors="replace") if p.is_file() else None
        if text is None or not re.search(rx, text, re.M):
            missing.append("%s: %s not found (expected /%s/)" % (rel, what, rx))
    lic = ROOT / "LICENSE"
    if not lic.is_file():
        missing.append("LICENSE: missing")
    else:
        digest = hashlib.sha256(lic.read_bytes()).hexdigest()
        if digest not in GPL3_SHA256:
            missing.append("LICENSE: not the FSF's GPL v3 text (sha256 %s)" % digest)
    return missing


# --- self-test: known mistakes; every one must be reported ---
def _append(s):
    return lambda t: t + "\n" + s + "\n"


def _replace(old, new):
    def f(t):
        if old not in t:
            raise ValueError("self-test text %r not in the file" % old)
        return t.replace(old, new, 1)
    return f


MUTATIONS = [
    # (what, file, change, "stale" or "missing")
    ("British spelling: General Public Licence v2", "README.md", _append("SRS is under the GNU General Public Licence v2.0 or later."), "stale"),
    ("British spelling: version 2 of the Licence", "cli.c", _append("/* either version 2 of the Licence, or any later version */"), "stale"),
    ("GNU GPL, version 2", "cli.c", _append("/* see the GNU GPL, version 2 */"), "stale"),
    ("GPL (version 2", "docs/USER-GUIDE.md", _append("SRS is free software (GPL (version 2 or later))."), "stale"),
    ("FSF notice wrapped in a C comment", "perf_data.c",
     _append("/* it under the terms of the GNU General Public License as published by\n * the Free Software Foundation; either version 2\n * of the License, or (at your option) any later version. */"), "stale"),
    ("FSF notice wrapped in a # comment", "tests/fake-systemctl.sh", _append("# the GNU General Public\n# License, version\n# 2 or later"), "stale"),
    ("FSF notice wrapped in a // comment", "gui_ir.c", _append("// either version 2\n// of the License"), "stale"),
    ("old FSF address: 51 Franklin", "power.c", _append("/* 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA */"), "stale"),
    ("old FSF address: 675 Mass Ave", "srs-root.sh", _append("# 675 Mass Ave, Cambridge, MA 02139, USA"), "stale"),
    ("old FSF address: 59 Temple Place", "Makefile", _append("# 59 Temple Place, Suite 330, Boston"), "stale"),
    ("\"stays under it\" without naming the releases", "README.md", _append("SRS is GPL-2.0-or-later and stays under it."), "stale"),
    ("\"earlier\" in a source file", "power.c", _append("/* GPL-2.0-or-later, as in earlier files */"), "stale"),
    ("\"earlier releases\" sentence in a source file", "cli.c", _append("/* SRS 2.7 and earlier releases were GPL-2.0-or-later */"), "stale"),
    ("old SRS header line", "perf_view.c", _replace("Licensed under GPL-3.0-or-later", "Licensed under GPL-2.0-or-later"), "stale"),
    ("old section numbers after v3.0", "power.c", _replace("\"sections 15-16)", "\"sections 11-12)"), "stale"),
    ("old About line in the HTML guide", "docs/html/SRS-User-Guide.html", _replace("\"Licensed under\" GPL-3.0-or-later", "\"Licensed under\" GPL-2.0-or-later"), "stale"),
    ("old package licence (Arch)", "packaging/arch/PKGBUILD", _replace("license=('GPL-3.0-or-later'", "license=('GPL-2.0-or-later'"), "stale"),
    ("0BSD permission text removed from ir.c", "ir.c", _replace("purpose with or without fee is hereby granted.", "purpose."), "missing"),
    ("elksmart-comm copyright line removed from ir.c", "ir.c", _replace("Copyright (c) 2024, Přemysl Eric Janouch", "Copyright (c) 2024"), "missing"),
    ("amdgpu_top credit changed in gpu_top.c", "gpu_top.c", _replace("MIT licence, Copyright (c) 2023 Umio Yasuno", "Copyright (c) 2023 Umio Yasuno"), "missing"),
    ("amdgpu_top credit removed from gpu_top_amd.c", "gpu_top_amd.c", _replace("MIT licence, Copyright (c) 2023 Umio Yasuno", "GPL-3.0-or-later"), "missing"),
    ("LSA notice relicensed in bench_cachemem.c", "bench_cachemem.c", _replace("GPL-2.0-or-later project", "GPL-3.0-or-later project"), "missing"),
    ("About text without the licence", "sec_siv.c", _replace("(GPL-3.0-or-later)", ""), "missing"),
    ("old snap licence", "snap/snapcraft.yaml", _replace("license: GPL-3.0-or-later", "license: GPL-2.0-or-later"), "stale"),
    ("snap licence changed to another one", "snap/snapcraft.yaml", _replace("license: GPL-3.0-or-later", "license: MIT"), "missing"),
    ("AppStream licence without the third-party parts", "packaging/appimage/io.github.eugenesflanagin_spec.srs_sysinfo.metainfo.xml",
     _replace(" AND MIT AND 0BSD AND CC-BY-4.0</project_license>", "</project_license>"), "missing"),
    ("snap licence without the third-party parts", "snap/snapcraft.yaml", _replace(" AND MIT AND 0BSD AND CC-BY-4.0", ""), "missing"),
    ("GPL v2 named in the Flatpak manifest", "packaging/flatpak/io.github.eugenesflanagin_spec.srs_sysinfo.yml",
     _append("# SRS is licensed under GPL-2.0-or-later"), "stale"),
    ("Flatpak without the licence text", "packaging/flatpak/io.github.eugenesflanagin_spec.srs_sysinfo.yml",
     _replace("install -Dm644 LICENSE", "install -Dm644 README.md"), "missing"),
    ("old licence in the store workflow", ".github/workflows/release.yml", _append("# snap licence: GPLv2 or later"), "stale"),
    ("old SRS header line in runenv.c", "runenv.c", _replace("Licensed under GPL-3.0-or-later", "Licensed under GPL-2.0-or-later"), "stale"),
    ("jpietek credit removed from srs_burnerd.c", "srs_burnerd.c", _replace("a fork of PenguinBurner by jpietek", "a fork"), "missing"),
    ("jpietek credit removed from burner_search.c (a credit broken over two lines)", "burner_search.c",
     _replace("PenguinBurner by jpietek", "PenguinBurner"), "missing"),
    ("PenguinBurner stanza removed from debian/copyright", "packaging/debian/copyright",
     _replace("Copyright: jpietek and the PenguinBurner contributors", "Copyright: 2026 Eugene Flanagin"), "missing"),
    ("SPDX line of a ported file set to or-later", "srs_burnerd.c",
     _replace("SPDX-License-Identifier: GPL-3.0-only", "SPDX-License-Identifier: GPL-3.0-or-later"), "missing"),
    ("copyright line of a ported file set to or-later", "burnerd_api.c",
     _replace("Licensed under GPL-3.0-only (this file;", "Licensed under GPL-3.0-or-later (this file;"), "missing"),
    ("GPL-3.0-only claimed by another file", "runenv.c", _append("/* SPDX-License-Identifier: GPL-3.0-only */"), "stale"),
    ("Arch package without GPL-3.0-only", "packaging/arch/PKGBUILD", _replace("'GPL-3.0-or-later' 'GPL-3.0-only'", "'GPL-3.0-or-later'"), "missing"),
    ("RPM package without GPL-3.0-only", "packaging/rpm/srs-sysinfo.spec",
     _replace("GPL-3.0-or-later AND GPL-3.0-only AND", "GPL-3.0-or-later AND"), "missing"),
    ("ported files' Debian stanza as GPL-3+", "packaging/debian/copyright",
     _replace("License: GPL-3\nComment: These three files", "License: GPL-3+\nComment: These three files"), "missing"),
]


def self_test():
    failed = 0
    for what, rel, change, kind in MUTATIONS:
        p = ROOT / rel
        if not p.is_file():
            print("SELF-TEST FAIL  %s: %s is missing" % (what, rel)); failed += 1; continue
        clean = p.read_text(encoding="utf-8", errors="replace")
        try:
            text = change(clean)
        except ValueError as e:
            print("SELF-TEST FAIL  %s: %s" % (what, e)); failed += 1; continue
        if kind == "stale":
            before, after = len(scan(rel, clean)[0]), len(scan(rel, text)[0])
        else:
            before, after = len(required_missing()), len(required_missing({rel: text}))
        if after > before:
            print("self-test ok    %s (%s) is reported" % (what, rel))
        else:
            print("SELF-TEST FAIL  %s (%s) is NOT reported" % (what, rel)); failed += 1
    print("check-licence self-test: %d mistakes tried, %d not caught" % (len(MUTATIONS), failed))
    return 1 if failed else 0


def main():
    if "--self-test" in sys.argv[1:]:
        return self_test()
    show = "--list" in sys.argv[1:]
    bad, allowed, skipped_pdf = [], [], False
    files = tracked_files()
    for rel in files:
        if not (ROOT / rel).is_file() or fits(rel, [p for p, _ in SKIP_FILES]):
            continue  # deleted in the working tree, or not scanned
        text = read_text(rel)
        if text is None:
            skipped_pdf |= rel.endswith(".pdf")
            continue
        b, a = scan(rel, text)
        bad += b
        allowed += a
    missing = required_missing()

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
