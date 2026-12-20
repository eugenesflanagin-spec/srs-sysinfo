#!/usr/bin/env bash
# tests/burnerd-unit-test.sh - srs-burnerd.service.in after SRS 4.0 chain C, task 10 (msr_read through descriptors systemd opens):
#   - 256 lines OpenFile=/dev/cpu/N/msr:msrN:read-only,graceful (N = 0 .. 255), nothing else opened that way;
#   - 4.2.2: PrivateDevices=no + DevicePolicy=closed and CapabilityBoundingSet=CAP_SYS_ADMIN (the author's decision of 2026-12-18; 3.2 to 4.2.1 had PrivateDevices=yes and no capability); AmbientCapabilities= stays empty;
#   - the ryzen_smu smn file writable (task 9), no msr path in ReadWritePaths= or ReadOnlyPaths=;
#   - exactly two DeviceAllow= lines, "char-cpu/msr r" and (4.2.2) "char-nvme r" (read only, no "w", no other device); ReadOnlyPaths=/dev and NoExecPaths=/dev present;
#   - Wants=modprobe@msr.service and After=modprobe@msr.service in [Unit] (ruling C1-4: systemd drops a DeviceAllow=char-<group>
#     whose group is not in /proc/devices when the unit starts, so msr is loaded first);
#   - 3.2's comment sentence carries "smn: see the umc_read block below" (F14);
#   - 4.3 (task 22): a fourth SystemCallFilter= line denies setns, unshare, io_uring_*, userfaultfd, process_vm_readv/writev and
#     name_to_handle_at (in the never-list below), and every system call the unit names is known to the local systemd-analyze;
#   - systemd-analyze verify clean, and systemd-analyze security --offline exposure not above 1.6 (4.2.2: measured with CAP_SYS_ADMIN, the author's decision of 2026-12-18; was 1.1) (each when present;
#     both run on a scratch copy with @LIBDIR@ filled in and ExecStart= pointing at a scratch program - nothing is installed,
#     started or reloaded, the real system's units are not touched).
#
#   tests/burnerd-unit-test.sh [SRS-BURNERD]   (SRS-BURNERD: a built program for ExecStart=, so verify finds an executable)
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
UNIT=$HERE/../srs-burnerd.service.in
BIN=${1:-}
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsu.XXXXXX") || exit 2
trap 'rm -rf "$TMP"' EXIT

echo "== srs-burnerd.service.in (task 10)"
python3 -I - "$UNIT" <<'PY' && ok "the unit's lines: 256 read-only OpenFile= msr lines, only CAP_SYS_ADMIN (4.2.2), PrivateDevices=no with DevicePolicy=closed, DeviceAllow=char-cpu/msr r and char-nvme r, modprobe@msr first, smn writable and no msr path writable, F14's sentence" || bad "the unit's lines"
import re, sys
t = open(sys.argv[1]).read()
lines = t.splitlines()
sect, where = None, {}
for l in lines:
    if l.startswith("[") and l.endswith("]"):
        sect = l
    elif l and not l.startswith("#"):
        where.setdefault(l, sect)
def keys(k):
    return [l for l in lines if l.startswith(k + "=")]
def check(c, m):
    if not c:
        print("        " + m)
        sys.exit(1)
of = keys("OpenFile")
check(of == ["OpenFile=/dev/cpu/%d/msr:msr%d:read-only,graceful" % (n, n) for n in range(256)], "OpenFile= lines: %d, not the 256 expected" % len(of))
check(all(where[l] == "[Service]" for l in of), "OpenFile= outside [Service]")
# 4.2.2 (the author's decision of 2026-12-18): CAP_SYS_ADMIN, and only it, for the NVMe Get Features read; the devices are closed, not private
check(keys("PrivateDevices") == ["PrivateDevices=no"], "PrivateDevices=no changed")
check(keys("DevicePolicy") == ["DevicePolicy=closed"], "DevicePolicy=closed changed")
# 4.2.2 (the author's decision of 2026-12-18): PrivateDevices=yes used to give the service a read-only /dev; the line below keeps that
check("ReadOnlyPaths=/dev" in keys("ReadOnlyPaths"), "ReadOnlyPaths=/dev is missing (the host's /dev must be read-only for the service)")
check("NoExecPaths=/dev" in keys("NoExecPaths"), "NoExecPaths=/dev is missing")
check(where["ReadOnlyPaths=/dev"] == "[Service]" and where["NoExecPaths=/dev"] == "[Service]", "ReadOnlyPaths=/dev / NoExecPaths=/dev outside [Service]")
check(keys("CapabilityBoundingSet") == ["CapabilityBoundingSet=CAP_SYS_ADMIN"], "CapabilityBoundingSet= is not exactly CAP_SYS_ADMIN")
check(keys("AmbientCapabilities") == ["AmbientCapabilities="], "AmbientCapabilities= not empty")
check(keys("NoNewPrivileges") == ["NoNewPrivileges=yes"], "NoNewPrivileges=yes changed")
check(keys("DeviceAllow") == ["DeviceAllow=char-cpu/msr r", "DeviceAllow=char-nvme r"], "DeviceAllow=: %r" % keys("DeviceAllow"))
check(where["DeviceAllow=char-cpu/msr r"] == "[Service]", "DeviceAllow= outside [Service]")
check(keys("Wants") == ["Wants=modprobe@msr.service"] and where["Wants=modprobe@msr.service"] == "[Unit]", "Wants=modprobe@msr.service in [Unit]")
check("After=modprobe@msr.service" in keys("After") and where["After=modprobe@msr.service"] == "[Unit]", "After=modprobe@msr.service in [Unit]")
check("After=srs-burnerd.socket lactd.service" in keys("After"), "3.2's After= line changed")
rw = " ".join(l.split("=", 1)[1] for l in keys("ReadWritePaths"))
check("-/sys/kernel/ryzen_smu_drv/smn" in rw.split(), "smn not writable")
check(not [w for w in rw.split() if w.lstrip("-").startswith("/dev") or "msr" in w], "an msr or /dev path in ReadWritePaths=")
ro = " ".join(l.split("=", 1)[1] for l in keys("ReadOnlyPaths"))
check("msr" not in ro, "an msr path in ReadOnlyPaths=")
check(not any(k.startswith(("AmbientCapabilities=CAP",)) or (k.startswith("CapabilityBoundingSet=CAP") and k != "CapabilityBoundingSet=CAP_SYS_ADMIN") for k in lines), "a capability beyond CAP_SYS_ADMIN")
check(not re.search(r"(?m)^(ProtectKernelModules=no|DevicePolicy=auto|DevicePolicy=strict)", t), "a loosened line")
# the lines CAP_SYS_ADMIN's sandbox depends on (see the unit's TRIPWIRE comment): the system call filter, namespaces, no-new-privileges
# 4.3 (task 22): the fourth line denies the namespace, io_uring, cross-process memory, userfaultfd and file-handle calls
check(keys("SystemCallFilter") == ["SystemCallFilter=@system-service", "SystemCallFilter=~@privileged @resources", "SystemCallFilter=~@keyring open_tree",
                                   "SystemCallFilter=~setns unshare io_uring_setup io_uring_enter io_uring_register userfaultfd process_vm_readv process_vm_writev name_to_handle_at"],
      "the system call filter changed: %r" % keys("SystemCallFilter"))
# follow-up N1: name no system call that libseccomp 2.5 (Ubuntu 24.04, Debian 12) does not know - systemd would warn "not known,
# ignoring" at every daemon-reload. open_tree_attr (Linux 6.15) and the other new ones stay blocked: they are not in @system-service
too_new = {"open_tree_attr", "listmount", "statmount", "mseal", "setxattrat", "getxattrat", "listxattrat", "removexattrat",
           "lsm_get_self_attr", "lsm_set_self_attr", "lsm_list_modules", "uretprobe", "file_getattr", "file_setattr"}
named = {w.lstrip("~") for k in keys("SystemCallFilter") for w in k.split("=", 1)[1].split() if not w.lstrip("~").startswith("@")}
check(not (named & too_new), "a system call too new for libseccomp 2.5 named in the filter: %s" % sorted(named & too_new))
check(not any("@mount" in k or "@module" in k for k in keys("SystemCallFilter")), "@mount / @module in the system call filter")
check(keys("RestrictNamespaces") == ["RestrictNamespaces=yes"] and keys("ProtectKernelModules") == ["ProtectKernelModules=yes"] and not keys("User"), "RestrictNamespaces / ProtectKernelModules / User=")
check("pm_table stay read-only; smn: see the umc_read block below." in t, "F14's sentence")
check(all(l.split("=", 1)[1].split()[1:] == ["r"] for l in keys("DeviceAllow")), "DeviceAllow= with an access other than r (no w, no m)")
PY

# fix round 1 (integrator ruling; the PLATYPUS rule 12-06, contract AM-5): no RAPL energy MSR 0xC0010299 - 0xC001029B is read by
# srs-root.sh or by the service. srs-root.sh may name them only in comments; the service's sources not at all; cpu_hwread.c only
# in its denied table (the lines say RAPL)
SRC=$HERE/..
r=$(grep -n -i -E '0xC001029[9AB]' "$SRC/srs-root.sh" | grep -v -E '^[0-9]+:[[:space:]]*#')
[ -z "$r" ] && ok "srs-root.sh reads no RAPL MSR (0xC0010299 .. 0xC001029B only in comments)" || { bad "srs-root.sh names a RAPL MSR outside a comment"; echo "$r"; }
r=$(grep -n -i -E '0xC001029[9AB]' "$SRC"/srs_burnerd.c "$SRC"/burnerd_*.c "$SRC"/burnerd_*.h "$SRC"/cpu_hwread_client.c 2>/dev/null)
[ -z "$r" ] && ok "the service and the client name no RAPL MSR" || { bad "a RAPL MSR in the service or the client"; echo "$r"; }
r=$(grep -n -i -E '0xC001029[9AB]' "$SRC/cpu_hwread.c" "$SRC/cpu_hwread.h" | grep -v RAPL)
[ -z "$r" ] && ok "cpu_hwread.c/.h name the RAPL MSRs only on their denied lines" || { bad "a RAPL MSR outside the denied list"; echo "$r"; }

# review M-8: `srs-root --ec-sys status` takes srs-root's lock before it looks at (and maybe removes) a stale marker, as load / unload do
python3 -I - "$SRC/srs-root.sh" <<'PY' && ok "srs-root --ec-sys status takes the lock before it can remove a stale marker" || bad "srs-root --ec-sys status removes a stale marker without srs-root's lock"
import re, sys
t = open(sys.argv[1]).read()
m = re.search(r"\n    status\)\n(.*?)\n      exit 0 ;;", t, re.S)
if not m: sys.exit(1)
b = m.group(1)
li = b.find("lock 30")
ls = b.find("$(ec_state)")
sys.exit(0 if 0 <= li < ls else 1)
PY

V=$(command -v systemd-analyze 2>/dev/null)
# final review I1: the system calls the unit's filter really allows, expanded from systemd's own group lists (the groups change
# between systemd versions: @file-system holds open_tree, which with CAP_SYS_ADMIN could clone /proc without its read-only
# children). None of the mount, keyring, module, namespace-root or kernel-replacing calls may be in the expanded set
if [ -n "$V" ]; then
    python3 -I - "$UNIT" "$V" >"$TMP/sc.out" 2>&1 <<'PY'
import re, subprocess, sys
unit, sa = sys.argv[1], sys.argv[2]
# systemd 255 (Ubuntu 24.04) puts a colour reset (ESC[0m) in front of every nested group name even when not on a terminal,
# so "@aio" arrives as "\x1b[0m@aio"; strip colour codes or the groups are not expanded (57 calls instead of 300+)
ansi = re.compile(r"\x1b\[[0-9;]*m")
cache = {}
def members(g):
    if g not in cache:
        out = subprocess.run([sa, "syscall-filter", "--no-pager", g], capture_output=True, text=True, timeout=60).stdout.splitlines()
        s = set()
        cache[g] = s
        for l in out[1:]:
            l = ansi.sub("", l).strip()
            if not l or l.startswith("#"): continue
            s |= members(l) if l.startswith("@") else {l}
    return cache[g]
# 4.3 (task 22, Review Focus 14): every system call the unit names must be known to this systemd - an older systemd (CI's 255,
# libseccomp 2.5) logs "Failed to parse system call, ignoring" for a name it does not know, so such names stay out of the line
known = members("@known")
if len(known) < 300:   # no @known group (systemd older than 247): every name in any of its groups instead
    full = subprocess.run([sa, "syscall-filter", "--no-pager"], capture_output=True, text=True, timeout=60).stdout.splitlines()
    known = {w for w in (ansi.sub("", l).strip() for l in full) if w and not w.startswith(("@", "#"))}
if len(known) < 300:
    print("systemd-analyze syscall-filter lists too few system calls (%d)" % len(known)); sys.exit(1)
unknown = sorted({w.lstrip("~") for l in open(unit).read().splitlines() if l.startswith("SystemCallFilter=")
                  for w in l.split("=", 1)[1].split() if not w.lstrip("~").startswith("@")} - known)
if unknown:
    print("the unit's SystemCallFilter= names a system call this systemd does not know (leave it out of the line): " + " ".join(unknown)); sys.exit(1)
allowed = None
for l in open(unit).read().splitlines():
    if not l.startswith("SystemCallFilter="): continue
    v = l.split("=", 1)[1]
    neg = v.startswith("~")
    items = set()
    for i in v.lstrip("~").split():
        items |= members(i) if i.startswith("@") else {i}
    if allowed is None:
        if neg: print("the first SystemCallFilter= line is a deny list"); sys.exit(1)
        allowed = items
    elif neg: allowed -= items
    else: allowed |= items
if not allowed or len(allowed) < 100:
    print("the expanded set looks wrong (%d calls)" % len(allowed or ())); sys.exit(1)
never = ["open_tree", "open_tree_attr", "move_mount", "fsopen", "fsmount", "fsconfig", "fspick", "mount_setattr", "mount", "umount",
         "umount2", "pivot_root", "chroot", "add_key", "keyctl", "request_key", "bpf", "init_module", "finit_module", "delete_module",
         "kexec_load", "kexec_file_load", "reboot", "swapon", "swapoff", "capset", "iopl", "ioperm", "ptrace", "perf_event_open",
         "open_by_handle_at", "quotactl", "setrlimit",
         # 4.3 (task 22): unused by srs-burnerd (grep, nm and strace of the test build); denied by the unit's fourth filter line
         "setns", "unshare", "io_uring_setup", "io_uring_enter", "io_uring_register", "userfaultfd", "process_vm_readv",
         "process_vm_writev", "name_to_handle_at"]
# the whole never-list is checked against what is allowed (4.3 final review B12: before, names this systemd does not list
# as known were dropped first - a name missing from @known but present in one of its groups would have been skipped)
bad = [c for c in never if c in allowed]
if bad: print("allowed: " + " ".join(bad)); sys.exit(1)
# only for the count printed below: a name this systemd does not know (it is not in its groups, so it is not allowed either)
never = [c for c in never if c in known]
print("%d calls allowed; none of the %d never-list calls" % (len(allowed), len(never)))
# clone / clone3 stay on purpose (threads); listmount / statmount are left out of the deny line (too new for libseccomp 2.5)
print("still allowed (watched): " + " ".join(c for c in ["clone", "clone3", "listmount", "statmount"] if c in allowed))
PY
    [ $? = 0 ] && ok "the system call filter, expanded: $(head -1 "$TMP/sc.out") (open_tree, the keyring calls, every mount call, and since 4.3 the namespace, io_uring, userfaultfd, cross-process memory and file-handle calls blocked; every named call known to this systemd); $(sed -n 2p "$TMP/sc.out")" || { bad "the expanded system call filter"; cat "$TMP/sc.out"; }
fi
if [ -n "$V" ]; then
    EXE=$TMP/srs-burnerd
    if [ -n "$BIN" ] && [ -x "$BIN" ]; then cp "$BIN" "$EXE"; else printf '#!/bin/sh\nexit 0\n' >"$EXE"; fi
    chmod 755 "$EXE"
    mkdir -p "$TMP/u"
    sed "s|@LIBDIR@/srs/srs-burnerd|$EXE|" "$UNIT" >"$TMP/u/srs-burnerd.service"
    printf '[Unit]\nDescription=test socket\n[Socket]\nListenStream=%s/s.sock\n' "$TMP" >"$TMP/u/srs-burnerd.socket"
    # verify: only this unit's own complaints count (the host's other units are not ours to judge)
    out=$(cd "$TMP/u" && SYSTEMD_LOG_LEVEL=warning "$V" verify --man=no "$TMP/u/srs-burnerd.service" 2>&1)
    mine=$(grep -F "srs-burnerd.service" <<<"$out" | grep -v -E "modprobe@msr.service|lactd.service" )
    [ -z "$mine" ] && ok "systemd-analyze verify: no complaint about srs-burnerd.service" || { bad "systemd-analyze verify"; echo "$mine" | head -20; }
    sec=$("$V" security --offline=yes "$TMP/u/srs-burnerd.service" 2>/dev/null | grep -oE 'Overall exposure level for [^:]*: [0-9]+\.[0-9]+' | grep -oE '[0-9]+\.[0-9]+$')
    if [ -n "$sec" ]; then
        awk -v s="$sec" 'BEGIN { exit !(s <= 1.6) }' && ok "systemd-analyze security --offline: exposure $sec (4.2.2: 1.6 measured with CAP_SYS_ADMIN and the closed device policy, the author's decision of 2026-12-18; 3.2 to 4.2.1 had 1.1; not above 1.6)" || bad "systemd-analyze security --offline: exposure $sec, above the 1.6 measured for 4.2.2 (3.2 had 1.1)"
    else
        echo "  skip  systemd-analyze security --offline gave no exposure level here"
    fi
else
    echo "  skip  systemd-analyze is not installed: verify and security not run"
fi
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
