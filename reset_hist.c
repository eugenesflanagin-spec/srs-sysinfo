/* reset_hist.c - Reset history: "Why did my PC restart?" (SRS 4.2.1). See reset_hist.h.
 *
 * Read only: journalctl (as the user, a fixed argument list and environment, no shell, a time limit) and a listing of the
 * two pstore folders. Never root, never a write.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "reset_hist.h"

#include "mce_monitor.h"
#include "sec.h"
#include "tjson.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define ID_LOGIND_SHUTDOWN "98268866d1d54a499c4e98921d93bc40"   /* systemd-logind: "System is rebooting." and the like */
#define ID_UNIT_STARTED    "39f53479d3a045ac8e11786248231fbf"   /* systemd: "Reached target ..." (with UNIT=) */
#define ID_JOURNAL_STOP    "d93fb3c9c24d451a97cea615ce59c00b"   /* systemd-journald: "Journal stopped" */
#define ID_JOURNAL_START   "f77379a8490b408bbe5f6940505a777b"   /* systemd-journald: "Journal started" */
#define ID_UNIT_STOPPED    "9d1aaa27d60140bd96365438aad20286"   /* systemd: a unit stopped ("Unmounted /home.", "Failed unmounting /home.") */
#define ID_UNIT_RESULT     "d9b373ed55a64feb8242e02dbe79a49c"   /* systemd: "X: Failed with result 'timeout'." (with UNIT_RESULT=) */

static int testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void when(long long us, char *b, size_t n);

static void note(rh_report *r, const char *s)
{
    int i;
    for (i = 0; i < r->nnote; i++) if (!strcmp(r->note[i], s)) return;
    if (r->nnote < (int)(sizeof r->note / sizeof r->note[0])) snprintf(r->note[r->nnote++], sizeof r->note[0], "%s", s);
}

static rh_boot *find_boot(rh_report *r, const char *id)
{
    int i;
    for (i = 0; i < r->nboot; i++) if (!strcmp(r->boot[i].id, id)) return &r->boot[i];
    return NULL;
}

/* ---- the boot list ---- */

static int is_id(const char *s)
{
    int n = 0;
    for (; s[n]; n++) if (!((s[n] >= '0' && s[n] <= '9') || (s[n] >= 'a' && s[n] <= 'f'))) return 0;
    return n == 32;
}

/* "Mon 2026-12-14 13:11:43 UTC" at p (spaces first are skipped): the time in UTC microseconds, *end after it; 0 = none */
static long long parse_when(const char *p, const char **end)
{
    struct tm tm;
    int y, mo, d, h, mi, s, n = 0;
    while (*p == ' ' || *p == '\t') p++;
    while (*p && *p != ' ') p++;   /* the weekday */
    if (sscanf(p, " %d-%d-%d %d:%d:%d%n", &y, &mo, &d, &h, &mi, &s, &n) != 6) return 0;
    p += n;
    while (*p == ' ') p++;
    while (*p && *p != ' ' && (unsigned char)*p < 0x80) p++;   /* the zone ("UTC") */
    if (end) *end = p;
    memset(&tm, 0, sizeof tm);
    tm.tm_year = y - 1900; tm.tm_mon = mo - 1; tm.tm_mday = d; tm.tm_hour = h; tm.tm_min = mi; tm.tm_sec = s;
    return (long long)timegm(&tm) * 1000000LL;
}

/* a time in microseconds from the journal's JSON, as a whole number; 0 (not known) for one that is not finite, negative or
   past the year 9999 (no cast of an absurd value: 1e300 would not fit in a long long) */
static long long us_ok(double d)
{
    return d == d && d > 0 && d < 253402300800e6 ? (long long)d : 0;
}

int rh_parse_boots(rh_report *r, const char *text, int wanted)
{
    rh_boot *all;
    int n = 0, cap = 4096, i, keep;
    const char *p = text ? text : "";
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
    if (!(all = calloc((size_t)cap, sizeof *all))) return -1;
    if (*p == '[') {   /* journalctl --list-boots -o json */
        /* the array walked element by element (tj_at stops at TJ_MAX_ELEMS, which would keep the OLDEST 4096; a journal
           can list more start-ups than that: Fable review finding 8). Every step moves on, so the walk ends */
        const char *e = tj_ws(p + 1), *nx;
        for (; *e && *e != ']' && (nx = tj_skip(e, 0)); e = tj_ws(nx), e = *e == ',' ? tj_ws(e + 1) : e) {
            const char *v;
            double d;
            int idx;
            rh_boot *b = &all[n % cap];   /* (a ring: past cap entries the oldest are overwritten, so the newest stay) */
            memset(b, 0, sizeof *b);
            if (!(v = tj_key(e, "boot_id")) || !tj_text(v, b->id, sizeof b->id) || !is_id(b->id)) continue;
            if ((v = tj_key(e, "index")) && tj_num(v, &idx)) b->index = idx;
            if ((v = tj_key(e, "first_entry")) && tj_decimal(v, &d) != v) b->first_us = us_ok(d);
            if ((v = tj_key(e, "last_entry")) && tj_decimal(v, &d) != v) b->last_us = us_ok(d);
            n++;
        }
    } else {   /* the plain table: "IDX BOOT ID FIRST ENTRY LAST ENTRY" (or none), then " -1 <id> <when> <when>" ("—" between them on older systemd) */
        while (*p) {
            const char *nl = strchr(p, '\n'), *q;
            char line[512], id[64];
            int idx, k = 0;
            size_t len = nl ? (size_t)(nl - p) : strlen(p);
            if (len >= sizeof line) len = sizeof line - 1;
            memcpy(line, p, len); line[len] = 0;
            p = nl ? nl + 1 : p + strlen(p);
            if (sscanf(line, " %d %63s%n", &idx, id, &k) != 2 || !is_id(id)) continue;
            {
                rh_boot *b = &all[n % cap];
                memset(b, 0, sizeof *b);
                snprintf(b->id, sizeof b->id, "%s", id);
                b->index = idx;
                q = line + k;
                if ((b->first_us = parse_when(q, &q))) {
                    while (*q == ' ' || (unsigned char)*q >= 0x80) q++;   /* " ", or "—" (an em dash) */
                    b->last_us = parse_when(q, NULL);
                }
            }
            n++;
        }
    }
    if (!n) { free(all); return -1; }
    keep = wanted < 1 ? 1 : wanted > RH_MAX_BOOTS ? RH_MAX_BOOTS : wanted;
    if (keep > n) keep = n;
    r->nboot = keep;
    r->nall = n;
    for (i = 0; i < keep; i++) r->boot[i] = all[(n - keep + i) % cap];   /* journalctl lists the oldest first: keep the newest */
    free(all);
    return keep;
}

/* ---- shutdown lines ---- */

static int kind_of_message(const char *m)
{
    /* a soft reboot keeps the kernel and the boot ID: not an end. logind says "System userspace is rebooting." for it
       (systemd 254 and newer), which would otherwise match "rebooting" below */
    if (strstr(m, "soft-reboot") || strstr(m, "userspace is rebooting") || strstr(m, "userspace reboot")) return 0;
    if (strstr(m, "kexec")) return RH_KEXEC;
    if (strstr(m, "rebooting")) return RH_RESTART;
    if (strstr(m, "powering down") || strstr(m, "power off") || strstr(m, "powering off")) return RH_POWEROFF;
    if (strstr(m, "halting")) return RH_HALT;
    return RH_CLEAN;
}

static int kind_of_unit(const char *u)
{
    if (!strcmp(u, "reboot.target")) return RH_RESTART;
    if (!strcmp(u, "poweroff.target")) return RH_POWEROFF;
    if (!strcmp(u, "halt.target")) return RH_HALT;
    if (!strcmp(u, "kexec.target")) return RH_KEXEC;
    if (!strcmp(u, "shutdown.target") || !strcmp(u, "final.target")) return RH_CLEAN;
    return 0;
}

/* (4.3) a target whose "Reached target" line means the shutdown got that far: a completion line */
static int done_target(const char *u)
{
    static const char *const t[] = { "umount.target", "final.target", "shutdown.target", "reboot.target", "poweroff.target",
                                      "halt.target", "kexec.target" };
    size_t i;
    for (i = 0; i < sizeof t / sizeof t[0]; i++) if (!strcmp(u, t[i])) return 1;
    return 0;
}

static int ends_with(const char *s, const char *tail)
{
    size_t a = strlen(s), b = strlen(tail);
    return a > b && !strcmp(s + a - b, tail);
}

void rh_marker(rh_report *r, const char *json)
{
    /* (unit: room for a long escaped mount unit name, so its ".mount" end is still read) */
    char id[64] = "", mid[64] = "", unit[512] = "", msg[200] = "", ts[32] = "", jtype[32] = "", uresult[32] = "", jresult[32] = "";
    const char *v;
    rh_boot *b;
    long long t;
    int kind = 0;
    if (!json || *json != '{') return;
    if ((v = tj_key(json, "_BOOT_ID"))) tj_text(v, id, sizeof id);
    if ((v = tj_key(json, "MESSAGE_ID"))) tj_text(v, mid, sizeof mid);
    if ((v = tj_key(json, "UNIT"))) tj_text(v, unit, sizeof unit);
    if ((v = tj_key(json, "MESSAGE"))) tj_text(v, msg, sizeof msg);
    if ((v = tj_key(json, "__REALTIME_TIMESTAMP"))) tj_text(v, ts, sizeof ts);
    if ((v = tj_key(json, "JOB_TYPE"))) tj_text(v, jtype, sizeof jtype);
    if ((v = tj_key(json, "UNIT_RESULT"))) tj_text(v, uresult, sizeof uresult);
    if ((v = tj_key(json, "JOB_RESULT"))) tj_text(v, jresult, sizeof jresult);
    if (!(b = find_boot(r, id))) return;
    t = strtoll(ts, NULL, 10);   /* (saturates on an absurd value instead of overflowing) */
    if (!strcmp(mid, ID_JOURNAL_STOP)) { if (t > b->jstop_us) b->jstop_us = t; return; }
    if (!strcmp(mid, ID_JOURNAL_START)) { if (t > b->jstart_us) b->jstart_us = t; return; }
    /* (4.3) completion and hang lines: the newest of each, whatever their time; rh_classify keeps only those at or after the
       shutdown line (a USB stick unmounted during the session, a service that timed out at start: no shutdown). The fields
       are checked here, not only in the query: srs-root's dump (Task 12) comes unfiltered */
    if (!strcmp(mid, ID_UNIT_STOPPED)) {   /* an unmount or swapoff stop job, whatever its JOB_RESULT ("Failed unmounting" too) */
        if (!strcmp(jtype, "stop") && (ends_with(unit, ".mount") || ends_with(unit, ".swap"))) {
            if (t > b->done_us) b->done_us = t;
            /* 4.3 final review (B2): only a job that succeeded proves that this PC stores a good shutdown's lines (a PC that
               logs at notice level stores "Failed unmounting /home." and never "Unmounted /home.") */
            if (!strcmp(jresult, "done") && t > b->proof_us) b->proof_us = t;
        }
        return;
    }
    if (!strcmp(mid, ID_UNIT_RESULT)) {   /* a unit that failed because it timed out (a stop job that hung) */
        /* only the system manager's (UNIT=): a user manager's unit (USER_UNIT=, no UNIT) timing out while the session ends
           does not hold the shutdown up (the author's PC: a libpod scope after the unmounts, then a clean restart) */
        if (!strcmp(uresult, "timeout") && unit[0] && t > 0 && t >= b->hang_us) {
            b->hang_us = t;
            /* (4.3 final review: whole or not at all - a name cut in the middle can leave half a UUID, which no redaction knows) */
            snprintf(b->hang_unit, sizeof b->hang_unit, "%s", strlen(unit) < sizeof b->hang_unit ? unit : RH_UNIT_TOO_LONG);
        }
        return;
    }
    if (!strcmp(mid, ID_LOGIND_SHUTDOWN)) kind = kind_of_message(msg);
    else if (!strcmp(mid, ID_UNIT_STARTED)) {
        if (done_target(unit) && t > b->done_us) b->done_us = t;   /* (also the shutdown line when it names a kind: see below) */
        if (done_target(unit) && t > b->proof_us) b->proof_us = t;
        kind = kind_of_unit(unit);
    }
    if (!kind) return;
    if (!b->shut_us || (t > 0 && t < b->shut_us)) b->shut_us = t;
    if (!b->shut_kind || (b->shut_kind == RH_CLEAN && kind != RH_CLEAN)) b->shut_kind = kind;   /* a named kind beats plain "shutdown" */
}

/* ---- one start-up's kernel lines ---- */

typedef struct { rh_boot *b; char *mce; size_t used, cap; } kacc;

static void fch_line(rh_boot *b, const char *line)
{
    const char *p = strstr(line, "Previous system reset reason [0x"), *t;
    unsigned long v;
    char *end;
    size_t n;
    if (!p) return;
    p += strlen("Previous system reset reason [");
    v = strtoul(p, &end, 16);
    if (end == p || *end != ']') return;
    t = end + 1;
    if (*t == ':') t++;
    while (*t == ' ') t++;
    if (!b->fch_have) { b->fch_have = 1; b->fch = (unsigned)v; }
    else if ((unsigned)v != b->fch) { b->fch_other = 1; return; }
    if (!*t || strstr(b->fch_text, t)) return;   /* the kernel prints the same value once per named bit */
    n = strlen(b->fch_text);
    snprintf(b->fch_text + n, sizeof b->fch_text - n, "%s%s", n ? "; " : "", t);
}

static void k_line(kacc *a, const char *line)
{
    size_t l;
    if (!*line) return;
    a->b->kernel_lines++;
    fch_line(a->b, line);
    if (!strstr(line, "[Hardware Error]") && !strstr(line, "mce:") && !strstr(line, "Machine check")) return;
    l = strlen(line);
    if (a->used + l + 2 > a->cap) {
        char *x;
        size_t nc = a->cap ? a->cap * 2 : 1 << 14;
        while (nc < a->used + l + 2) nc *= 2;   /* (Fable review finding 4: one long line can need more than one doubling) */
        if (nc > (8u << 20) || !(x = realloc(a->mce, nc))) return;   /* more than 8 MB of machine-check lines: the rest uncounted */
        a->mce = x; a->cap = nc;
    }
    memcpy(a->mce + a->used, line, l);
    a->used += l;
    a->mce[a->used++] = '\n';
    a->mce[a->used] = 0;
}

static void k_done(kacc *a)
{
    mcm_event *ev;
    int n, i;
    if (!a->mce) return;
    if ((ev = calloc(RH_MCE_MAX, sizeof *ev))) {
        n = mcm_events(a->mce, ev, RH_MCE_MAX);
        for (i = 0; i < n; i++) {
            if (ev[i].kind == MCM_CORRECTED) a->b->mce_corr++;
            else a->b->mce_other++;
        }
        if (n >= RH_MCE_MAX) a->b->mce_more = 1;
        free(ev);
    }
    free(a->mce);
    a->mce = NULL; a->used = a->cap = 0;
}

void rh_kernel_text(rh_boot *b, const char *text)
{
    kacc a = { b, NULL, 0, 0 };
    const char *p = text ? text : "";
    char *line;
    b->kernel_read = 1;
    if (!(line = malloc(strlen(p) + 1))) return;   /* (any line length, as the journal gives them: up to 1 MB) */
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        memcpy(line, p, len); line[len] = 0;
        if (len && line[len - 1] == '\r') line[len - 1] = 0;
        k_line(&a, line);
        p = nl ? nl + 1 : p + strlen(p);
    }
    free(line);
    k_done(&a);
}

/* ---- pstore ---- */

void rh_pstore_add(rh_report *r, const char *name, long long t, long long size, int var)
{
    rh_pstore *s;
    if (t < 0 || t > 253402300799LL) t = 0;   /* a time before 1970 or past the year 9999: not known (never multiplied past a long long) */
    /* the table is full: the NEWEST records are the ones kept (4.3 re-review, N1: a folder of saved records only grows, and
       the record of the last crash must not be the one left out). The oldest kept one goes when this one is newer; the
       rest keep the order they were met in; a time not known counts as the oldest */
    if (r->npstore >= RH_MAX_PSTORE) {
        int old = 0, i;
        r->pstore_more++;
        for (i = 1; i < r->npstore; i++) if (r->ps[i].t < r->ps[old].t) old = i;
        if (t <= r->ps[old].t) return;
        memmove(&r->ps[old], &r->ps[old + 1], (size_t)(r->npstore - old - 1) * sizeof r->ps[0]);
        r->npstore--;
    }
    s = &r->ps[r->npstore++];
    snprintf(s->name, sizeof s->name, "%s", name);
    s->t = t; s->size = size; s->var = var;
}

/* ---- how each start-up ended ---- */

int rh_fch_fault(unsigned v)
{
    /* the kernel's table (arch/x86/kernel/cpu/amd.c, s5_reset_reason_txt): 0 thermal pin BP_THERMTRIP_L, 9 internal CPU thermal
       limit, 23 internal CPU shutdown event, 25 hardware watchdog, 27 data fabric sync flood, 29 FCH and MP1 failed warm reset
       handshake, 30 parity error, 31 software sync flood */
    const unsigned fault = (1u << 0) | (1u << 9) | (1u << 23) | (1u << 25) | (1u << 27) | (1u << 29) | (1u << 30) | (1u << 31);
    return (v & fault) != 0;
}

const char *rh_end_words(int end)
{
    switch (end) {
    case RH_RUNNING:  return "Still running";
    case RH_RESTART:  return "Clean restart";
    case RH_POWEROFF: return "Clean power off";
    case RH_HALT:     return "Clean halt";
    case RH_KEXEC:    return "Clean restart (kexec)";
    case RH_CLEAN:    return "Clean shutdown";
    case RH_BEGAN:    return "Shutdown began, log ran on";
    case RH_ABRUPT:   return "Ended abruptly";
    case RH_UNFINISHED: return "Shutdown started but did not finish";
    default:          return "Not known";
    }
}

/* journald stops when the initrd hands over and when it is restarted; each time a "Journal started" follows. Only a stop with
   no start after it, near the log's end, is the end of the start-up */
static int journal_stop_ends(const rh_boot *b)
{
    return b->jstop_us > 0 && b->jstop_us >= b->jstart_us && b->last_us > 0
           && b->last_us - b->jstop_us <= (long long)RH_BEGAN_SECS * 1000000LL;
}

/* (4.3) the last completion line that counts: at or after the shutdown line ("Reached target reboot.target" is both), or a
   "Journal stopped" that ends the start-up; 0 = none. A start-up with no shutdown line has only the journal's stop */
static long long completion_us(const rh_boot *b)
{
    long long d = b->shut_kind && b->done_us > 0 && b->done_us >= b->shut_us ? b->done_us : 0;
    if (journal_stop_ends(b) && (b->shut_kind ? b->jstop_us >= b->shut_us : 1) && b->jstop_us > d) d = b->jstop_us;
    return d;
}

int rh_habit_proof(const rh_boot *b)
{
    if (!b || !b->shut_kind) return 0;
    if (b->proof_us > 0 && b->proof_us >= b->shut_us) return 1;
    return journal_stop_ends(b) && b->jstop_us >= b->shut_us;
}

void rh_classify(rh_report *r)
{
    int i, j;
    for (i = 0; i < r->nboot; i++) {   /* the journal's boot list is oldest first: newest first from here on */
        j = r->nboot - 1 - i;
        if (i < j) { rh_boot t = r->boot[i]; r->boot[i] = r->boot[j]; r->boot[j] = t; }
    }
    for (i = 0; i < r->nboot; i++) {
        rh_boot *b = &r->boot[i];
        b->journal_stopped = journal_stop_ends(b);
        /* (4.3) only completion and hang lines at or after the shutdown line are kept (none without one, but the journal's stop) */
        b->done_us = completion_us(b);
        if (!b->shut_kind || b->hang_us < b->shut_us) { b->hang_us = 0; b->hang_unit[0] = 0; }
        b->certain = 0;
        if (b->index == 0) b->end = RH_RUNNING;
        else if (!r->markers_read) b->end = RH_UNKNOWN;
        /* (4.3) a shutdown line: certain only when it finished - a completion at or after the last stop-job timeout (the
           author's 12-19 power off: a timeout, then /home's unmount). Tested before "began" (4.3 final review, B13): a
           shutdown that took longer than RH_BEGAN_SECS and then finished is a finished shutdown, as Boot Check says.
           Without one, this PC's habit decides: if its earlier shutdowns logged lines that prove a good shutdown is logged
           here, it did not finish (a timeout named the unit; with none PID 1 froze and wrote nothing more); if they never
           did (notice level: a timeout is logged, a good unmount is not), it is clean, less certain, and a timeout is kept
           to show */
        else if (b->shut_kind && b->done_us > 0 && b->done_us >= b->hang_us) { b->end = b->shut_kind; b->certain = 1; }
        else if (b->shut_kind && b->last_us > 0 && b->shut_us > 0 && b->last_us - b->shut_us > (long long)RH_BEGAN_SECS * 1000000LL) b->end = RH_BEGAN;
        else if (b->shut_kind && r->habit_completion) b->end = RH_UNFINISHED;
        else if (b->shut_kind) b->end = b->shut_kind;
        else if (b->journal_stopped) { b->end = RH_CLEAN; b->certain = 1; }
        else if (b->kernel_lines > 0) b->end = RH_ABRUPT;
        else b->end = RH_UNKNOWN;
        b->pstore = 0;
    }
    /* pstore records to their start-ups: the firmware's own store (/sys/fs/pstore) is dated when it was written (in the start-up
       that crashed); systemd-pstore's copies are dated when it saved them (at the NEXT start-up), so they go to the one before */
    for (i = 0; i < r->npstore; i++) {
        long long t = r->ps[i].t * 1000000LL;
        if (!r->ps[i].t) continue;
        for (j = 0; j < r->nboot; j++) {
            long long from = r->boot[j].first_us, to = j > 0 ? r->boot[j - 1].first_us : 0;
            if (!from || t < from || (to && t >= to)) continue;
            if (!r->ps[i].var) r->boot[j].pstore++;
            else if (j + 1 < r->nboot) r->boot[j + 1].pstore++;
            break;
        }
    }
}

/* ---- running journalctl ---- */

static const char *journalctl_path(void)
{
    if (access("/usr/bin/journalctl", X_OK) == 0) return "/usr/bin/journalctl";
    if (access("/bin/journalctl", X_OK) == 0) return "/bin/journalctl";
    return "";
}

typedef void (*line_fn)(void *ctx, char *line);

/* journalctl with argv (argv[0] = "journalctl"), each line of its output to fn. 1 = ran (exit 0, or lines came; when it
   ended with an error status or was killed after some lines, why says so: what came may be incomplete), 0 = no journalctl
   here (why says so), -1 = it failed (why says why). secs = this run's time limit */
static int run_journal(const char *const *argv, line_fn fn, void *ctx, int secs, char *why, size_t wn)
{
    /* a small fixed environment: no colours, no pager, the C locale, times in UTC (the plain boot list is read in UTC) */
    char pathv[600] = "PATH=/usr/bin:/bin";
    char *envp[] = { pathv, "LC_ALL=C", "TZ=UTC", "SYSTEMD_COLORS=0", "NO_COLOR=1", "SYSTEMD_PAGER=", "SYSTEMD_LESS=", NULL };
    const char *prog = journalctl_path();
    char *buf;
    size_t cap = 1 << 16, used = 0, total = 0;
    int pfd[2], st = 0, timed_out = 0, too_big = 0, broken = 0, reaped = 0, search = 0, lines = 0, skip = 0;
    long long deadline = now_ms() + (long long)secs * 1000;
    pid_t pid;
    why[0] = 0;
    if (testing()) {   /* a stand-in program only; the real journal is never read in a test */
        const char *h = getenv("SRS_TEST_RESETS_JOURNALCTL");
        if (!h || h[0] != '/') { snprintf(why, wn, "test mode: the systemd journal is never read"); return 0; }
        prog = h;
    }
    if (!prog[0]) {   /* not in /usr/bin or /bin: the user's own PATH (it runs as the user either way) */
        const char *up = getenv("PATH");
        prog = "journalctl";
        search = 1;
        if (up && *up) snprintf(pathv, sizeof pathv, "PATH=%s", up);
    }
    if (pipe2(pfd, O_CLOEXEC)) { snprintf(why, wn, "the systemd journal could not be read (%s)", strerror(errno)); return -1; }
    pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); snprintf(why, wn, "the systemd journal could not be read (%s)", strerror(errno)); return -1; }
    if (!pid) {
        int dn;
        if (pfd[1] == 1) fcntl(1, F_SETFD, 0);
        else dup2(pfd[1], 1);
        dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            if (dn != 0) dup2(dn, 0);
            if (dn != 2) dup2(dn, 2);
            if (dn > 2) close(dn);
        }
        if (search) execvpe(prog, (char *const *)argv, envp);
        else execve(prog, (char *const *)argv, envp);
        _exit(127);
    }
    close(pfd[1]);
    if (!(buf = malloc(cap))) broken = 1;
    else buf[0] = 0;
    while (buf) {
        struct pollfd pf = { pfd[0], POLLIN, 0 };
        long long left = deadline - now_ms();
        ssize_t l;
        int pr;
        if (left <= 0 || (pr = poll(&pf, 1, (int)left)) == 0) { timed_out = 1; break; }
        if (pr < 0) { if (errno == EINTR) continue; broken = 1; break; }
        if (used + 4096 > cap) {
            char *x;
            if (cap >= (1u << 20)) { used = 0; skip = 1; }   /* one line over 1 MB: dropped, up to its end (its tail is no line of its own) */
            else { cap *= 2; if (!(x = realloc(buf, cap))) { broken = 1; break; } buf = x; }
        }
        l = read(pfd[0], buf + used, cap - used - 1);
        if (l < 0 && errno == EINTR) continue;
        if (l < 0) { broken = 1; break; }
        if (l == 0) break;
        {   /* (a NUL byte in a line would hide the rest of what was read: shown as a space) */
            size_t k;
            for (k = used; k < used + (size_t)l; k++) if (!buf[k]) buf[k] = ' ';
        }
        used += (size_t)l;
        total += (size_t)l;
        buf[used] = 0;
        {
            char *s = buf, *nl;
            while ((nl = strchr(s, '\n'))) {
                *nl = 0;
                if (skip) skip = 0;   /* (the end of a dropped line) */
                else { fn(ctx, s); lines++; }
                s = nl + 1;
            }
            used = strlen(s);
            memmove(buf, s, used + 1);
        }
        if (total > (64u << 20)) { too_big = 1; break; }
    }
    if (buf && used && !skip && !timed_out && !too_big && !broken) { fn(ctx, buf); lines++; }   /* a last line without its newline */
    close(pfd[0]);
    free(buf);
    if (!timed_out && !too_big && !broken)
        for (;;) {
            pid_t w = waitpid(pid, &st, WNOHANG);
            if (w == pid) { reaped = 1; break; }
            if (w < 0 && errno != EINTR) { reaped = 1; st = 0; break; }
            if (now_ms() >= deadline) { timed_out = 1; break; }
            { struct timespec ts = { 0, 20 * 1000000L }; nanosleep(&ts, NULL); }
        }
    if (!reaped) {
        kill(pid, SIGKILL);   /* our own child, by its PID */
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    }
    if (!timed_out && !too_big && WIFEXITED(st) && WEXITSTATUS(st) == 127) { snprintf(why, wn, "there is no journalctl on this PC (not a systemd system?)"); return 0; }
    if (timed_out) { snprintf(why, wn, "reading the systemd journal took longer than %d s and was stopped", secs); return -1; }
    if (too_big) { snprintf(why, wn, "the systemd journal gave more than 64 MB; the rest was not read"); return -1; }
    if (broken) { snprintf(why, wn, "the systemd journal could not be read to the end (out of memory or a read error)"); return -1; }
    if (WIFEXITED(st) && WEXITSTATUS(st) && !lines) { snprintf(why, wn, "journalctl ended with status %d and gave nothing", WEXITSTATUS(st)); return -1; }
    if (WIFSIGNALED(st) && !lines) { snprintf(why, wn, "journalctl was ended by signal %d and gave nothing", WTERMSIG(st)); return -1; }
    /* (Fable review finding 8: an error status or a signal after some lines - what came may be only part of it) */
    if (WIFEXITED(st) && WEXITSTATUS(st)) snprintf(why, wn, "journalctl ended with status %d after %d line%s", WEXITSTATUS(st), lines, lines == 1 ? "" : "s");
    else if (WIFSIGNALED(st)) snprintf(why, wn, "journalctl was ended by signal %d after %d line%s", WTERMSIG(st), lines, lines == 1 ? "" : "s");
    return 1;
}

typedef struct { char *p; size_t used, cap; int oom; } gbuf;
static void gather(void *ctx, char *line)
{
    gbuf *g = ctx;
    size_t l = strlen(line);
    if (g->oom) return;
    if (g->used + l + 2 > g->cap) {
        size_t nc = g->cap ? g->cap * 2 : 1 << 14;
        char *x;
        while (nc < g->used + l + 2) nc *= 2;
        if (nc > (16u << 20) || !(x = realloc(g->p, nc))) { g->oom = 1; return; }
        g->p = x; g->cap = nc;
    }
    memcpy(g->p + g->used, line, l);
    g->used += l;
    g->p[g->used++] = '\n';
    g->p[g->used] = 0;
}

static void marker_line(void *ctx, char *line) { rh_marker(ctx, line); }
static void kernel_line(void *ctx, char *line) { k_line(ctx, line); }

/* (4.3) rh_journal_lines: the first whole lines that fit in out */
typedef struct { char *out; size_t n, used; int lines, full; } jlbuf;
static void jl_line(void *ctx, char *line)
{
    jlbuf *j = ctx;
    size_t l = strlen(line);
    if (j->full) return;
    if (j->used + l + 2 > j->n) { j->full = 1; return; }   /* (a line that does not fit ends what is kept: no gaps) */
    memcpy(j->out + j->used, line, l);
    j->used += l;
    j->out[j->used++] = '\n';
    j->out[j->used] = 0;
    j->lines++;
}

int rh_journal_lines(const char *const *argv, char *out, size_t n)
{
    char why[300];
    jlbuf j = { out, n, 0, 0, 0 };
    if (!argv || !argv[0] || !out || !n) return -1;
    out[0] = 0;
    if (run_journal(argv, jl_line, &j, RH_JOURNAL_SECS, why, sizeof why) != 1) {
        /* 4.3 final review (B8): a query with no -n asks for the OLDEST lines (this start-up's kernel lines, where the reset
           reason is): when it was stopped by the size or time limit, the first lines that fitted are still those lines, so
           they are kept. A query with -n asks for the newest, and the boot list ends with the newest start-ups: a run cut
           short is missing just them, and stays a failure */
        int bounded = 0;
        for (int i = 1; argv[i]; i++) bounded |= !strcmp(argv[i], "-n") || !strcmp(argv[i], "--list-boots");
        if (bounded || !j.lines) { out[0] = 0; return -1; }
    }
    return j.lines;
}

/* ---- pstore folders ---- */

static int list_pstore(rh_report *r, const char *dir, int var, int depth, const char *rel)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d) return errno == ENOENT ? 0 : errno == EACCES || errno == EPERM ? -1 : 0;
    while ((e = readdir(d))) {
        char path[1024], name[320];
        struct stat sb;
        if (e->d_name[0] == '.') continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        snprintf(name, sizeof name, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name);
        if (lstat(path, &sb)) continue;
        if (S_ISDIR(sb.st_mode)) { if (depth < 2) list_pstore(r, path, var, depth + 1, name); continue; }
        if (!S_ISREG(sb.st_mode)) continue;
        rh_pstore_add(r, name, (long long)sb.st_mtime, (long long)sb.st_size, var);
    }
    closedir(d);
    return 1;
}

void rh_collect(rh_report *r, int nboots)
{
    char why[300];
    const char *list_json[] = { "journalctl", "--list-boots", "-o", "json", "--no-pager", "-q", NULL };
    const char *list_text[] = { "journalctl", "--list-boots", "--no-pager", "-q", NULL };
    gbuf g = { NULL, 0, 0, 0 };
    long long start = now_ms();
    int total = RH_TOTAL_SECS;
    if (testing() && getenv("SRS_TEST_RESETS_TOTAL_SECS")) {   /* (a test's shorter limit: the slow stand-in journal) */
        int t = atoi(getenv("SRS_TEST_RESETS_TOTAL_SECS"));
        if (t > 0 && t < RH_TOTAL_SECS) total = t;
    }
    int rc, i, n;
    memset(r, 0, sizeof *r);
    r->wanted = nboots < 1 ? RH_DEFAULT_BOOTS : nboots > RH_MAX_BOOTS ? RH_MAX_BOOTS : nboots;
    r->pstore_sys = r->pstore_var = -2;

    /* 1. the boot list: JSON (systemd 251 and newer), else the plain table */
    rc = run_journal(list_json, gather, &g, RH_JOURNAL_SECS, why, sizeof why);
    n = rc == 1 && !g.oom ? rh_parse_boots(r, g.p, r->wanted) : -1;
    if (n < 0 && rc != 0) {
        free(g.p); memset(&g, 0, sizeof g);
        rc = run_journal(list_text, gather, &g, RH_JOURNAL_SECS, why, sizeof why);
        n = rc == 1 && !g.oom ? rh_parse_boots(r, g.p, r->wanted) : -1;
    }
    free(g.p);
    if (n > 0 && why[0]) {   /* (it ran, but ended with an error status or a signal: the newest start-ups may be missing) */
        char b[300];
        snprintf(b, sizeof b, "The list of start-ups may be incomplete (%s).", why);
        note(r, b);
    }
    if (n <= 0) {
        if (rc == 1) snprintf(r->why, sizeof r->why, "the systemd journal gave no list of start-ups (it may keep none, or this user may not read it)");
        else snprintf(r->why, sizeof r->why, "%s", why[0] ? why : "the systemd journal could not be read");
        goto pstore;
    }
    r->ok = 1;
    if (r->nboot == 1) note(r, "The journal keeps only this start-up (it is not kept on disk, or it was cleared), so there is no earlier start-up to show.");

    /* 2. the shutdown lines of every start-up, in one query (fields matched by journalctl itself: no pattern search) */
    {
        char since[48];
        const char *argv[40];
        int a = 0;
        long long oldest = r->boot[0].first_us;
        argv[a++] = "journalctl"; argv[a++] = "-o"; argv[a++] = "json"; argv[a++] = "--no-pager"; argv[a++] = "-q";
        argv[a++] = "--output-fields=MESSAGE,MESSAGE_ID,UNIT,JOB_TYPE,JOB_RESULT,UNIT_RESULT";
        if (oldest > 0) { snprintf(since, sizeof since, "--since=@%lld", oldest / 1000000 - 1); argv[a++] = since; }
        argv[a++] = "MESSAGE_ID=" ID_LOGIND_SHUTDOWN; argv[a++] = "+";
        argv[a++] = "MESSAGE_ID=" ID_JOURNAL_STOP; argv[a++] = "+";
        argv[a++] = "MESSAGE_ID=" ID_JOURNAL_START; argv[a++] = "+";
        argv[a++] = "MESSAGE_ID=" ID_UNIT_STARTED;
        argv[a++] = "UNIT=shutdown.target"; argv[a++] = "UNIT=reboot.target"; argv[a++] = "UNIT=poweroff.target";
        argv[a++] = "UNIT=halt.target"; argv[a++] = "UNIT=kexec.target"; argv[a++] = "UNIT=final.target";
        argv[a++] = "UNIT=umount.target";
        /* (4.3) the completion and hang lines, narrowed by journalctl (different fields in one group: both must match); rh_marker
           checks the same fields again */
        argv[a++] = "+"; argv[a++] = "MESSAGE_ID=" ID_UNIT_STOPPED; argv[a++] = "JOB_TYPE=stop";
        argv[a++] = "+"; argv[a++] = "MESSAGE_ID=" ID_UNIT_RESULT; argv[a++] = "UNIT_RESULT=timeout";
        argv[a] = NULL;
        rc = run_journal(argv, marker_line, r, RH_JOURNAL_SECS, why, sizeof why);
        if (rc == 1) {
            r->markers_read = 1;
            /* (4.3) this PC's habit: did its earlier shutdowns (start-ups -2 .. -6; -1 is the one a Boot Check judges) log a
               completion line? Then a request with nothing after it is a shutdown that did not finish */
            for (i = 0; i < r->nboot; i++) {
                const rh_boot *b = &r->boot[i];
                if (b->index <= -2 && b->index >= -6 && rh_habit_proof(b)) r->habit_completion = 1;   /* (B2: never a failed unmount) */
            }
            if (why[0]) {
                char b[300];
                snprintf(b, sizeof b, "The shutdown lines may be incomplete (%s), so a start-up may show \"Ended abruptly\" "
                         "or \"did not finish\" though it was shut down cleanly.", why);
                note(r, b);
            }
        } else {
            char b[300];
            snprintf(b, sizeof b, "The shutdown lines could not be read (%s), so how each start-up ended is not known.", why);
            note(r, b);
        }
    }

    /* 3. each start-up's kernel lines: the reset reason the next start-up logged, and the machine checks. Newest first (the
       list is oldest first here): when time runs out, the oldest start-ups are the ones left out, never the newest, whose
       reset reason tells why the PC last restarted (Fable review finding 5) */
    for (i = r->nboot - 1; i >= 0; i--) {
        rh_boot *b = &r->boot[i];
        kacc acc = { b, NULL, 0, 0 };
        const char *argv[] = { "journalctl", "-k", "-b", b->id, "-o", "cat", "--no-pager", "-q", NULL };
        int left = total - (int)((now_ms() - start) / 1000);
        if (left <= 0) {
            char nb[300], a[32], z[32];
            when(r->boot[0].first_us, a, sizeof a);
            when(b->first_us, z, sizeof z);
            if (i == 0) snprintf(nb, sizeof nb, "Reading the journal took too long: the kernel lines of the oldest start-up shown (started %s) "
                                 "were not read, so its machine checks are not known.", a);
            else snprintf(nb, sizeof nb, "Reading the journal took too long: the kernel lines of the %d oldest start-ups shown (started %s "
                          "to %s) were not read, so their machine checks, and the reset reasons they logged for the start-ups before "
                          "them, are not known.", i + 1, a, z);
            note(r, nb);
            break;
        }
        rc = run_journal(argv, kernel_line, &acc, left < RH_JOURNAL_SECS ? left : RH_JOURNAL_SECS, why, sizeof why);
        k_done(&acc);
        if (rc == 1) {
            b->kernel_read = 1;
            if (why[0]) note(r, "The kernel lines of some start-ups may be incomplete (journalctl ended with an error status or was killed).");
        } else { char nb[300]; snprintf(nb, sizeof nb, "Kernel lines not read: %s.", why); note(r, nb); }
    }
    {
        int any = 0;
        for (i = 0; i < r->nboot; i++) any |= r->boot[i].kernel_lines > 0;
        if (!any) note(r, "The journal shows no kernel lines at all: this user may not read the system journal (that needs the "
                          "systemd-journal, adm or wheel group, or root), or the journal does not keep them.");
    }

pstore:
    /* 4. pstore: listed only (names, dates, sizes); never read, never removed */
    if (testing()) {
        const char *t = getenv("SRS_TEST_RESETS_PSTORE");
        if (t && t[0] == '/') {
            char p[600];
            snprintf(p, sizeof p, "%s/sys", t); r->pstore_sys = list_pstore(r, p, 0, 0, "");
            snprintf(p, sizeof p, "%s/var", t); r->pstore_var = list_pstore(r, p, 1, 0, "");
        }
    } else {
        r->pstore_sys = list_pstore(r, "/sys/fs/pstore", 0, 0, "");
        r->pstore_var = list_pstore(r, "/var/lib/systemd/pstore", 1, 0, "");
    }
    if (r->ok) rh_classify(r);
}

/* ---- the page ---- */

static void when(long long us, char *b, size_t n)
{
    time_t t = (time_t)(us / 1000000);
    struct tm tm;
    if (us <= 0 || !localtime_r(&t, &tm)) { snprintf(b, n, "-"); return; }
    strftime(b, n, "%Y-%m-%d %H:%M", &tm);
}

static void mce_cell(const rh_boot *b, char *c, size_t n)
{
    if (!b->kernel_lines) { snprintf(c, n, "not known"); return; }
    if (!b->mce_corr && !b->mce_other) { snprintf(c, n, "none"); return; }
    if (b->mce_corr && b->mce_other) snprintf(c, n, "%d corrected, %d not%s", b->mce_corr, b->mce_other, b->mce_more ? " (or more)" : "");
    else if (b->mce_corr) snprintf(c, n, "%d corrected%s", b->mce_corr, b->mce_more ? " (or more)" : "");
    else snprintf(c, n, "%d not corrected%s", b->mce_other, b->mce_more ? " (or more)" : "");
}

static int end_color(int end)
{
    switch (end) {
    case RH_RESTART: case RH_POWEROFF: case RH_HALT: case RH_KEXEC: case RH_CLEAN: return C_GREEN;
    case RH_BEGAN: case RH_ABRUPT: case RH_UNFINISHED: return C_ORANGE;
    case RH_RUNNING: return C_VALUE;
    default: return C_GRAY;
    }
}

void rh_render(srs_out *o, const rh_report *r)
{
    static const int tabs[] = { 130, 260, 460, 560, 760 };
    static const char *const head[] = { "Started", "Ended", "How it ended", "Reset reason", "Machine checks", "pstore" };
    char b[700];
    int i, clean = 0, abrupt = 0, unknown = 0, began = 0, unfinished = 0, faults = 0, reasons = 0, mce_boots = 0, kernel_any = 0;
    so_head(o, "Reset history - why did my PC restart?");
    if (!r->ok) {
        snprintf(b, sizeof b, "Not read: %s", r->why[0] ? r->why : "the systemd journal could not be read");
        so_kv(o, "Start-ups", C_ORANGE, b);
        for (i = 0; i < r->nnote; i++) so_note(o, r->note[i]);
        return;
    }
    for (i = 0; i < r->nboot; i++) {
        const rh_boot *x = &r->boot[i];
        switch (x->end) {
        case RH_RESTART: case RH_POWEROFF: case RH_HALT: case RH_KEXEC: case RH_CLEAN: clean++; break;
        case RH_ABRUPT: abrupt++; break;
        case RH_BEGAN: began++; break;
        case RH_UNFINISHED: unfinished++; break;
        case RH_UNKNOWN: unknown++; break;
        default: break;
        }
        if (x->fch_have) { reasons++; if (rh_fch_fault(x->fch)) faults++; }
        if (x->mce_corr || x->mce_other) mce_boots++;
        kernel_any |= x->kernel_lines > 0;
    }
    if (r->nboot < r->nall) snprintf(b, sizeof b, "the newest %d of the %d the journal keeps (newest first)", r->nboot, r->nall);
    else snprintf(b, sizeof b, "%d, all the journal keeps (newest first)", r->nboot);
    so_kv(o, "Start-ups shown", C_VALUE, b);
    snprintf(b, sizeof b, "%d clean, %d ended abruptly", clean, abrupt);
    if (began) snprintf(b + strlen(b), sizeof b - strlen(b), ", %d where the log ran on after a shutdown began", began);
    if (unfinished) snprintf(b + strlen(b), sizeof b - strlen(b), ", %d where a shutdown did not finish", unfinished);
    if (unknown) snprintf(b + strlen(b), sizeof b - strlen(b), ", %d not known", unknown);
    so_kv(o, "How they ended", abrupt || began || unfinished ? C_ORANGE : C_VALUE, b);
    if (!kernel_any) so_kv(o, "Reset reasons", C_GRAY, "not known (no kernel lines could be read)");
    else if (!reasons) so_kv(o, "Reset reasons", C_GRAY, "none logged (only AMD Ryzen PCs log one, with Linux 6.16 or newer)");
    else if (!faults) so_kv(o, "Reset reasons", C_GREEN, "none of the logged ones points at a fault");
    else { snprintf(b, sizeof b, "%d point at a fault (in red below)", faults); so_kv(o, "Reset reasons", C_RED, b); }
    if (!kernel_any) so_kv(o, "Machine checks", C_GRAY, "not known (no kernel lines could be read)");
    else if (!mce_boots) so_kv(o, "Machine checks", C_GREEN, "none in these start-ups' kernel lines");
    else { snprintf(b, sizeof b, "logged in %d of these start-ups", mce_boots); so_kv(o, "Machine checks", C_ORANGE, b); }
    {
        const char *sy = r->pstore_sys == -1 ? "/sys/fs/pstore needs root to list" : r->pstore_sys == 1 ? "/sys/fs/pstore listed" :
                         r->pstore_sys == -2 ? "/sys/fs/pstore not read (test mode)" : "no /sys/fs/pstore";
        const char *va = r->pstore_var == -1 ? "/var/lib/systemd/pstore needs root to list" : r->pstore_var == 1 ? "/var/lib/systemd/pstore listed" :
                         r->pstore_var == -2 ? "/var/lib/systemd/pstore not read (test mode)" : "no /var/lib/systemd/pstore";
        snprintf(b, sizeof b, "%d record%s (%s; %s)", r->npstore + r->pstore_more, r->npstore + r->pstore_more == 1 ? "" : "s", sy, va);
        so_kv(o, "pstore", r->npstore ? C_ORANGE : C_VALUE, b);
    }
    for (i = 0; i < r->nnote; i++) so_note(o, r->note[i]);
    so_par(o);

    so_tabs(o, tabs, 5);
    so_row(o, 6, head, (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < r->nboot; i++) {
        const rh_boot *x = &r->boot[i], *nx = i > 0 ? &r->boot[i - 1] : NULL;   /* the start-up after this one logged its reset reason */
        char st[32], en[32], rs[40], mc[80], ps[40], how[120 + sizeof x->hang_unit];   /* (room for a whole unit name) */
        const char *cells[6];
        int rcol = C_GRAY;
        when(x->first_us, st, sizeof st);
        if (x->end == RH_RUNNING) snprintf(en, sizeof en, "running");
        else when(x->last_us, en, sizeof en);
        if (!nx) snprintf(rs, sizeof rs, "-");
        else if (!nx->kernel_lines) snprintf(rs, sizeof rs, "not known");
        else if (!nx->fch_have) snprintf(rs, sizeof rs, "none logged");
        else { snprintf(rs, sizeof rs, "0x%08X", nx->fch); rcol = rh_fch_fault(nx->fch) ? C_RED : C_VALUE; }
        mce_cell(x, mc, sizeof mc);
        if (x->pstore) snprintf(ps, sizeof ps, "%d record%s", x->pstore, x->pstore == 1 ? "" : "s");
        else snprintf(ps, sizeof ps, "%s", r->pstore_sys == -1 ? "needs root" : "none");
        /* (4.3) the unit a shutdown that did not finish waited for; a clean end with no completion line is less certain */
        if (x->end == RH_UNFINISHED && x->hang_unit[0])
            snprintf(how, sizeof how, "%s (waiting for %s)", rh_end_words(x->end), x->hang_unit);
        else if (x->end >= RH_RESTART && x->end <= RH_CLEAN && !x->certain && x->hang_unit[0])
            snprintf(how, sizeof how, "%s (no 'finished' line logged; a stop job timed out: %s)", rh_end_words(x->end), x->hang_unit);
        else if (x->end >= RH_RESTART && x->end <= RH_CLEAN && !x->certain)
            snprintf(how, sizeof how, "%s (no 'finished' line logged)", rh_end_words(x->end));
        else snprintf(how, sizeof how, "%s", rh_end_words(x->end));
        cells[0] = st; cells[1] = en; cells[2] = how; cells[3] = rs; cells[4] = mc; cells[5] = ps;
        so_row(o, 6, cells, (const int[]){ C_VALUE, C_VALUE, end_color(x->end), rcol,
                                           x->mce_other ? C_RED : x->mce_corr ? C_ORANGE : C_VALUE, x->pstore ? C_ORANGE : C_GRAY });
        if (nx && nx->fch_have) {
            snprintf(b, sizeof b, "    Reset reason 0x%08X, logged at the next start-up: %s%s", nx->fch,
                     nx->fch_text[0] ? nx->fch_text : "(no bit the kernel has words for)",
                     nx->fch_other ? " (a second, different value was logged too)" : "");
            so_t(o, rh_fch_fault(nx->fch) ? C_RED : C_GRAY, b);
            so_par(o);
        }
        if (x->end == RH_BEGAN) {
            char at[32];
            when(x->shut_us, at, sizeof at);
            snprintf(b, sizeof b, "    A shutdown began at %s, but the log goes on for %lld more minutes", at,
                     (x->last_us - x->shut_us) / 60000000LL);
            so_t(o, C_ORANGE, b);
            so_par(o);
        }
    }
    if (r->npstore) {
        so_par(o);
        so_b(o, C_LABEL, "pstore records (listed only: SRS does not open or remove them)");
        so_par(o);
        for (i = 0; i < r->npstore; i++) {
            char t[32];
            when(r->ps[i].t * 1000000LL, t, sizeof t);
            snprintf(b, sizeof b, "%s  %s/%s  (%lld bytes)", t, r->ps[i].var ? "/var/lib/systemd/pstore" : "/sys/fs/pstore", r->ps[i].name, r->ps[i].size);
            so_t(o, C_VALUE, b);
            so_par(o);
        }
        if (r->pstore_more) { snprintf(b, sizeof b, "... and %d more", r->pstore_more); so_note(o, b); }
    }
    so_par(o);
    so_b(o, C_LABEL, "How to read this");
    so_par(o);
    so_note(o, "Clean restart, power off or shutdown: the PC logged that it was shutting down (systemd-logind's \"System is rebooting.\" or "
               "\"System is powering down.\", systemd's shutdown targets, or the journal's own \"Journal stopped\"), and then that it "
               "finished: a disk unmounted or swap turned off after it, a final shutdown target reached, or the journal stopped. "
               "\"(no 'finished' line logged)\" means the shutdown was logged but nothing after it: many PCs log at a level that leaves "
               "those lines out, so it is still counted as clean. On such a PC a service whose stop timed out is shown too (\"a stop job "
               "timed out\"): its timeout is logged, but a good unmount after it may not be.");
    so_note(o, "Shutdown started but did not finish: on a PC whose earlier shutdowns logged those finishing lines, this one logged "
               "that it was shutting down and then none: a service it was stopping timed out (\"waiting for\" names it), or nothing "
               "at all came after the request (the system froze while shutting down). What ended it after that is not in the log "
               "(often the power button or the reset button).");
    so_note(o, "Ended abruptly: the log just stops - nothing logged a shutdown. With no reset reason, or one that names no fault, this usually "
               "means the power was cut (a tripped breaker, a power supply problem) or a hard hang that the reset button or a watchdog ended. "
               "SRS cannot tell these apart.");
    so_note(o, "Ended: the last line the journal kept. After a sudden end the last minutes can be missing (the journal writes to disk every few minutes).");
    so_note(o, "Reset reason: AMD Ryzen chipsets keep why the PC last reset; the kernel (Linux 6.16 and newer) reads it at the next start-up and "
               "logs it, so a row shows what the start-up AFTER it logged, in the kernel's own words. A reason that names a thermal trip, a "
               "CPU shutdown event, the hardware watchdog, a sync flood or a parity error points at hardware, overclocking or undervolting (shown in red).");
    so_note(o, "\"software wrote 0xE to reset control register 0xCF9\" (a restart) and \"ACPI power state transition occurred\" (a power off) are "
               "what normal restarts and power offs leave, so they also show on clean rows. Other words are shown as the kernel logged them; SRS "
               "reads nothing more into them. A bit the kernel has no words for is not named.");
    so_note(o, "Machine checks: the CPU's own error reports in that start-up's kernel lines (corrected = the hardware fixed it; not corrected = "
               "uncorrected, deferred or not decoded). The Machine Checks item has this start-up's details.");
    so_note(o, "pstore: crash records the firmware kept (/sys/fs/pstore, which only root can list on most PCs) or that systemd-pstore saved at the next start-up "
               "(/var/lib/systemd/pstore). Most PCs keep none unless crash capture was turned on.");
}
