#!/usr/bin/env bash
# tests/srs-root-bootcheck-test.sh - SRS 4.3 Boot Check, the srs-root side: the block between "# BEGIN boot-check" and
# "# END boot-check" in srs-root.sh writes boot-check/ (this start-up's ID, the previous start-up's journal lines, the
# names of the pstore crash records, this PC's shutdown habit) into srs-root's root-only collecting folder.
#
#   tests/srs-root-bootcheck-test.sh [ANY...]   (the arguments are ignored; make test-bootcheck passes the binaries)
#
# SAFETY: srs-root is never run as root and never collects here. As a user srs-root stops at "dry run" before it collects,
# so the block is copied out of the script text (as tests/burner-expert-test.sh does with dri-debugfs) and run here, as
# this user, in a throw-away stand-in for the /run folder, with:
#   - SRS_ROOT_TEST_JOURNALCTL = a stand-in journalctl that prints made-up journal lines and records its argv and environment
#     (the real journal is never read);
#   - SRS_ROOT_TEST_ROOT = a made-up root holding proc/sys/kernel/random/boot_id and sys/fs/pstore;
#   - then install_cache, copied out of the script, puts the folder into a throw-away SRS_ROOT_TEST_HOME, as srs-root's
#     user step does. HOME and the XDG folders are scratch folders too.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
SCRIPT=$SRC/srs-root.sh
fail=0 nok=0 nbad=0
ok()  { printf '  ok    %s\n' "$*"; nok=$((nok + 1)); }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; nbad=$((nbad + 1)); }
T=$(mktemp -d "${TMPDIR:-/tmp}/srs-root-bootcheck.XXXXXX") || { echo "no scratch folder"; exit 1; }
trap 'chmod -R u+rwx "$T" 2>/dev/null; rm -rf "$T"' EXIT
mkdir -p "$T/rt"
. "$SRC/tests/private-runtime.sh" "$T/rt"   # the real /run/user/UID/srs is never touched
export HOME=$T/home0 XDG_CACHE_HOME=$T/xdg/cache XDG_DATA_HOME=$T/xdg/data XDG_CONFIG_HOME=$T/xdg/config
mkdir -p "$HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" "$XDG_CONFIG_HOME"

MARK1=98268866d1d54a499c4e98921d93bc40 MARK2=39f53479d3a045ac8e11786248231fbf MARK3=d93fb3c9c24d451a97cea615ce59c00b
MARK4=9d1aaa27d60140bd96365438aad20286 MARK5=d9b373ed55a64feb8242e02dbe79a49c MARK6=f77379a8490b408bbe5f6940505a777b
PFX='timeout 20 env -i PATH=/usr/bin:/bin LC_ALL=C TZ=UTC SYSTEMD_COLORS=0 SYSTEMD_PAGER= "$bc_jc" --no-pager "$@"'
FILES="boot.txt list.txt prev-markers.json prev-kernel.json prev-tail.json prev-logind.json prev-ras.json pstore.txt habit.txt df.txt status.txt"

echo "== the block in srs-root.sh's text"
bash -n "$SCRIPT" && ok "srs-root.sh parses (bash -n)" || bad "srs-root.sh does not parse"
nb=$(grep -c 'BEGIN boot-check' "$SCRIPT"); ne=$(grep -c 'END boot-check' "$SCRIPT")
[ "$nb" = 1 ] && [ "$ne" = 1 ] && ok "one BEGIN boot-check and one END boot-check marker" || bad "boot-check markers: $nb BEGIN, $ne END (want 1 and 1)"
BLK=$(sed -n '/BEGIN boot-check/,/END boot-check/p' "$SCRIPT")
LB=$(grep -n 'BEGIN boot-check' "$SCRIPT" | head -1 | cut -d: -f1); LE=$(grep -n 'END boot-check' "$SCRIPT" | head -1 | cut -d: -f1)
LD=$(grep -n '^dmesg -r > dmesg-raw.txt' "$SCRIPT" | cut -d: -f1); LC=$(grep -n '^date > collected.txt$' "$SCRIPT" | cut -d: -f1)
[ -n "$LB" ] && [ -n "$LE" ] && [ -n "$LD" ] && [ -n "$LC" ] && [ "$LD" -lt "$LB" ] && [ "$LB" -lt "$LE" ] && [ "$LE" -lt "$LC" ] \
    && ok "the block comes after the dmesg step and before collected.txt (which stays last)" || bad "block place: dmesg $LD, begin ${LB:-none}, end ${LE:-none}, collected.txt $LC"
CODE=$(printf '%s\n' "$BLK" | grep -v '^ *#' | sed 's/  *#.*$//')
njc=$(printf '%s\n' "$CODE" | grep -c -- '--no-pager')
[ "$njc" = 1 ] && printf '%s\n' "$CODE" | grep -qF -- "$PFX 2>/dev/null | head -n \"\$cap\"" \
    && ok "one place runs journalctl: $PFX ... | head -n CAP" || bad "the journalctl line is not the one fixed form ($njc lines with --no-pager)"
[ -z "$(printf '%s\n' "$CODE" | grep -n 'journalctl' | grep -v '^[0-9]*: *bc_jc=journalctl')" ] && ok "journalctl is named only once (bc_jc), run only through that line" \
    || bad "journalctl is run elsewhere: $(printf '%s\n' "$CODE" | grep 'journalctl' | head -2)"
printf '%s\n' "$CODE" | grep -qE '(^|[^a-z_])eval([^a-z_]|$)|--follow|--since|--until' \
    && bad "the block has eval or --follow" || ok "no eval, no --follow (the argv of every call is checked below too)"
[ -n "$BLK" ] && ! printf '%s\n' "$CODE" | grep -qE 'mktemp|chown|chmod|\$(out|home)|\brm -rf\b' && ok "no mktemp, chown, chmod, rm -rf, and nothing names the user's home" \
    || bad "the block uses mktemp/chown/chmod/rm -rf or the user's home"
# the seams: read only in the not-root branch at the top, used only under me != 0
seam=$(awk '/^if \[ "\$me" != 0 \]; then$/ { inb = 1; next } inb && /^else$/ { inb = 0 } inb && /SRS_ROOT_TEST_JOURNALCTL/ { print }' "$SCRIPT")
[ "$seam" = '  test_jc=${SRS_ROOT_TEST_JOURNALCTL:-}' ] && [ "$(grep -c SRS_ROOT_TEST_JOURNALCTL "$SCRIPT")" = 2 ] \
    && ok "SRS_ROOT_TEST_JOURNALCTL is read only in the not-root branch (and named once more in its comment)" || bad "the journalctl seam is not read only when not root: [$seam]"
grep -q '^test_home="" dry="" test_root="" test_jc="" test_bcb=""$' "$SCRIPT" && ok "the seams start empty (root: never set)" || bad "test_jc / test_bcb do not start empty"
seam=$(awk '/^if \[ "\$me" != 0 \]; then$/ { inb = 1; next } inb && /^else$/ { inb = 0 } inb && /SRS_ROOT_TEST_BC_BUDGET_S/ { print }' "$SCRIPT")
[ "$seam" = '  test_bcb=${SRS_ROOT_TEST_BC_BUDGET_S:-}' ] && [ "$(grep -c SRS_ROOT_TEST_BC_BUDGET_S "$SCRIPT")" = 2 ] \
    && ok "fix 3: SRS_ROOT_TEST_BC_BUDGET_S is read only in the not-root branch" || bad "the budget seam is not read only when not root: [$seam]"
printf '%s\n' "$CODE" | grep -qx 'bc_budget=60' && printf '%s\n' "$CODE" | grep -qx 'case \$bc_budget in ""|\*\[!0-9\]\*) bc_budget=60 ;; esac' \
    && ok "fix 3: the block's time budget is 60 s (a test value must be digits)" || bad "fix 3: no 60 s budget in the block"
printf '%s\n' "$CODE" | grep -qx 'if \[ "\$me" != 0 \]; then bc_jc=\$test_jc bc_pre=\$test_root bc_budget=\${test_bcb:-60}; fi' \
    && [ "$(printf '%s\n' "$CODE" | grep -c 'test_jc\|test_root\|test_bcb')" = 1 ] && ok "the block takes the stand-in and the made-up root only when not root" || bad "the block's seam line changed"

# ------------------------------------------------------------------ the harness
FN=$(sed -n '/^install_cache() {$/,/^}$/p' "$SCRIPT")
[ -n "$FN" ] && ok "install_cache copied out of srs-root.sh" || bad "install_cache not found"
# H = the user's home; RUN = the stand-in for /run; TR = the made-up root; JC = the stand-in journalctl and its records
mkstandin() {   # mkstandin DIR: DIR/journalctl, which knows DIR (env -i gives it no environment) and reads DIR/mode
    cat >"$1/journalctl" <<EOF
#!/bin/bash
D='$1'
EOF
    cat >>"$1/journalctl" <<'EOF'
{ printf 'ARGV'; for a in "$@"; do printf ' %s' "$a"; done; echo; } >>"$D/argv.log"
env | grep -vE '^(PWD|SHLVL|_|OLDPWD)=' | sort >>"$D/env.log"; echo -- >>"$D/env.log"
mode=$(cat "$D/mode" 2>/dev/null)
b="" p=""; for a in "$@"; do [ "$p" = -b ] && b=$a; p=$a; done
a=" $* "
case $a in *" --list-boots "*)
    [ "$mode" = listfail ] && { echo "stand-in: list failed" >&2; exit 1; }
    case $mode in few) boots="-3 -2 -1 0" ;; nopre) boots="0" ;; *) boots="-8 -7 -6 -5 -4 -3 -2 -1 0" ;; esac
    echo "IDX BOOT ID                          FIRST ENTRY                 LAST ENTRY"
    for i in $boots; do printf '%3d %032x Sat 2026-12-19 08:00:00 UTC Sat 2026-12-19 09:00:00 UTC\n' "$i" $((i + 100)); done
    exit 0 ;;
esac
case $b in
  -1)
    case $a in
      *" -k "*)
        case $mode in
          flood) seq 1 50000 | sed 's/.*/{"MESSAGE":"kernel line &","PRIORITY":"6"}/'; exit ;;
          flood-epipe) trap '' PIPE; seq 1 50000 | sed 's/.*/{"MESSAGE":"kernel line &","PRIORITY":"6"}/' || exit 1; exit 0 ;;
        esac
        echo '{"MESSAGE":"FIXTURE-KERNEL amdgpu ring gfx timeout","PRIORITY":"3","_SOURCE_MONOTONIC_TIMESTAMP":"123"}' ;;
      *" -p warning "*) echo '{"MESSAGE":"FIXTURE-TAIL a warning","SYSLOG_IDENTIFIER":"kernel","PRIORITY":"4"}' ;;
      *"SYSLOG_IDENTIFIER=systemd-logind"*) echo '{"MESSAGE":"FIXTURE-LOGIND The system will power off now!"}' ;;
      *"SYSLOG_IDENTIFIER=rasdaemon"*) [ "$mode" = hang ] && exec sleep 30 ;;
      *MESSAGE_ID=*) [ "$mode" = budget ] && sleep 4
                     echo '{"MESSAGE":"FIXTURE-MARKER System is powering down.","MESSAGE_ID":"98268866d1d54a499c4e98921d93bc40"}'
                     echo '{"MESSAGE":"FIXTURE-MARKER Stopped x.service.","MESSAGE_ID":"9d1aaa27d60140bd96365438aad20286"}' ;;
      *) echo "stand-in: unexpected call" >&2; exit 9 ;;
    esac
    exit 0 ;;
  -2|-3|-4|-5|-6)
    # habit: per start-up, the newest logind shutdown line (-n 1), then (only when there is one) the newest 50 completion
    # lines. Keys come in varying order, with __CURSOR and _BOOT_ID, as real journalctl -o json lines carry them. The
    # shutdown line is at S2 = ...2000000 in every start-up; "set two" (mode habit2) covers the cases five boots cannot hold
    C='"__CURSOR":"s=ab;i=1;b=cd;m=1;t=1;x=1"' B='"_BOOT_ID":"00000000000000000000000000000001"' MON='"__MONOTONIC_TIMESTAMP":"5"'
    S1=1766130001000000 S2=1766130002000000 S3=1766130003000000 S4=1766130004000000
    # st / st2 TIME ID UNIT JOB_TYPE [JOB_RESULT]: a job line (JOB_RESULT done unless given; "-" leaves the field out)
    st() { local r=",\"JOB_RESULT\":\"${5:-done}\""; [ "${5:-}" = - ] && r=""; printf '{%s,"__REALTIME_TIMESTAMP":"%s",%s,%s,"MESSAGE_ID":"%s","UNIT":"%s","JOB_TYPE":"%s"%s}\n' "$C" "$1" "$MON" "$B" "$2" "$3" "$4" "$r"; }
    st2() { local r="\"JOB_RESULT\":\"${5:-done}\","; [ "${5:-}" = - ] && r=""; printf '{"UNIT":"%s",%s,%s"JOB_TYPE":"%s",%s,"MESSAGE_ID":"%s","__REALTIME_TIMESTAMP":"%s",%s}\n' "$3" "$C" "$r" "$4" "$B" "$2" "$1" "$MON"; }
    js() { printf '{%s,"__REALTIME_TIMESTAMP":"%s",%s,"MESSAGE_ID":"%s"}\n' "$C" "$1" "$B" "$2"; }
    STOP=9d1aaa27d60140bd96365438aad20286 START=39f53479d3a045ac8e11786248231fbf JSTOP=d93fb3c9c24d451a97cea615ce59c00b JSTART=f77379a8490b408bbe5f6940505a777b
    set2=0; [ "$mode" = habit2 ] && set2=1
    # 4.3 final review (B2): failmix = the last five start-ups logged 0, 0, 3, 4, 4 "Failed unmounting" lines after their shutdown
    # lines and no line that proves a good shutdown is logged; onedone = the same, and -4 logged one good unmount too
    [ "$mode" = failmix ] && set2=2; [ "$mode" = onedone ] && set2=3
    case $a in
      *MESSAGE_ID=f77379a8490b408bbe5f6940505a777b*)   # the completion query (the four IDs)
        case $set2$b in
          0-2) st $S1 $STOP home.mount stop; st $S1 $STOP sddm.service stop; st2 $S3 $STOP home.mount stop ;;   # unmount after: 1
          0-3) js 1766120000000000 $JSTOP; js 1766120001000000 $JSTART                                          # initrd hand-over, long before
               st $S1 $STOP run-media-USB.mount stop; st2 $S3 $STOP sddm.service stop ;;                         # USB unmount in the session only: 0
          0-5) st $S1 $STOP x.service stop; js $S3 $JSTOP ;;                                                       # journal stopped, none started after: 1
          0-6) js $S1 $JSTOP; js $S1 $JSTART; js $S3 $JSTOP; js $S4 $JSTART ;;                                     # stopped then started after the shutdown: 0
          1-2) st $S1 $STOP x.service stop; st2 $S3 $START shutdown.target start ;;                               # shutdown.target reached: 1
          1-3) st $S3 $STOP home.mount stop ;;                                                                    # (not asked: the shutdown time is garbage)
          1-4) st "SECONDS[\$(touch $D/PWNED2)]" $STOP home.mount stop; st abc $STOP home.mount stop
               st 99999999999999999999 $STOP home.mount stop; st "" $STOP home.mount stop
               st2 "$S3 " $START final.target start ;;                                                           # garbage times only: 0
          1-5) st 001766130003000000 $STOP 'dev-disk-by\\x2duuid-1234.swap' stop ;;                            # leading zeros (base 10), escaped name: 1
          1-6) st $S3 $STOP home.mount start; st $S3 $START multi-user.target start; st $S3 $STOP 'x$(id).mount' stop
               st $S3 $STOP home.mount.bak stop ;;                                                               # not stop / not a final target / garbage unit: 0
          [23]-6|[23]-5) ;;                                                                                      # no line after the shutdown line: 0
          2-4|3-4) st $S3 $STOP home.mount stop failed; st2 $S3 $STOP var-lib-x.mount stop failed; st $S4 $STOP mnt-a.mount stop failed
               [ $set2 = 3 ] && st2 $S4 $STOP boot-efi.mount stop done ;;                                         # 3 failed: 0 (onedone: + 1 done: 1)
          [23]-3|[23]-2) st $S3 $STOP home.mount stop failed; st2 $S3 $STOP var-lib-x.mount stop failed; st $S4 $STOP mnt-a.mount stop failed
               st $S4 $STOP mnt-b.mount stop timeout; st2 $S4 $STOP mnt-c.mount stop - ;;                          # 4 failed (and one with no JOB_RESULT): 0
          *) [ "$mode" = noentries ] && echo '-- No entries --' ;;
        esac ;;
      *MESSAGE_ID=98268866d1d54a499c4e98921d93bc40*)   # the request query: the newest shutdown line
        case $set2$b in
          0-4) [ "$mode" = noentries ] && echo '-- No entries --' ;;                                                # no shutdown line: request 0
          1-3) printf '{%s,"__REALTIME_TIMESTAMP":"%s",%s,"MESSAGE_ID":"98268866d1d54a499c4e98921d93bc40"}\n' "$C" "SECONDS[\$(touch $D/PWNED1)]" "$B" ;;  # garbage time
          *) printf '{%s,"__REALTIME_TIMESTAMP":"%s",%s,%s,"MESSAGE":"The system will power off now!","MESSAGE_ID":"98268866d1d54a499c4e98921d93bc40"}\n' "$C" $S2 "$MON" "$B" ;;
        esac ;;
      *) echo "stand-in: unexpected call" >&2; exit 9 ;;
    esac
    exit 0 ;;
esac
echo "stand-in: unexpected call" >&2; exit 9
EOF
    chmod 755 "$1/journalctl"
}
# snap DIR: every path, kind, mode, size and time under DIR, but not run/ (the collecting folder) and jc/ (the stand-in's records)
snap() { (cd "$1" && find . \( -path ./run -o -path ./jc \) -prune -o -printf '%y %m %s %T@ %p -> %l\n' | sort; find . \( -path ./run -o -path ./jc \) -prune -o -type f -print0 | sort -z | xargs -0 -r sha256sum); }
# run_case NAME MODE [noseam]: a whole run; sets C (the case folder), NEW (the collecting folder), BC (the installed boot-check/), SECS
run_case() {
    local name=$1 mode=$2 noseam=${3:-} rc t0 s0 h0
    C=$T/case-$name; mkdir -p "$C/home/.cache/srs/root" "$C/run" "$C/tmp" "$C/jc" "$C/root/proc/sys/kernel/random" "$C/root/sys/fs/pstore"
    printf 'SENTINEL old cache\n' >"$C/home/.cache/srs/root/dmidecode.txt"; date >"$C/home/.cache/srs/root/collected.txt"
    printf '0123abcd-4567-89ef-0123-456789abcdef\n' >"$C/root/proc/sys/kernel/random/boot_id"
    printf 'SECRET-PSTORE-CONTENT\n' >"$C/root/sys/fs/pstore/dmesg-efi_pstore-1766000000001"
    touch -d @1766000000 "$C/root/sys/fs/pstore/dmesg-efi_pstore-1766000000001"
    printf 'x\n' >"$C/root/sys/fs/pstore/bad name"; ln -s ../../proc/sys/kernel/random/boot_id "$C/root/sys/fs/pstore/a-link"
    # 4.3 final review (B3): the records systemd-pstore moved to /var/lib/systemd/pstore (dated folders, one or two levels)
    mkdir -p "$C/root/var/lib/systemd/pstore/1766000100" "$C/root/var/lib/systemd/pstore/1766000200/sub" "$C/root/var/lib/systemd/pstore/bad dir"
    printf 'SECRET-PSTORE-CONTENT saved\n' >"$C/root/var/lib/systemd/pstore/1766000100/dmesg.txt"; touch -d @1766000101 "$C/root/var/lib/systemd/pstore/1766000100/dmesg.txt"
    printf 'SECRET-PSTORE-CONTENT part\n' >"$C/root/var/lib/systemd/pstore/1766000200/sub/dmesg-efi_pstore-176600020001001"; touch -d @1766000201 "$C/root/var/lib/systemd/pstore/1766000200/sub/dmesg-efi_pstore-176600020001001"
    printf 'x\n' >"$C/root/var/lib/systemd/pstore/bad dir/dmesg.txt"; ln -s ../1766000100/dmesg.txt "$C/root/var/lib/systemd/pstore/1766000200/a-link"
    ln -s ../1766000100 "$C/root/var/lib/systemd/pstore/1766000200/linked-dir"; ln -s 1766000100 "$C/root/var/lib/systemd/pstore/1766000300"
    mkstandin "$C/jc"; printf '%s\n' "$mode" >"$C/jc/mode"
    NEW=$(mktemp -d "$C/run/srs-root.XXXXXX")
    { echo 'set -u'
      echo 'me=$(id -u)'
      echo 'test_root=${SRS_ROOT_TEST_ROOT:-} test_jc=${SRS_ROOT_TEST_JOURNALCTL:-} test_bcb=${SRS_ROOT_TEST_BC_BUDGET_S:-}'
      echo 'log() { echo "srs-root: $*"; }'
      echo 'cd "$1" || exit 2'
      printf '%s\n' "$BLK"
      echo 'date > collected.txt'; } >"$C/harness.sh"
    s0=$(snap "$C"); h0=$(snap "$C/home")
    t0=$(date +%s)
    if [ -n "$noseam" ]; then
        (cd "$C" && env -u SRS_ROOT_TEST_ROOT -u SRS_ROOT_TEST_JOURNALCTL TMPDIR="$C/tmp" bash "$C/harness.sh" "$NEW") >"$C/jc/out.txt" 2>&1; rc=$?
    else
        (cd "$C" && env "${XENV[@]}" SRS_ROOT_TEST_HOME="$C/home" SRS_ROOT_TEST_ROOT="$C/root" SRS_ROOT_TEST_JOURNALCTL="$C/jc/journalctl" TMPDIR="$C/tmp" \
            bash "$C/harness.sh" "$NEW") >"$C/jc/out.txt" 2>&1; rc=$?
    fi
    SECS=$(( $(date +%s) - t0 ))
    [ $rc = 0 ] && ok "$name: the block ran (exit 0, ${SECS} s)" || { bad "$name: the block: exit $rc"; sed 's/^/        /' "$C/jc/out.txt" | head -5; }
    [ "$(snap "$C")" = "$s0" ] && ok "$name: before the install step nothing was written outside the /run folder (find diff)" || {
        bad "$name: files outside the /run folder changed before the install step"; diff <(printf '%s\n' "$s0") <(snap "$C") | head -5 | sed 's/^/        /'; }
    [ "$(snap "$C/home")" = "$h0" ] && ok "$name: nothing was written under SRS_ROOT_TEST_HOME before the install step" || bad "$name: the home changed before the install step"
    if bash -c "$FN"'; install_cache "$1" "$2"' bash "$C/home/.cache/srs/root" "$NEW"; then ok "$name: install_cache (the user step) put the folder in place"
    else bad "$name: install_cache failed"; fi
    BC=$C/home/.cache/srs/root/boot-check
}
has_line() { grep -qxF -- "$2" "$1"; }
XENV=()   # extra environment for run_case (the budget case)

echo "== a normal run: every file, the boot ID, the journal queries and their environment"
run_case normal normal
miss=""; for f in $FILES; do [ -f "$BC/$f" ] || miss="$miss $f"; done
[ -z "$miss" ] && ok "all 11 files are in the installed .cache/srs/root/boot-check/" || bad "missing in boot-check/:$miss"
[ ! -e "$C/home/.cache/srs/root/dmidecode.txt" ] && [ -s "$C/home/.cache/srs/root/collected.txt" ] && ok "the old cache was replaced whole by the install step" || bad "the cache was not replaced"
[ "$(sed -n 1p "$BC/boot.txt" 2>/dev/null)" = "boot_id=0123abcd456789ef0123456789abcdef" ] && ok "boot.txt: the made-up boot ID, without dashes" || bad "boot.txt line 1: $(sed -n 1p "$BC/boot.txt" 2>&1)"
grep -qxE 'collected=[0-9]{10,}' "$BC/boot.txt" 2>/dev/null && [ "$(wc -l <"$BC/boot.txt")" = 2 ] && ok "boot.txt: collected=<unix seconds>, two lines" || bad "boot.txt: $(tr '\n' '|' <"$BC/boot.txt" 2>&1)"
[ -f "$BC/boot.txt" ] && [ -z "$(find "$BC" -type f -newer "$BC/boot.txt")" ] && ok "boot.txt is written last in the folder" || bad "a file is newer than boot.txt: $(find "$BC" -type f -newer "$BC/boot.txt" 2>&1 | head -2)"
want_status='list.txt ok
prev-markers.json ok
prev-kernel.json ok
prev-tail.json ok
prev-logind.json ok
prev-ras.json ok
pstore.txt ok
habit.txt ok
df.txt skipped no read-only path on this CPU
boot.txt ok'
[ "$(cat "$BC/status.txt" 2>/dev/null)" = "$want_status" ] && ok "status.txt: one line per step, all ok (df.txt: skipped, no read-only path)" || { bad "status.txt:"; sed 's/^/        /' "$BC/status.txt" 2>&1; }
grep -q '^IDX BOOT ID' "$BC/list.txt" 2>/dev/null && [ "$(wc -l <"$BC/list.txt")" = 10 ] && ok "list.txt: the stand-in's boot list" || bad "list.txt"
grep -q FIXTURE-MARKER "$BC/prev-markers.json" 2>/dev/null && grep -q FIXTURE-KERNEL "$BC/prev-kernel.json" 2>/dev/null && grep -q FIXTURE-TAIL "$BC/prev-tail.json" 2>/dev/null \
    && grep -q FIXTURE-LOGIND "$BC/prev-logind.json" 2>/dev/null && [ -f "$BC/prev-ras.json" ] && [ ! -s "$BC/prev-ras.json" ] \
    && ok "the prev-*.json files hold the stand-in's lines (the seam took effect); rasdaemon had none: an empty file" || bad "the prev-*.json contents"
[ "$(cat "$BC/df.txt" 2>/dev/null)" = "not-read no read-only path on this CPU" ] && ok "df.txt: not-read, no read-only path (the register is never read)" || bad "df.txt: $(cat "$BC/df.txt" 2>&1)"
[ "$(cat "$BC/pstore.txt" 2>/dev/null)" = "dmesg-efi_pstore-1766000000001 22 1766000000
1766000100/dmesg.txt 28 1766000101 var
1766000200/sub/dmesg-efi_pstore-176600020001001 27 1766000201 var" ] && ok "pstore.txt: name size mtime of the firmware's record, then the records systemd-pstore saved under /var/lib/systemd/pstore, marked var (B3); links, linked folders and odd names left out" || { bad "pstore.txt:"; sed 's/^/        /' "$BC/pstore.txt" 2>&1; }
! grep -rq SECRET-PSTORE-CONTENT "$C/home" && ok "the pstore record's contents were never copied" || bad "the pstore contents reached the cache"
[ "$(cat "$BC/habit.txt" 2>/dev/null)" = 'boot -2 completion 1 request 1
boot -3 completion 0 request 1
boot -4 completion 0 request 0
boot -5 completion 1 request 1
boot -6 completion 0 request 1' ] && ok "habit.txt: five boot lines (-2 to -6): -2 home.mount stop after the shutdown line = 1, -3 a USB unmount only before it = 0, -4 no shutdown line = request 0 completion 0, -5 journal stopped after it, none started = 1, -6 journal stopped then started after it = 0" || { bad "habit.txt:"; sed 's/^/        /' "$BC/habit.txt" 2>&1; }
[ ! -e "$BC/habit.q" ] && ok "the habit query's scratch file is gone" || bad "habit.q left behind"
ARGV=$C/jc/argv.log
[ -s "$ARGV" ] && ok "the stand-in journalctl was called ($(wc -l <"$ARGV") times)" || bad "the stand-in was never called"
exp="ARGV --no-pager --list-boots
ARGV --no-pager -b -1 -o json -n 2000 --output-fields=MESSAGE,MESSAGE_ID,UNIT,JOB_TYPE,JOB_RESULT,UNIT_RESULT,SYSLOG_IDENTIFIER,_SOURCE_REALTIME_TIMESTAMP MESSAGE_ID=$MARK1 + MESSAGE_ID=$MARK2 + MESSAGE_ID=$MARK3 + MESSAGE_ID=$MARK4 + MESSAGE_ID=$MARK5 + MESSAGE_ID=$MARK6
ARGV --no-pager -b -1 -k -o json -n 20000 --output-fields=MESSAGE,PRIORITY,_SOURCE_MONOTONIC_TIMESTAMP
ARGV --no-pager -b -1 -o json -n 300 -p warning --output-fields=MESSAGE,SYSLOG_IDENTIFIER,PRIORITY
ARGV --no-pager -b -1 -o json -n 50 SYSLOG_IDENTIFIER=systemd-logind --output-fields=MESSAGE
ARGV --no-pager -b -1 -o json -n 200 SYSLOG_IDENTIFIER=rasdaemon --output-fields=MESSAGE"
# habit_argv "N...": the request query for each start-up, then the completion query for those in the list (they have a
# shutdown line with a good time)
habit_argv() {
    local i
    for i in 2 3 4 5 6; do
        exp="$exp
ARGV --no-pager -b -$i -o json -n 1 MESSAGE_ID=$MARK1"
        case " $1 " in *" $i "*) exp="$exp
ARGV --no-pager -b -$i -o json -n 50 --output-fields=MESSAGE_ID,UNIT,JOB_TYPE,JOB_RESULT MESSAGE_ID=$MARK4 + MESSAGE_ID=$MARK2 + MESSAGE_ID=$MARK3 + MESSAGE_ID=$MARK6" ;; esac
    done
}
habit_argv "2 3 5 6"
[ "$(cat "$ARGV" 2>/dev/null)" = "$exp" ] && ok "every journalctl argv is exactly the brief's and the rulings' (15 calls, in order; markers with -n 2000 and Journal started; habit: the shutdown line, then the completion lines only where there is one)" || { bad "the argv differ:"; diff <(printf '%s\n' "$exp") "$ARGV" 2>&1 | head -8 | sed 's/^/        /'; }
# the general rules on every recorded call: --no-pager first; no follow; -b -1 for the previous start-up's files, -b -2..-6
# only for habit.txt's one-line queries, no -b only for --list-boots (the brief's "-b -1 except --list-boots" covers the prev-*
# files; habit.txt's queries are its own -b -2..-6)
rules=$(awk '{ np = ($2 == "--no-pager"); f = 0; b = ""; lb = 0; n1 = 0
               for (i = 2; i <= NF; i++) { if ($i == "--follow" || $i == "-f" || $i == "-F") f = 1; if ($i == "-b") b = $(i + 1); if ($i == "--list-boots") lb = 1
                                            if ($i == "-n" && ($(i + 1) == "1" || $(i + 1) == "50")) n1 = 1 }
               okb = lb ? (b == "") : (b == "-1" || (b ~ /^-[2-6]$/ && n1))
               if (!np || f || !okb) print NR ": " $0 }' "$ARGV" 2>/dev/null)
[ -s "$ARGV" ] && [ -z "$rules" ] && ok "every call: --no-pager, no --follow; -b -1 (habit: -b -2..-6 with -n 1 or -n 50); only --list-boots without -b" || bad "a call breaks the rules: $rules"
envexp='LC_ALL=C
PATH=/usr/bin:/bin
SYSTEMD_COLORS=0
SYSTEMD_PAGER=
TZ=UTC'
ncall=$(wc -l <"$ARGV" 2>/dev/null)
envgot=$(grep -vx -- -- "$C/jc/env.log" 2>/dev/null | sort | uniq -c | awk '{ c = $1; $1 = ""; print c "|" substr($0, 2) }')
envwant=$(printf '%s\n' "$envexp" | awk -v n="$ncall" '{ print n "|" $0 }')
[ -s "$C/jc/env.log" ] && [ "$envgot" = "$envwant" ] && ok "every call ran with only PATH=/usr/bin:/bin LC_ALL=C TZ=UTC SYSTEMD_COLORS=0 SYSTEMD_PAGER= (env -i)" || { bad "a call's environment differs:"; printf '%s\n' "$envgot" | head -8 | sed 's/^/        /'; }
grep -q 'srs-root: boot-check' "$C/jc/out.txt" && ok "the block logs its step (srs-root: boot-check)" || bad "no log line"
per=$(awk '{ for (i = 2; i < NF; i++) if ($i == "-b" && $(i + 1) ~ /^-[2-6]$/) n[$(i + 1)]++ } END { for (b in n) if (n[b] > 2) print b ": " n[b] }' "$ARGV")
[ -z "$per" ] && ok "at most two habit queries per start-up" || bad "more than two habit queries: $per"

echo "== habit, set two: a shutdown target, garbage times, leading zeros, an escaped swap name, lines that do not count"
run_case habit2 habit2
[ "$(cat "$BC/habit.txt" 2>/dev/null)" = 'boot -2 completion 1 request 1
boot -3 completion 0 request 1
boot -4 completion 0 request 1
boot -5 completion 1 request 1
boot -6 completion 0 request 1' ] && ok "habit2: -2 shutdown.target reached after = 1, -3 shutdown line with a garbage time = 0, -4 completion lines with garbage times only = 0, -5 escaped swap name with a leading-zero time = 1, -6 a start job, multi-user.target, odd unit names = 0" || { bad "habit2: habit.txt:"; sed 's/^/        /' "$BC/habit.txt" 2>&1; }
has_line "$BC/status.txt" 'habit.txt ok' && ok "habit2: habit.txt ok" || bad "habit2: habit status: $(grep habit "$BC/status.txt" 2>&1)"
[ ! -e "$C/jc/PWNED1" ] && [ ! -e "$C/jc/PWNED2" ] && ok "habit2: a time shaped like \$(command) never runs (journal text never becomes code)" || bad "habit2: a journal time ran as a command"
exp=$(head -n 6 "$C/jc/argv.log"); habit_argv "2 4 5 6"
[ "$(cat "$C/jc/argv.log" 2>/dev/null)" = "$exp" ] && ok "habit2: no completion query for the start-up whose shutdown line has a garbage time" || { bad "habit2: the argv differ:"; diff <(printf '%s\n' "$exp") "$C/jc/argv.log" 2>&1 | head -8 | sed 's/^/        /'; }

echo "== B2: failed unmounts are no habit (0, 0, 3, 4, 4 in the last five start-ups); one good unmount is"
run_case failmix failmix
[ "$(cat "$BC/habit.txt" 2>/dev/null)" = 'boot -2 completion 0 request 1
boot -3 completion 0 request 1
boot -4 completion 0 request 1
boot -5 completion 0 request 1
boot -6 completion 0 request 1' ] && ok "failmix: every start-up completion 0: a \"Failed unmounting\" line (JOB_RESULT failed, timeout or none) does not prove this PC logs a good shutdown" || { bad "failmix: habit.txt:"; sed 's/^/        /' "$BC/habit.txt" 2>&1; }
run_case onedone onedone
[ "$(cat "$BC/habit.txt" 2>/dev/null)" = 'boot -2 completion 0 request 1
boot -3 completion 0 request 1
boot -4 completion 1 request 1
boot -5 completion 0 request 1
boot -6 completion 0 request 1' ] && ok "onedone: -4's one good unmount (JOB_RESULT done) after its shutdown line = 1" || { bad "onedone: habit.txt:"; sed 's/^/        /' "$BC/habit.txt" 2>&1; }

echo "== a journalctl that hangs: its file says failed 124, the rest still ok"
run_case hang hang
[ "$SECS" -ge 19 ] && [ "$SECS" -le 28 ] && ok "the hanging call was stopped by timeout 20 (${SECS} s)" || bad "the run took ${SECS} s (want about 20)"
grep -qxF 'prev-ras.json failed 124' "$BC/status.txt" 2>/dev/null && ok "status.txt: prev-ras.json failed 124" || { bad "status.txt has no 'prev-ras.json failed 124':"; sed 's/^/        /' "$BC/status.txt" 2>&1; }
[ "$(grep -vxF 'prev-ras.json failed 124' "$BC/status.txt" 2>/dev/null)" = "$(grep -vxF 'prev-ras.json ok' <<<"$want_status")" ] && ok "... every other step still ok" || bad "the other steps did not all finish"
miss=""; for f in $FILES; do [ -f "$BC/$f" ] || miss="$miss $f"; done; [ -z "$miss" ] && ok "... and all 11 files are there" || bad "missing:$miss"

echo "== a journalctl that prints 50000 lines: prev-kernel.json is cut at 20000"
for m in flood flood-epipe; do
    run_case "$m" "$m"
    [ "$(wc -l <"$BC/prev-kernel.json" 2>/dev/null)" = 20000 ] && ok "$m: prev-kernel.json has 20000 lines" || bad "$m: prev-kernel.json has $(wc -l <"$BC/prev-kernel.json" 2>&1) lines"
    has_line "$BC/status.txt" 'prev-kernel.json ok' && ok "$m: ... and its status is ok (the cap, not an error; $([ $m = flood ] && echo 'SIGPIPE, 141' || echo 'SIGPIPE ignored as under systemd: exit 1'))" \
        || bad "$m: prev-kernel.json status: $(grep prev-kernel "$BC/status.txt" 2>&1)"
done

echo "== fewer start-ups in the journal"
run_case few few
[ "$(cat "$BC/habit.txt" 2>/dev/null)" = 'boot -2 completion 1 request 1
boot -3 completion 0 request 1' ] && ok "few: list.txt has boots -1..-3: habit.txt has two boot lines (-2, -3)" || { bad "few: habit.txt:"; sed 's/^/        /' "$BC/habit.txt" 2>&1; }
[ "$(grep -c -- ' -b -[4-6] ' "$C/jc/argv.log")" = 0 ] && ok "few: no query for a start-up the list does not have" || bad "few: queried missing boots"
run_case nopre nopre
for f in prev-markers.json prev-kernel.json prev-tail.json prev-logind.json prev-ras.json; do
    has_line "$BC/status.txt" "$f skipped no previous start-up in the journal" || bad "nopre: $f not skipped: $(grep "$f" "$BC/status.txt" 2>&1)"
done
[ "$(grep -c 'skipped no previous start-up in the journal' "$BC/status.txt" 2>/dev/null)" = 5 ] && ok "nopre: only this start-up in the journal: the five prev-*.json skipped, each says why" || bad "nopre: prev-* skips"
[ ! -s "$BC/habit.txt" ] && has_line "$BC/status.txt" 'habit.txt ok' && [ "$(wc -l <"$C/jc/argv.log")" = 1 ] && ok "nopre: habit.txt empty, only --list-boots was run" || bad "nopre: habit / calls"
has_line "$BC/status.txt" 'boot.txt ok' && ok "nopre: boot.txt still written" || bad "nopre: boot.txt"

echo "== the boot list fails: its line says so, the previous start-up's files are still read, habit.txt is skipped"
run_case listfail listfail
has_line "$BC/status.txt" 'list.txt failed 1' && ok "listfail: status.txt: list.txt failed 1" || { bad "listfail: list status"; sed 's/^/        /' "$BC/status.txt" 2>&1; }
[ "$(grep -c '^prev-.*\.json ok$' "$BC/status.txt" 2>/dev/null)" = 5 ] && [ "$(grep -c ' -b -1 ' "$C/jc/argv.log")" = 5 ] \
    && ok "listfail: the five -b -1 queries still ran, each ok" || { bad "listfail: prev-* not run"; sed 's/^/        /' "$BC/status.txt" 2>&1; }
has_line "$BC/status.txt" 'habit.txt skipped the list of start-ups could not be read' && [ ! -s "$BC/habit.txt" ] && [ "$(grep -c ' -b -[2-6] ' "$C/jc/argv.log")" = 0 ] \
    && ok "listfail: habit.txt skipped (the list of start-ups could not be read), no habit query" || bad "listfail: habit: $(grep habit "$BC/status.txt" 2>&1)"
has_line "$BC/status.txt" 'boot.txt ok' && ok "listfail: boot.txt still written" || bad "listfail: boot.txt"

echo "== an older journalctl that prints \"-- No entries --\" for a miss: not counted as a hit"
run_case noentries noentries
[ "$(cat "$BC/habit.txt" 2>/dev/null)" = 'boot -2 completion 1 request 1
boot -3 completion 0 request 1
boot -4 completion 0 request 0
boot -5 completion 1 request 1
boot -6 completion 0 request 1' ] && ok "noentries: habit.txt the same as with empty misses" || { bad "noentries: habit.txt:"; sed 's/^/        /' "$BC/habit.txt" 2>&1; }

echo "== fix 3: the 60 s time budget (a test budget of 2 s; the markers query takes 4 s)"
XENV=(SRS_ROOT_TEST_BC_BUDGET_S=2); run_case budget budget; XENV=()
[ "$(cat "$BC/status.txt" 2>/dev/null)" = 'list.txt ok
prev-markers.json ok
prev-kernel.json skipped time budget
prev-tail.json skipped time budget
prev-logind.json skipped time budget
prev-ras.json skipped time budget
pstore.txt ok
habit.txt skipped time budget
df.txt skipped no read-only path on this CPU
boot.txt ok' ] && ok "budget: once spent, every later journal step says 'skipped time budget'; pstore, df and boot.txt still done" || { bad "budget: status.txt:"; sed 's/^/        /' "$BC/status.txt" 2>&1; }
[ "$(wc -l <"$C/jc/argv.log")" = 2 ] && ok "budget: only the two queries before the budget ran" || bad "budget: $(wc -l <"$C/jc/argv.log") queries ran"
[ -s "$BC/boot.txt" ] && [ -z "$(find "$BC" -type f -newer "$BC/boot.txt")" ] && ok "budget: boot.txt present and still last" || bad "budget: boot.txt"
[ "$SECS" -le 8 ] && ok "budget: the run took ${SECS} s" || bad "budget: the run took ${SECS} s"

echo "== 4.3 re-review N1: the saved-records folder holds more files than are listed - the NEWEST are the ones listed"
# 70 old records in dated folders that sort before the new one's, as systemd-pstore names them (oldest first), then the new one
many_old() {   # many_old CASE N: N old saved records (17650000NN/dmesg.txt, a second apart) in the case's made-up /var folder
    local i d
    for i in $(seq 1 "$2"); do
        d=$T/case-$1/root/var/lib/systemd/pstore/$((1765000000 + i)); mkdir -p "$d"; printf 'old\n' >"$d/dmesg.txt"; touch -d @$((1765000000 + i)) "$d/dmesg.txt"
    done
}
many_old many 70
mkdir -p "$T/case-many/root/var/lib/systemd/pstore/1766000400"; printf 'new crash\n' >"$T/case-many/root/var/lib/systemd/pstore/1766000400/dmesg.txt"
touch -d @1766000401 "$T/case-many/root/var/lib/systemd/pstore/1766000400/dmesg.txt"
run_case many normal
has_line "$BC/pstore.txt" "1766000400/dmesg.txt 10 1766000401 var" && ok "many: 70 older saved records sort before it, and the new record is still listed" || { bad "many: the new record is not in pstore.txt:"; tail -3 "$BC/pstore.txt" 2>&1 | sed 's/^/        /'; }
[ "$(grep -c ' var$' "$BC/pstore.txt" 2>/dev/null)" = 64 ] && ok "many: 64 saved records listed (the limit stays)" || bad "many: $(grep -c ' var$' "$BC/pstore.txt" 2>&1) saved records listed, want 64"
has_line "$BC/pstore.txt" "1766000100/dmesg.txt 28 1766000101 var" && has_line "$BC/pstore.txt" "1765000070/dmesg.txt 4 1765000070 var" && ! grep -q '^1765000009/' "$BC/pstore.txt" && ! grep -q '^1765000001/' "$BC/pstore.txt" \
    && has_line "$BC/pstore.txt" "1765000010/dmesg.txt 4 1765000010 var" && ok "many: the 64 newest by their date (the 9 oldest are the ones left out)" || { bad "many: not the newest 64:"; head -3 "$BC/pstore.txt" 2>&1 | sed 's/^/        /'; }
has_line "$BC/pstore.txt" "dmesg-efi_pstore-1766000000001 22 1766000000" && ok "many: the firmware's own record is listed as before" || bad "many: the firmware's record is missing"
! grep -rq 'new crash' "$C/home" && ok "many: no record's contents were copied" || bad "many: a record's contents reached the cache"
many_old cap 61
mkdir -p "$T/case-cap/root/var/lib/systemd/pstore/1766000400"; printf 'new crash\n' >"$T/case-cap/root/var/lib/systemd/pstore/1766000400/dmesg.txt"
touch -d @1766000401 "$T/case-cap/root/var/lib/systemd/pstore/1766000400/dmesg.txt"
run_case cap normal
[ "$(grep -c ' var$' "$BC/pstore.txt" 2>/dev/null)" = 64 ] && has_line "$BC/pstore.txt" "1766000400/dmesg.txt 10 1766000401 var" && has_line "$BC/pstore.txt" "1765000001/dmesg.txt 4 1765000001 var" \
    && ok "cap: exactly 64 saved records: every one listed, the oldest and the newest too" || { bad "cap: $(grep -c ' var$' "$BC/pstore.txt" 2>&1) listed:"; tail -2 "$BC/pstore.txt" 2>&1 | sed 's/^/        /'; }
[ "$(grep ' var$' "$BC/pstore.txt" 2>/dev/null | sed -n '1p;$p' | tr '\n' '|')" = "1765000001/dmesg.txt 4 1765000001 var|1766000200/sub/dmesg-efi_pstore-176600020001001 27 1766000201 var|" ] \
    && ok "cap: in the order they were always listed (by name, the deeper folders last)" || bad "cap: order: $(grep ' var$' "$BC/pstore.txt" 2>/dev/null | sed -n '1p;$p' | tr '\n' '|')"

# more names than are looked at (4096): 4200 old files in one old folder sort before the new record's folder - the names are
# looked at from the end of the sorted list, so the new record is seen
mkdir -p "$T/case-huge/root/var/lib/systemd/pstore/1765000000" "$T/case-huge/root/var/lib/systemd/pstore/1766000400"
(cd "$T/case-huge/root/var/lib/systemd/pstore/1765000000" && seq -f 'part-%04g' 1 4200 | xargs touch -d @1765000000)
printf 'new crash\n' >"$T/case-huge/root/var/lib/systemd/pstore/1766000400/dmesg.txt"; touch -d @1766000401 "$T/case-huge/root/var/lib/systemd/pstore/1766000400/dmesg.txt"
run_case huge normal
has_line "$BC/pstore.txt" "1766000400/dmesg.txt 10 1766000401 var" && [ "$(grep -c ' var$' "$BC/pstore.txt" 2>/dev/null)" = 64 ] && has_line "$BC/status.txt" "pstore.txt ok" \
    && ok "huge: 4200 older files before it, more than are looked at: the new record is still listed, 64 in all" || { bad "huge: $(grep -c ' var$' "$BC/pstore.txt" 2>&1) listed:"; tail -2 "$BC/pstore.txt" 2>&1 | sed 's/^/        /'; }
has_line "$BC/pstore.txt" "1765000000/part-4200 0 1765000000 var" && ! grep -q '^1765000000/part-0001 ' "$BC/pstore.txt" && ok "huge: of the old files with one date, the later names are the ones kept" || bad "huge: which old files: $(sed -n '2,3p' "$BC/pstore.txt" 2>&1 | tr '\n' '|')"
[ "$SECS" -le 8 ] && ok "huge: the run took ${SECS} s" || bad "huge: the run took ${SECS} s"

echo "== not root and no seams: nothing real is read (fails closed)"
run_case noseam normal noseam
[ ! -s "$C/jc/argv.log" ] && ok "noseam: no journalctl ran" || bad "noseam: the stand-in ran"
[ "$(grep -c 'skipped' "$BC/status.txt" 2>/dev/null)" = 10 ] && [ ! -e "$BC/boot.txt" ] && ok "noseam: every step skipped (no journal, no pstore, no boot ID: boot.txt not written)" || { bad "noseam: status"; sed 's/^/        /' "$BC/status.txt" 2>&1; }

echo "== the real srs-root.sh, as this user, with the journalctl seam set: still only the dry run, nothing run"
if [ "$(id -u)" = 0 ]; then
    echo "  skip  this test is root, and srs-root is never run as root by a test"
else
    R=$T/real; mkdir -p "$R/home" "$R/jc"; mkstandin "$R/jc"; echo normal >"$R/jc/mode"; RS=$(snap "$R/home")
    out=$(cd "$R" && env -u PKEXEC_UID -u SUDO_UID SRS_ROOT_TEST_HOME="$R/home" SRS_ROOT_TEST_DRYRUN=1 SRS_ROOT_TEST_JOURNALCTL="$R/jc/journalctl" bash "$SCRIPT" 2>&1); rc=$?
    [ $rc = 0 ] && grep -qF "dry run (test): would collect" <<<"$out" && [ ! -e "$R/jc/argv.log" ] && [ "$(snap "$R/home")" = "$RS" ] \
        && ok "the dry run stops before the collection: the stand-in was never called, the home untouched" || bad "dry run: exit $rc: $out"
    out=$(cd "$R" && env -u PKEXEC_UID -u SUDO_UID SRS_ROOT_TEST_HOME="$R/home" SRS_ROOT_TEST_JOURNALCTL="$R/jc/journalctl" bash "$SCRIPT" 2>&1); rc=$?
    [ $rc = 2 ] && grep -qF "needs root" <<<"$out" && [ ! -e "$R/jc/argv.log" ] && ok "without the dry run: needs root, exit 2, nothing run" || bad "no dry run: exit $rc: $out"
fi

srs_rt_check || { fail=1; nbad=$((nbad + 1)); }
echo "srs-root-bootcheck-test: $nok ok, $nbad bad"
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
