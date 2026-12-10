#!/usr/bin/env bash
# tests/package-hooks-test.sh - the package removal hooks of SRS's GPU service (RTM review M25): the Arch install hook
# (packaging/arch/srs-sysinfo.install), the Debian prerm / postrm and the RPM %preun. On a removal (never on an
# upgrade) a set-up service is switched off with "srs-burnerd --remove" (the list of allowed users with the accepted
# agreement, the start-up profile and the NVIDIA drop-in go), the hook says when SRS changed a card in this start of
# the PC, and what stays (the limits files, cpu.conf included, and the service's notes) and how to delete it; "apt purge"
# deletes both. The administrator's CPU agreement (cpu.conf) goes too, and an open CPU session (CO Search) is warned about.
# Also: the unit the packages ship names every file the service writes (RTM review L38).
#
#   tests/package-hooks-test.sh SRS-BURNERD-TEST-BUILD
#
# SAFETY: runs as the normal user and never runs a hook as it is shipped. Each hook is copied with every path it names
# (/usr/lib/srs/srs-burnerd, /etc/srs-burner, /var/lib/srs-burnerd, /etc/systemd/system/..., the boot id,
# /run/systemd/system) rewritten into a scratch folder, and the copy is refused if any other absolute path of the
# system is left in it. "srs-burnerd" is a wrapper that runs the service's TEST build (SRS_TESTING=1, a made-up /sys,
# its settings, state and drop-in in the scratch folder, tests/fake-systemctl.sh); systemctl, deb-systemd-invoke and
# deb-systemd-helper are stand-ins that only log. Nothing real is read or written.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SRS-BURNERD-TEST-BUILD"; exit 2; }
BIN=$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsh.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsh.XXXXXX) || exit 2; }
chmod 700 "$TMP"
trap 'rm -rf "$TMP"' EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

T=$TMP/t                                        # the made-up system of one run
BOOT=0000feed-0000-0000-0000-00000000beef       # a made-up boot id
mkdir -p "$TMP/fakebin" "$TMP/hooks"
for c in systemctl deb-systemd-invoke deb-systemd-helper; do
    printf '#!/bin/sh\necho "%s $*" >>"%s/t/calls"\nexit 0\n' "$c" "$TMP" >"$TMP/fakebin/$c"
    chmod 755 "$TMP/fakebin/$c"
done

# rewrite HOOK-TEXT-FILE OUT: every path of the system into $T; refuse a copy that still names one
rewrite() {
    sed -e "s#=/usr/lib/srs/srs-burnerd\$#=$T/bin/srs-burnerd#" -e "s#=%{_prefix}/lib/srs/srs-burnerd\$#=$T/bin/srs-burnerd#" \
        -e "s#=/etc/srs-burner\$#=$T/etc/srs-burner#" -e "s#=/var/lib/srs-burnerd\$#=$T/state#" \
        -e "s#=/etc/systemd/system/srs-burnerd.service.d\$#=$T/etc/systemd/system/srs-burnerd.service.d#" \
        -e "s#=/proc/sys/kernel/random/boot_id\$#=$T/boot_id#" -e "s#=/run/systemd/system\$#=$T/run/systemd/system#" \
        -e '/^#DEBHELPER#$/d' -e '/^%systemd_preun/d' "$1" >"$2"
    if grep -v '^[[:space:]]*#' "$2" | grep -nE '(^|[ ="(])/(etc|var|usr|proc|run|sys|dev|lib|bin|sbin)/' | grep -v "$TMP" >"$TMP/leftover"; then
        echo "ABORT: the copy of $1 still names a path of the system:"; cat "$TMP/leftover"; exit 2
    fi
}
# the three hooks as runnable scripts: arch.sh (pre_remove, post_remove), deb-prerm.sh / deb-postrm.sh ($1 = remove,
# upgrade, purge), rpm-preun.sh ($1 = 0 removal, 1 upgrade)
rewrite "$TOP/packaging/arch/srs-sysinfo.install" "$TMP/hooks/arch.inc"
printf '. "%s"\npre_remove\npost_remove\n' "$TMP/hooks/arch.inc" >"$TMP/hooks/arch.sh"
rewrite "$TOP/packaging/debian/srs-sysinfo.prerm" "$TMP/hooks/deb-prerm.sh"
rewrite "$TOP/packaging/debian/srs-sysinfo.postrm" "$TMP/hooks/deb-postrm.sh"
awk '/^%preun$/ { on = 1; next } /^%(postun|files|post|pre|install|check)$/ { on = 0 } on' "$TOP/packaging/rpm/srs-sysinfo.spec" >"$TMP/hooks/rpm.raw"
rewrite "$TMP/hooks/rpm.raw" "$TMP/hooks/rpm-preun.sh"
grep -q -- '--remove' "$TMP/hooks/rpm-preun.sh" || { bad "the RPM %preun was not found in the spec"; exit 1; }

# fresh SETUP...: a new made-up system. Words: conf (the settings file with an accepted agreement), limits,
# profile (a start-up profile), tuned-now / tuned-old (SRS changed a card in this / an earlier start), session,
# howitwas, dropin, noprog (no srs-burnerd program), cpuagr / cpufloor (lines of cpu.conf: the administrator's CPU agreement,
# the CPU's lowest CO), cpusess (an open CPU session's record, and cpu-co-prev)
fresh() {
    rm -rf "$T"; mkdir -p "$T/bin" "$T/etc/srs-burner" "$T/state" "$T/root/sys/class/drm" "$T/run/systemd/system"
    chmod 700 "$T/state"
    printf '%s\n' "$BOOT" >"$T/boot_id"
    : >"$T/calls"
    cat >"$T/bin/srs-burnerd" <<EOF
#!/bin/sh
echo "srs-burnerd \$*" >>"$T/calls"
SRS_TESTING=1 SRS_TEST_SYSFS_ROOT="$T/root" SRS_BURNERD_SOCKET="$T/sock" SRS_BURNERD_CONFIG="$T/etc/srs-burner/srs-burnerd.conf" \\
SRS_BURNERD_SYSTEMCTL="$HERE/fake-systemctl.sh" FAKE_SYSTEMCTL_LOG="$T/calls" SRS_BURNERD_STATE="$T/state" \\
SRS_BURNERD_TEST_DROPIN="$T/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf" \\
ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 exec "$BIN" "\$@"
EOF
    chmod 755 "$T/bin/srs-burnerd"
    for w in "$@"; do
        case $w in
        conf) printf '# made up\nallowed_uids = %s\nagreement = 1\n' "$(id -u)" >"$T/etc/srs-burner/srs-burnerd.conf" ;;
        limits) printf 'voltage_floor_mv = -130\n' >"$T/etc/srs-burner/limits.conf" ;;
        profile) printf 'uid = %s\npci = 0000:03:00.0\nname = everyday\n' "$(id -u)" >"$T/state/boot-profile" ;;
        tuned-now) printf 'boot = %s\nclean = 1\n' "$BOOT" >"$T/state/tuned" ;;
        tuned-old) printf 'boot = 0000beef-0000-0000-0000-00000000feed\nclean = 1\n' >"$T/state/tuned" ;;
        session) printf 'boot = %s\npci = 0000:03:00.0\nreturning = 0\n' "$BOOT" >"$T/state/session" ;;
        howitwas) printf 'boot = %s\n' "$BOOT" >"$T/state/start-0000:03:00.0" ;;
        dropin) mkdir -p "$T/etc/systemd/system/srs-burnerd.service.d"
                printf '[Service]\nPrivateDevices=no\n' >"$T/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf" ;;
        cpuagr) printf '# made up\ncpu_agreement = 1\n' >>"$T/etc/srs-burner/cpu.conf"; chmod 644 "$T/etc/srs-burner/cpu.conf" ;;
        cpubare) printf 'cpu_agreement = 1\n' >>"$T/etc/srs-burner/cpu.conf"; chmod 644 "$T/etc/srs-burner/cpu.conf" ;;
        cpufloor) printf 'cpu_co_floor = -20\n' >>"$T/etc/srs-burner/cpu.conf"; chmod 644 "$T/etc/srs-burner/cpu.conf" ;;
        cpusess) printf 'boot = %s\n' "$BOOT" >"$T/state/cpu-co-session"; printf 'x\n' >"$T/state/cpu-co-prev" ;;
        noprog) rm -f "$T/bin/srs-burnerd" ;;
        esac
    done
}
# run KIND SHELL ARG: run one hook copy; its output in $TMP/out, its exit code in $rc
run() {
    local kind=$1 sh=$2 arg=${3:-}
    case $kind in
    arch) PATH="$TMP/fakebin:$PATH" "$sh" "$TMP/hooks/arch.sh" >"$TMP/out" 2>&1 ;;
    deb)  PATH="$TMP/fakebin:$PATH" "$sh" "$TMP/hooks/deb-prerm.sh" "${arg:-remove}" >"$TMP/out" 2>&1 ;;
    rpm)  PATH="$TMP/fakebin:$PATH" "$sh" "$TMP/hooks/rpm-preun.sh" "${arg:-0}" >"$TMP/out" 2>&1 ;;
    esac
    rc=$?
}
has()  { grep -qF -- "$1" "$TMP/out"; }
show() { sed 's/^/        /' "$TMP/out"; ls -lA "$T/etc/srs-burner" "$T/state" 2>&1 | sed 's/^/        /'; }

SHELLS="bash"; command -v dash >/dev/null && SHELLS="bash dash"
for sh in $SHELLS; do
for kind in arch deb rpm; do
    echo "== $kind remove hook ($sh)"
    fresh
    run $kind $sh
    [ $rc = 0 ] && ! grep -q "^srs-burnerd" "$T/calls" && ! has "kept:" && ! has "NOTE" && ! has "set up on this PC" \
        && ok "never set up: exit 0, srs-burnerd not run, nothing said" || { bad "never set up: exit $rc"; show; cat "$T/calls"; }

    fresh conf limits profile tuned-now howitwas dropin
    run $kind $sh
    [ $rc = 0 ] && grep -qx "srs-burnerd --remove" "$T/calls" && has "Switching it off and removing its settings (srs-burnerd --remove)" \
        && ok "set up: srs-burnerd --remove was run (exit 0)" || { bad "set up: exit $rc, --remove not run"; show; cat "$T/calls"; }
    [ ! -e "$T/etc/srs-burner/srs-burnerd.conf" ] && [ ! -e "$T/state/boot-profile" ] && [ ! -e "$T/state/tuned" ] \
        && [ ! -e "$T/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf" ] \
        && ok "  ... the list of allowed users with the agreement, the start-up profile, the note and the NVIDIA drop-in are gone" || { bad "  ... left behind"; show; }
    [ -f "$T/etc/srs-burner/limits.conf" ] && [ -f "$T/state/start-0000:03:00.0" ] && ok "  ... the limits file and the notes stay" || { bad "  ... the limits file or the notes were removed"; show; }
    has "NOTE: SRS changed a graphics card's settings since this PC was started. The card keeps the values" && has "until the PC restarts" \
        && ok "  ... it says the card keeps SRS's values until the PC restarts" || { bad "  ... no word about the card"; show; }
    has "kept: $T/etc/srs-burner (a limits file" && has "sudo rm -r $T/etc/srs-burner" && has "kept: $T/state (the GPU service's notes" \
        && has "sudo rm -r $T/state" && ok "  ... it says what stays and how to delete it" || { bad "  ... what stays"; show; }

    fresh conf tuned-old
    run $kind $sh
    [ $rc = 0 ] && ! has "NOTE" && [ ! -e "$T/etc/srs-burner/srs-burnerd.conf" ] && [ ! -d "$T/etc/srs-burner" ] && ! has "kept: $T/etc" \
        && ok "SRS changed a card in an earlier start only: no note about the card; without a limits file the folder goes too" || { bad "earlier start: exit $rc"; show; }

    fresh conf session
    run $kind $sh
    [ $rc = 0 ] && has "WARNING: a tuning session of SRS was open" && ! has "NOTE: SRS changed" && [ ! -e "$T/state/session" ] \
        && ok "an open tuning session: srs-burnerd's own WARNING (once), its record removed" || { bad "open session: exit $rc"; show; }

    fresh conf profile dropin noprog
    run $kind $sh
    [ $rc = 0 ] && [ ! -e "$T/etc/srs-burner/srs-burnerd.conf" ] && [ ! -e "$T/state/boot-profile" ] \
        && [ ! -e "$T/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf" ] \
        && { [ $kind = rpm ] || grep -q "systemctl disable --now srs-burnerd.socket\|deb-systemd-helper disable srs-burnerd.socket" "$T/calls"; } \
        && ok "no srs-burnerd program: the hook itself switches it off and removes the same files (exit 0)" || { bad "no program: exit $rc"; show; cat "$T/calls"; }

    fresh conf profile dropin
    printf '#!/bin/sh\necho "srs-burnerd $*" >>"%s/calls"\necho "srs-burnerd: something failed" >&2\nexit 1\n' "$T" >"$T/bin/srs-burnerd"
    run $kind $sh
    [ $rc = 0 ] && has "srs-burnerd --remove did not finish" && [ ! -e "$T/etc/srs-burner/srs-burnerd.conf" ] && [ ! -e "$T/state/boot-profile" ] \
        && ok "srs-burnerd --remove fails: the removal goes on, the hook removes the same files (exit 0)" || { bad "--remove fails: exit $rc"; show; }

    # (M-6) the CPU Curve Optimizer part: cpu.conf is named when it stays, the agreement goes, an open CPU session is warned about
    fresh conf cpuagr cpufloor cpusess
    run $kind $sh
    [ $rc = 0 ] && grep -qx "srs-burnerd --remove" "$T/calls" && ! grep -q 'cpu_agreement' "$T/etc/srs-burner/cpu.conf" && grep -q 'cpu_co_floor = -20' "$T/etc/srs-burner/cpu.conf" \
        && [ ! -e "$T/state/cpu-co-session" ] && [ ! -e "$T/state/cpu-co-prev" ] \
        && ok "CPU part, program present: the CPU agreement is out of cpu.conf, the floor line stays, the CPU session records are gone" || { bad "CPU part (program): exit $rc"; show; cat "$T/etc/srs-burner/cpu.conf"; }
    has "kept: $T/etc/srs-burner (limits files an administrator set" && has "cpu.conf, the CPU's lowest CO" \
        && ok "  ... the 'kept' words name cpu.conf (the CPU's lowest CO and other CPU limits)" || { bad "  ... the kept words do not name cpu.conf"; show; }
    has "a CPU session is open" && ok "  ... an open CPU session is warned about (by srs-burnerd, once)" || { bad "  ... no word about the open CPU session"; show; }

    fresh conf cpuagr cpufloor cpusess noprog
    run $kind $sh
    [ $rc = 0 ] && ! grep -q 'cpu_agreement' "$T/etc/srs-burner/cpu.conf" && grep -q 'cpu_co_floor = -20' "$T/etc/srs-burner/cpu.conf" && [ ! -e "$T/state/cpu-co-session" ] \
        && has "a CPU session of SRS was still open and its start values were not confirmed back" && has "(CO, limits, boost, highest clocks)" && has "restart the PC to be sure the BIOS values are back" && has "acceptance of the CPU agreement was removed from $T/etc/srs-burner/cpu.conf" \
        && has "kept: $T/etc/srs-burner (limits files an administrator set" \
        && ok "CPU part, no srs-burnerd program: the hook itself warns, drops the records and the agreement line; the floor stays and is named" || { bad "CPU part (no program): exit $rc"; show; cat "$T/etc/srs-burner/cpu.conf"; }

    fresh cpubare noprog
    run $kind $sh
    [ $rc = 0 ] && [ ! -e "$T/etc/srs-burner/cpu.conf" ] && [ ! -d "$T/etc/srs-burner" ] && ! has "kept:" \
        && ok "a cpu.conf that held only the CPU agreement line: the file and the folder go, nothing kept" || { bad "cpu.conf alone: exit $rc"; show; }

    fresh cpuagr noprog
    run $kind $sh
    [ $rc = 0 ] && [ -f "$T/etc/srs-burner/cpu.conf" ] && grep -q '^# made up' "$T/etc/srs-burner/cpu.conf" && ! grep -q 'cpu_agreement' "$T/etc/srs-burner/cpu.conf" \
        && has "kept: $T/etc/srs-burner" && ok "an administrator's comment in cpu.conf: only the agreement line goes, the file (and its comment) stays and is named" || { bad "cpu.conf with a comment: exit $rc"; show; cat "$T/etc/srs-burner/cpu.conf"; }

    fresh conf cpuagr cpufloor cpusess noprog
    run $kind $sh
    has "the CPU session record $T/state/cpu-co-session was removed" && has "the CPU session record $T/state/cpu-co-prev was removed" \
        && ok "the CPU session records are named when they are removed (never silently)" || { bad "records not named"; show; }

    fresh cpuagr cpufloor
    run $kind $sh
    [ $rc = 0 ] && grep -qx "srs-burnerd --remove" "$T/calls" && ! grep -q 'cpu_agreement' "$T/etc/srs-burner/cpu.conf" && grep -q 'cpu_co_floor = -20' "$T/etc/srs-burner/cpu.conf" \
        && ok "only cpu.conf there (no GPU settings): srs-burnerd --remove still runs, the agreement goes, the floor stays" || { bad "cpu.conf only: exit $rc"; show; cat "$T/calls"; }

    fresh conf cpuagr cpufloor
    printf '#!/bin/sh\necho "srs-burnerd $*" >>"%s/calls"\necho "srs-burnerd: something failed" >&2\nexit 1\n' "$T" >"$T/bin/srs-burnerd"
    run $kind $sh
    [ $rc = 0 ] && has "srs-burnerd --remove did not finish" && ! grep -q 'cpu_agreement' "$T/etc/srs-burner/cpu.conf" \
        && ok "srs-burnerd --remove fails: the hook still takes the CPU agreement out of cpu.conf" || { bad "--remove fails (CPU): exit $rc"; show; }

    if [ $kind != arch ]; then   # pacman runs pre_remove only on a removal (pre_upgrade is another function; there is none)
        fresh conf limits profile tuned-now dropin
        [ $kind = deb ] && run deb $sh upgrade || run rpm $sh 1
        [ $rc = 0 ] && [ ! -s "$T/out" ] && [ -e "$T/etc/srs-burner/srs-burnerd.conf" ] && [ -e "$T/state/boot-profile" ] && [ -e "$T/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf" ] \
            && ! grep -q . "$T/calls" && ok "an upgrade: nothing is run, nothing removed" || { bad "upgrade: exit $rc"; show; cat "$T/calls"; }
    fi
done
echo "== deb postrm ($sh)"
fresh limits howitwas
PATH="$TMP/fakebin:$PATH" $sh "$TMP/hooks/deb-postrm.sh" remove >"$TMP/out" 2>&1; rc=$?
[ $rc = 0 ] && [ -f "$T/etc/srs-burner/limits.conf" ] && [ -f "$T/state/start-0000:03:00.0" ] && ok "apt remove: both folders stay" || { bad "postrm remove: exit $rc"; show; }
PATH="$TMP/fakebin:$PATH" $sh "$TMP/hooks/deb-postrm.sh" purge >"$TMP/out" 2>&1; rc=$?
[ $rc = 0 ] && [ ! -e "$T/etc/srs-burner" ] && [ ! -e "$T/state" ] && ok "apt purge: /etc/srs-burner and /var/lib/srs-burnerd are deleted" || { bad "postrm purge: exit $rc"; show; }
done

echo "== the scripts themselves"
for f in packaging/arch/srs-sysinfo.install packaging/debian/srs-sysinfo.prerm packaging/debian/srs-sysinfo.postrm; do
    bash -n "$TOP/$f" && { ! command -v dash >/dev/null || dash -n "$TOP/$f"; } && ok "$f: no syntax error (bash${SHELLS#bash})" || bad "$f: syntax error"
done
[ -x "$TOP/packaging/debian/srs-sysinfo.prerm" ] && [ -x "$TOP/packaging/debian/srs-sysinfo.postrm" ] && ok "the Debian maintainer scripts are executable" || bad "a Debian maintainer script is not executable"
if command -v shellcheck >/dev/null; then
    shellcheck -s sh -S warning "$TOP/packaging/debian/srs-sysinfo.prerm" "$TOP/packaging/debian/srs-sysinfo.postrm" "$TMP/hooks/rpm-preun.sh" >"$TMP/sc" 2>&1 \
        && shellcheck -s bash -S warning "$TOP/packaging/arch/srs-sysinfo.install" >>"$TMP/sc" 2>&1 && ok "shellcheck: no warnings" || { bad "shellcheck"; cat "$TMP/sc"; }
fi

# the unit the packages ship says what the service writes (RTM review L38): its header names the fan, and the hardening
# note lists the three fan files with pp_od_clk_voltage and power1_cap (it said "only two kinds of file")
U=$TOP/srs-burnerd.service.in
hdr=$(sed -n '1,8p' "$U"); hard=$(sed -n '/^# Hardening\./,/^NoNewPrivileges=/p' "$U")
grep -q "fan curve and zero-RPM setting" <<<"$hdr" && ! grep -qi "two kinds of file" "$U" \
    && grep -q "pp_od_clk_voltage" <<<"$hard" && grep -q "power1_cap" <<<"$hard" && grep -q "fan_curve" <<<"$hard" \
    && grep -q "fan_zero_rpm_enable" <<<"$hard" && grep -q "fan_zero_rpm_stop_temperature" <<<"$hard" \
    && ok "srs-burnerd.service: its header and hardening note name every file it writes (the three fan files too)" || bad "srs-burnerd.service's header or hardening note leaves the fan files out"

[ $fail = 0 ] && echo "package-hooks-test: PASS" || echo "package-hooks-test: FAIL"
exit $fail
