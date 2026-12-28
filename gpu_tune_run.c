/* gpu_tune_run.c - SRS Burner's axis runner (see gpu_tune_run.h): one search, step by step, through SRS's GPU service.
 *
 * Based on Tux Burner's run_ladder (auto_uv/amd_sweep.py; Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by
 * jpietek; both GPL-3.0-or-later), rewritten in C. Changes from it: every value goes through srs-burnerd inside one
 * tuning session (Tux Burner: one daemon write per rung, the card put back by the client); the step test is a separate
 * process judged by seven sources (gpu_tune_run.h); a quiet wait after a failure; the card is stepped back to the last
 * good value, the suggestion gets a final check, and the session's return ends the search on the start values; the
 * marker becomes a lasting note per card; the event lines and run records are SRS's own.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "gpu_tune_run.h"
#include "gpu_backend.h"
#include "cycler.h"   /* cc_running_anywhere: 3.2, a search waits for a Core Cycler run */
#include "load_gate.h"   /* 4.0: lg_blocked(LG_BURNER_SEARCH) - a CO search, Memory Test, a CPU check (contract section 7) */
#include "runenv.h"
#include "burner_agree.h"
#include "bench_gpuburn.h"
#include "gpu_tune.h"
#include "kmsg_watch.h"
#include "srs.h"
#include "tjson.h"
#include "live_note.h"   /* 4.0 chain D: srs_live_note() */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <strings.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* ------------------------------------------------------------------ small helpers */
static int testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }

static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static double boot_s(void)   /* seconds since the PC started: the clock of srs-burnerd's reset events */
{
    struct timespec ts;
    clock_gettime(CLOCK_BOOTTIME, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static void nap_ms(int ms) { struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&ts, NULL); }

static void now_iso(char *b, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(b, n, "%Y-%m-%dT%H:%M:%S%z", &tm);
}

static int mkdirs(const char *path, mode_t mode)
{
    char p[512];
    size_t i;
    snprintf(p, sizeof p, "%s", path);
    for (i = 1; p[i]; i++) if (p[i] == '/') { p[i] = 0; mkdir(p, 0700); p[i] = '/'; }
    return mkdir(p, mode) && errno != EEXIST ? -1 : 0;
}

static int g_nomkdir;   /* read-only callers (status, history, the plan): the folders are not made */
static const char *base_dir(char *b, size_t n, const char *env, const char *dflt, const char *sub)
{
    const char *x = getenv(env), *h = getenv("HOME");
    if (x && *x == '/') snprintf(b, n, "%s/srs%s%s", x, sub[0] ? "/" : "", sub);
    else snprintf(b, n, "%s/%s/srs%s%s", h && *h ? h : ".", dflt, sub[0] ? "/" : "", sub);
    if (!g_nomkdir) mkdirs(b, 0700);
    return b;
}
static const char *state_dir(char *b, size_t n) { return base_dir(b, n, "XDG_STATE_HOME", ".local/state", ""); }
const char *gtr_runs_dir(char *b, size_t n) { return base_dir(b, n, "XDG_STATE_HOME", ".local/state", "burner-runs"); }
const char *gtr_results_dir(char *b, size_t n) { return base_dir(b, n, "XDG_DATA_HOME", ".local/share", "burner-results"); }

int gtr_run_is_test(const char *run)
{
    int i;
    for (i = 0; run && i < BS_AX_N; i++) {   /* only the window's own names: AXIS-test-DATE..., AXIS-plan-DATE... */
        size_t l = strlen(bs_axes[i].id);
        if (strncmp(run, bs_axes[i].id, l)) continue;
        if (!strncmp(run + l, "-test-", 6)) return 1;
        if (!strncmp(run + l, "-plan-", 6)) return 2;
    }
    return 0;
}

const char *gtr_events_path(const char *run, char *b, size_t n)
{
    char d[400];
    snprintf(b, n, "%s/%s.jsonl", gtr_runs_dir(d, sizeof d), run);
    return b;
}

/* a PCI address as part of a file name: 0000:03:00.0 -> 0000-03-00.0 */
static void pci_file(const char *pci, char *b, size_t n)
{
    size_t i;
    snprintf(b, n, "%s", pci);
    for (i = 0; b[i]; i++) if (b[i] == ':') b[i] = '-';
}

/* a whole file, written to a new name, synced, then renamed over the old one (and the folder synced): a reader never
   sees half a file, and the marker is on the disk before the step begins. 0 = done; -1 = not written (errno), nothing
   in place; -2 = in place, but its folder could not be synced (errno), so a hard reset may still lose the rename (3.0
   Codex review run 3 F20: that was taken for done, and a step whose marker was not on the disk could freeze the PC) */
static int write_synced(const char *path, const char *body)
{
    char tmp[600], dir[600], *sl;
    int fd, rc = 0, e = 0;
    size_t l = strlen(body), o = 0;
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if ((fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600)) < 0) return -1;
    while (o < l) {
        ssize_t w = write(fd, body + o, l - o);
        if (w <= 0) { if (w < 0 && errno == EINTR) continue; e = w < 0 ? errno : ENOSPC; rc = -1; break; }
        o += (size_t)w;
    }
    if (!rc && fsync(fd)) { e = errno; rc = -1; }
    close(fd);
    if (!rc && rename(tmp, path)) { e = errno; rc = -1; }
    if (rc) { unlink(tmp); errno = e; return -1; }   /* errno: the reason, not that of close or unlink (3.0 triple check) */
    snprintf(dir, sizeof dir, "%s", path);
    if ((sl = strrchr(dir, '/'))) {
        *sl = 0;
        if ((fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) < 0) return -2;
        if (fsync(fd)) { e = errno; close(fd); errno = e; return -2; }
        close(fd);
    }
    return 0;
}

static char *slurp(const char *path, size_t max)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    char *b;
    size_t n = 0;
    ssize_t r;
    if (fd < 0) return NULL;
    if (!(b = malloc(max + 1))) { close(fd); return NULL; }
    while (n < max && (r = read(fd, b + n, max - n)) > 0) n += (size_t)r;
    close(fd);
    b[n] = 0;
    return b;
}

/* a JSON text built in memory (srs_json_str for strings) */
typedef struct { char *b; size_t l; FILE *f; } jbuf;
static FILE *jb_open(jbuf *j) { j->b = NULL; j->l = 0; return j->f = open_memstream(&j->b, &j->l); }
static char *jb_close(jbuf *j) { if (j->f) fclose(j->f); j->f = NULL; return j->b; }
static void j_s(FILE *f, const char *k, const char *v) { fprintf(f, ",\"%s\":", k); srs_json_str(f, v ? v : ""); }
static void j_i(FILE *f, const char *k, int v) { if (v == BS_NONE) fprintf(f, ",\"%s\":null", k); else fprintf(f, ",\"%s\":%d", k, v); }

/* ,"key":v for a number that may be missing ("" when it is BS_NONE): for emit's lines */
static const char *oi(char *b, size_t n, const char *key, int v)
{
    if (v == BS_NONE) b[0] = 0; else snprintf(b, n, ",\"%s\":%d", key, v);
    return b;
}

/* a value for people: 0, -10, +25 */
static int g_sval_plain;   /* the search's axis shows its values without a sign (the power limit) */
static const char *sval(char *b, size_t n, int v) { if (v == 0) snprintf(b, n, "0"); else snprintf(b, n, g_sval_plain ? "%d" : "%+d", v); return b; }

/* ------------------------------------------------------------------ the lock: one search at a time */
static const char *lock_path(char *b, size_t n) { char d[400]; snprintf(b, n, "%s/burner-search.lock", state_dir(d, sizeof d)); return b; }

int gtr_running(int *pid, char *run, size_t rn)
{
    char p[500], *t;
    struct flock fl;
    int fd, keep = g_nomkdir;
    if (pid) *pid = 0;
    if (rn) run[0] = 0;
    g_nomkdir = 1;
    lock_path(p, sizeof p);
    g_nomkdir = keep;
    if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0) return 0;
    /* an open file description lock (F_OFD_*): closing this second descriptor cannot drop the lock of a search that
       runs in this same process (a classic fcntl lock would be dropped by any close of the file) */
    memset(&fl, 0, sizeof fl);
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    if (fcntl(fd, F_OFD_GETLK, &fl) || fl.l_type == F_UNLCK) { close(fd); return 0; }
    close(fd);
    if ((t = slurp(p, 400))) {   /* "pid run kind" (kind: 3.0 phase 8 triple check; an older search wrote "pid run") */
        char *sp = strchr(t, ' ');
        if (pid) *pid = atoi(t);
        if (sp && rn) { sp[1 + strcspn(sp + 1, " \n")] = 0; snprintf(run, rn, "%s", sp + 1); }
        free(t);
    }
    return 1;
}

int gtr_running_axis(void)
{
    char p[500], *t, *a;
    int keep = g_nomkdir, ax = -1;
    if (!gtr_running(NULL, NULL, 0)) return -1;
    g_nomkdir = 1;
    lock_path(p, sizeof p);
    g_nomkdir = keep;
    if ((t = slurp(p, 400))) {
        t[strcspn(t, "\n")] = 0;
        if ((a = strchr(t, ' ')) && (a = strchr(a + 1, ' '))) ax = bs_axis_find(a + 1);
        free(t);
    }
    return ax;
}

/* does process pid hold the lock file open (one of its open files is that file)? The lock file's text can still name
   a search that was killed, for a moment after the next search took the lock (3.0 triple check): only the process
   that has the file open is the running search */
static int pid_holds(int pid, const char *path)
{
    char d[64], p[340];
    struct stat want, got;
    DIR *dd;
    struct dirent *de;
    int hit = 0;
    if (stat(path, &want)) return 0;
    snprintf(d, sizeof d, "/proc/%d/fd", pid);
    if (!(dd = opendir(d))) return 0;
    while (!hit && (de = readdir(dd))) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        snprintf(p, sizeof p, "%s/%s", d, de->d_name);
        if (!stat(p, &got) && got.st_dev == want.st_dev && got.st_ino == want.st_ino) hit = 1;
    }
    closedir(dd);
    return hit;
}

int gtr_stop(void)
{
    int pid, k, keep = g_nomkdir;
    char run[64], lp[500];
    g_nomkdir = 1;
    lock_path(lp, sizeof lp);
    g_nomkdir = keep;
    for (k = 0; k < 20; k++) {   /* a search that has just taken the lock writes its own process id a moment later */
        if (!gtr_running(&pid, run, sizeof run)) return -1;
        if (pid > 1 && pid_holds(pid, lp)) return kill(pid, SIGTERM) ? -1 : 0;
        nap_ms(50);
    }
    return -1;
}

/* the lock file's text ("pid run") cleared: when this search ends, and by forget-crash (which holds the lock for a moment),
   so burner search stop can never take an old process id for a running search (3.0 phase 6 review 3) */
static void lock_text_clear(int fd) { if (fd >= 0 && ftruncate(fd, 0)) { /* the lock itself still says no search runs */ } }

static int lock_take(const char *run, const char *kind, char *why, size_t n)
{
    char p[500], body[120];
    struct flock fl;
    int fd = open(lock_path(p, sizeof p), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) { snprintf(why, n, "the lock file %s cannot be opened: %s", p, strerror(errno)); return -1; }
    memset(&fl, 0, sizeof fl);
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    if (fcntl(fd, F_OFD_SETLK, &fl)) {
        close(fd);
        snprintf(why, n, "another search is running (one search at a time). Stop it first: sysreport-search burner search stop");
        return -1;
    }
    snprintf(body, sizeof body, "%d %s %s\n", (int)getpid(), run, kind);
    if (ftruncate(fd, 0) == 0 && write(fd, body, strlen(body)) < 0) { /* the pid is also in the lock itself */ }
    return fd;   /* kept open (and locked) until the process ends */
}

/* ------------------------------------------------------------------ the marker and the note of a step that never finished */
static const char *marker_path(const char *pci, char *b, size_t n)
{
    char d[400], pf[24];
    pci_file(pci, pf, sizeof pf);
    snprintf(b, n, "%s/burner-step-%s.json", state_dir(d, sizeof d), pf);
    return b;
}
static const char *crash_path(const char *pci, int axis, char *b, size_t n)
{
    char d[400], pf[24];
    pci_file(pci, pf, sizeof pf);
    snprintf(b, n, "%s/burner-crash-%s-%s.json", state_dir(d, sizeof d), bs_axes[axis].id, pf);
    return b;
}

/* (a note's value further from 0 than the axis' note_max - 2000 mV or W, 5000 MHz - is not one SRS wrote: "unknown value") */

/* how a step that never finished ended (the note's "ended" word): "" = it simply never finished (the PC locked up or
   restarted, or the search was killed); "stopped" = the search was stopped and the card was not confirmed back;
   "unconfirmed" = the search ended without the card confirmed back (3.0 phase 6 review 3) */
static int ended_code(const char *w)
{
    return !strcmp(w, "stopped") ? GTR_ENDED_STOPPED : !strcmp(w, "unconfirmed") ? GTR_ENDED_UNCONFIRMED : !strcmp(w, "paused") ? GTR_ENDED_PAUSED : GTR_ENDED_LOCKUP;
}
static const char *ended_word(int c) { return c == GTR_ENDED_STOPPED ? "stopped" : c == GTR_ENDED_UNCONFIRMED ? "unconfirmed" : c == GTR_ENDED_PAUSED ? "paused" : ""; }

/* a note or marker of this axis: 0 = none (or one of another axis); 1 = read (*value, when it began, *ended); 2 = the
   file is there but SRS cannot read it (damaged, cut short, not ours, a value outside +-2000): *value = BS_UNKNOWN - a
   step at an unknown value never finished, so no search starts until it is forgotten (never deleted silently) */
static int note_read(const char *path, int axis, int *value, char *when, size_t wn, int *ended)
{
    struct stat sb;
    char *t, ax[24] = "", ew[24] = "";
    int rc, v;
    if (wn) when[0] = 0;
    if (ended) *ended = GTR_ENDED_LOCKUP;
    if (!(t = slurp(path, 4096))) {
        if (lstat(path, &sb) == 0) { *value = BS_UNKNOWN; return 2; }
        return 0;
    }
    tj_text(tj_key(t, "axis"), ax, sizeof ax);
    if (ax[0] && axis >= 0 && bs_axis_find(ax) >= 0 && strcmp(ax, bs_axes[axis].id)) rc = 0;   /* another search's (3.0 phase 8: only one SRS knows) */
    else if (ax[0] && bs_axis_find(ax) >= 0 && tj_num(tj_key(t, "value"), &v) && v >= -bs_axes[bs_axis_find(ax)].note_max &&
             v <= bs_axes[bs_axis_find(ax)].note_max) { *value = v; rc = 1; }
    else { *value = BS_UNKNOWN; rc = 2; }
    if (rc && wn) {   /* our own time stamp: only its characters (the note is written back as JSON) */
        size_t k;
        tj_text(tj_key(t, "started"), when, wn);
        for (k = 0; when[k]; k++) if (!strchr("0123456789T:+-", when[k])) when[k] = '?';
    }
    if (rc && ended) { tj_text(tj_key(t, "ended"), ew, sizeof ew); *ended = ended_code(ew); }   /* only the known words */
    free(t);
    return rc;
}

/* the card's note and (with_marker) its marker together: the more careful of the two (the shallower value; an unknown
   value beats every value). 1 = there is one (*value, when) */
static int crash_merged(const char *pci, int axis, int with_marker, int *value, char *when, size_t wn, int *ended)
{
    char p[500], w2[40];
    int a = BS_NONE, m = BS_NONE, ra, rm = 0, keep = g_nomkdir, ea = GTR_ENDED_LOCKUP, em = GTR_ENDED_LOCKUP;
    g_nomkdir = 1;   /* only reads */
    ra = note_read(crash_path(pci, axis, p, sizeof p), axis, &a, when, wn, &ea);
    if (with_marker) rm = note_read(marker_path(pci, p, sizeof p), axis, &m, w2, sizeof w2, &em);
    g_nomkdir = keep;
    if (!ra && !rm) return 0;
    /* (3.0 phase 8 triple check: the marker replaces the note only when the marker is the SHALLOWER one - before, the
       comparison was the wrong way round and burner status / --plan showed the less careful value) */
    if (!ra || (rm && (m == BS_UNKNOWN || (a != BS_UNKNOWN && ((long long)m - a) * bs_axes[axis].dir < 0)))) {
        a = m;
        ea = em;
        if (wn) snprintf(when, wn, "%s", w2);
    }
    *value = a;
    if (ended) *ended = ea;
    return 1;
}

int gtr_crash_get(const char *pci, int axis, int *value, char *when, size_t wn, int *ended)
{
    if (ended) *ended = GTR_ENDED_LOCKUP;
    if (!pci || !*pci || axis < 0 || axis >= BS_AX_N) return 0;
    /* a marker that no running search holds is a step that never finished, too */
    return crash_merged(pci, axis, !gtr_running(NULL, NULL, 0), value, when, wn, ended);
}

const char *gtr_ended_words(int ended)
{
    if (ended == GTR_ENDED_STOPPED)
        return "The search was stopped while the card was on that value, and SRS's GPU service did not confirm that the card went back to its start values.";
    if (ended == GTR_ENDED_PAUSED)
        return "The search was killed, or the PC locked up or restarted, while it waited at the suggested cap with the card on that value (it had passed its step).";
    if (ended == GTR_ENDED_UNCONFIRMED)
        return "The search ended while the card was on that value, but SRS's GPU service did not confirm that the card went back to its start values.";
    return "The PC locked up or restarted, or the search was killed.";
}

static int marker_to_note_ax(const char *pci, int axis, int keep_marker);
int gtr_crash_forget(const char *pci, int axis)
{
    char p[500], lp[500];
    int rc = 0, keep = g_nomkdir, fd;
    struct flock fl;
    if (!pci || !*pci || axis < 0 || axis >= BS_AX_N) return -1;
    g_nomkdir = 1;
    /* the search lock FIRST (3.0 phase 6 review 3): no search can begin between the check and the removal, and nothing
       is removed while a search runs (its marker is its own). The lock file's old text is cleared while it is held */
    fd = open(lock_path(lp, sizeof lp), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        if (errno == ENOENT) {   /* no state folder: no marker and no note either */
            if (unlink(crash_path(pci, axis, p, sizeof p)) && errno != ENOENT) rc = -1;
        } else rc = -1;
        g_nomkdir = keep;
        return rc;
    }
    memset(&fl, 0, sizeof fl);
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    if (fcntl(fd, F_OFD_SETLK, &fl)) { close(fd); g_nomkdir = keep; return -2; }   /* a search runs */
    lock_text_clear(fd);
    if (unlink(crash_path(pci, axis, p, sizeof p)) && errno != ENOENT) rc = -1;
    {   /* the marker is one file per card: removed only when it is this search's (or one SRS cannot read, which counts
           for every search); another search's marker stays for that search's own forget (3.0 phase 8). 3.0 phase 8
           triple check: a marker SRS cannot read is first given to each OTHER search as its own "unknown value" note -
           so one forget does not clear it for all three; the marker goes only when every note was written */
        int mv, r = note_read(marker_path(pci, p, sizeof p), axis, &mv, NULL, 0, NULL), ax, others_ok = 1;
        if (r == 2)
            for (ax = 0; ax < BS_AX_N; ax++) {
                int ov;
                if (ax == axis || !note_read(p, ax, &ov, NULL, 0, NULL)) continue;
                g_nomkdir = keep;
                if (marker_to_note_ax(pci, ax, 1)) others_ok = 0;
                g_nomkdir = 1;
            }
        if (r && !others_ok) rc = -1;   /* the marker stays: no search loses its step */
        else if (r && unlink(p) && errno != ENOENT) rc = -1;
    }
    close(fd);   /* drops the lock */
    g_nomkdir = keep;
    return rc;
}

/* at the start of a search (holding the lock): a marker left behind becomes the card's note. The shallower of the two
   values is kept - the more careful one; a marker or note SRS cannot read makes the note "unknown value". 0 = the note
   is written (or there was nothing to write) */
static int marker_to_note_ax(const char *pci, int axis, int keep_marker);
/* the marker is one file per card and names its search. 3.0 phase 8: a marker left by ANOTHER search (an overclock
   search locked up, an undervolt search starts) becomes THAT search's note - never dropped, never overwritten unread. A
   marker SRS cannot read is a step at an unknown value of every search: each gets the "unknown value" note */
/* 3.0 phase 8 triple check: every note is written before the marker goes (before, the last search's note was enough) */
static void marker_to_note(const char *pci)
{
    char mp[500];
    int ax, v, unread = 0, bad = 0;
    for (ax = 0; ax < BS_AX_N; ax++) {
        int r = note_read(marker_path(pci, mp, sizeof mp), ax, &v, NULL, 0, NULL);
        if (r == 1) { marker_to_note_ax(pci, ax, 0); return; }
        if (r == 2) unread = 1;
    }
    if (!unread) return;
    for (ax = 0; ax < BS_AX_N; ax++) if (marker_to_note_ax(pci, ax, 1)) bad = 1;
    if (!bad) unlink(mp);   /* (else it stays, and the search does not start: gtr_search) */
}
static int marker_to_note_ax(const char *pci, int axis, int keep_marker)
{
    char mp[500], cp[500], when[40], ow[40], body[400], vb[40], ew[40] = "";
    int v, old, rm, rc, em, eo;
    const bs_axis *a = &bs_axes[axis];
    if (!(rm = note_read(marker_path(pci, mp, sizeof mp), axis, &v, when, sizeof when, &em))) return 0;
    rc = note_read(crash_path(pci, axis, cp, sizeof cp), axis, &old, ow, sizeof ow, &eo);
    if (rm == 2 || rc == 2) { v = BS_UNKNOWN; em = GTR_ENDED_LOCKUP; }
    else if (rc == 1 && ((long long)old - v) * a->dir < 0) { v = old; em = eo; snprintf(when, sizeof when, "%s", ow); }
    if (v == BS_UNKNOWN) snprintf(vb, sizeof vb, "null,\"unknown\":true"); else snprintf(vb, sizeof vb, "%d", v);
    if (em != GTR_ENDED_LOCKUP) snprintf(ew, sizeof ew, ",\"ended\":\"%s\"", ended_word(em));   /* how it ended, carried over */
    snprintf(body, sizeof body, "{\"format\":\"srs-burner-crash\",\"axis\":\"%s\",\"card\":\"%s\",\"value\":%s,\"started\":\"%s\"%s}\n", a->id, pci, vb,
             when, ew);
    if (write_synced(cp, body)) return -1;
    if (!keep_marker) unlink(mp);
    return 0;
}

static int marker_write(const char *pci, int axis, int value, const char *started, int ended)
{
    char p[500], when[40], body[400], ew[40] = "";
    if (started && *started) snprintf(when, sizeof when, "%s", started); else now_iso(when, sizeof when);
    if (ended != GTR_ENDED_LOCKUP) snprintf(ew, sizeof ew, ",\"ended\":\"%s\"", ended_word(ended));
    snprintf(body, sizeof body, "{\"format\":\"srs-burner-step\",\"axis\":\"%s\",\"card\":\"%s\",\"value\":%d,\"started\":\"%s\",\"pid\":%d%s}\n",
             bs_axes[axis].id, pci, value, when, (int)getpid(), ew);
    return write_synced(marker_path(pci, p, sizeof p), body);
}
static void marker_clear(const char *pci) { char p[500]; unlink(marker_path(pci, p, sizeof p)); }

/* ------------------------------------------------------------------ the run */
static volatile sig_atomic_t g_stop;
static void on_stop(int s) { (void)s; g_stop = 1; }

typedef struct {
    int value, verdict, seconds_planned;
    char failure[24], detail[300];
    double seconds, gflops;
    long errors;
    int hot_c, power_w, clock_mhz, final;   /* final: a cycle of the final check */
    double watts;                    /* the mean power draw of the step's samples (-1 = none): "Find best efficiency" */
    double bw;                       /* the bandwidth probe's median (GB/s; -1 = none): "Find best VRAM speed" */
    int probe_mb;                    /* ... its buffer size (MiB; 0 = none) */
    int probe_reps;                  /* ... its copies per timed run (0 = none) */
} st_rec;

typedef struct {
    const gtr_opts *o;
    const bs_axis *a;
    bs_cfg c;
    bs_bounds b;
    gtune_status *st;
    int idx;
    char pci[16], name[128], run[64];
    gtune_session S;
    int sess_lost;
    kw *k;
    char kwhy[300];
    int svc_listen;
    FILE *ev;
    int txt_fd;
    char evp[512], logp[512], recp[512], resp[512];
    double t0, last_hb;
    int vals[BS_MAX_STEPS], nval;
    st_rec rec[BS_MAX_STEPS + 64];
    int nrec;
    int start_v[GTV_N];
    int cur;                         /* the value this search last set (BS_NONE = none yet) */
    char self[600];
    int grace_s, quiet_ms;
    int returned;                    /* at the end: the session's return worked and the card reads its start values */
    int mark_v;                      /* the value in the card's marker (BS_NONE = no marker of this search on disk) */
    long svc_last;                   /* the service's last reset count read (resets + lost events), -1 = none yet */
    long svc_last_seen;              /* ... its count of every device event then (-1 = not given) */
    char svc_start_id[40];           /* ... and its start id ("" = an older service without one) */
    double svc_last_boot;            /* when it was asked (seconds since the PC started; taken BEFORE the request) */
    int one_gpu;                     /* the PC has one graphics card only: a reset SRS cannot pin on a card is this card's */
    int svc_pinned_by_one;           /* the last attribution counted such a reset as this card's (said in the result) */
    char mark_when[40];              /* when the step of the marker began */
    int svc_unread;                  /* reads of it that failed during this step (said in the step's result) */
    int svc_restarted;               /* another start id, or a count went down: the service restarted (no verdict) */
    int nosvc, svc_gone;             /* heartbeats in a row that found no service; it is gone (GTR_NOSVC_BEATS in a row) */
    int stuck_pid;                   /* a step test that did not end even after SIGKILL (stuck in the driver), 0 = none */
    double stuck_kill_t, stuck_seam_s;   /* when it got SIGKILL; the test switch SRS_TEST_STEP_STUCK_S */
    int svc_ok;                      /* the last read of the service's reset watch worked (a pass needs it after the step) */
    int io_failed;                   /* a file of this search (the marker, the event log, the run record) could not be
                                        written: the search ends without a verdict (3.0 triple check) */
    char io_why[400];
    int card_unread;                 /* the card's folder could not be read (not "gone": unknown; no verdict) */
    int other_changed;               /* confirm_step found another of the card's values not on its start value (or not
                                        readable): another program changed or staged it, so the search makes no commit of
                                        its own any more - no step back; the session's return writes every start value
                                        (RTM review L85) */
    /* 3.0 phase 8: the other axes */
    int ax;                          /* BS_AX_*: which ONE value this search changes (set_value sends no other) */
    int cap;                         /* the clock: the suggested cap (never above +500 MHz); BS_NONE on the other axes */
    int past_ok;                     /* the clock: the user typed the last value at THIS search's pause (never before it) */
    int factory_w, max_w;            /* the card's factory and highest power limit (BS_NONE = not known) */
    double prev_gf, best_gf;         /* the speed rule: the speed of the step before, the fastest step so far */
    double watts_sum;                /* the running step's samples of the power draw ... */
    int watts_n;                     /* ... and how many */
    int samp_n;                      /* the running step's samples after the load began (with or without a power reading) */
    double watts_last_t;             /* the time of its last sample with a power reading */
    bs_vf vf_step, vf_base;          /* 4.2.1, the undervolt: the running step's (clock, core voltage) samples under load, and
                                        those of the first step when it ran at 0 mV (the measurement without an offset) */
    int vf_have_base, vf_said;       /* ... vf_base is there; the "cannot compare" sentence was said once */
    int vf_value, vf_result;         /* the deepest passing step that was compared, and its BS_VF_* (vf_value BS_NONE = none) */
    double vf_diff;
    char vf_text[700];
    int pause_s;                     /* how long the pause waits for the typed number */
    int tty;                         /* the pause may ask on the terminal (not with --events; only when standard input AND
                                        output are the terminal this search runs in the foreground of) */
    char tline[80];                  /* the terminal's line typed so far (3.0 phase 8 triple check: one whole line is one answer) */
    size_t tlen;
    int tdiscard;                    /* the line was longer than tline: it is not the number, whatever its end says */
    char pausep[512], ansp[512], decp[512];   /* the pause's own file (while it waits), the confirmation and the decline it reads */
    char eff_note[300];              /* "Find best efficiency": the suggestion in numbers, for the summary */
    char above_note[700];            /* the efficiency search on a card above factory: what the start limit means (said plainly) */
    int above_start;                 /* 3.1.0: the efficiency search starts above factory (the start typed to confirm it) */
    /* 3.1.0: the start values had crashed the card (in this run or a recent one): what was put back instead (safe_return) */
    int safe_done, safe_ok, safe_factory, safe_v[GTV_N];
    char safe_text[2000];
    char crash_warn[800];            /* 3.1.0: the card began on a value that crashed it recently (said before the first step) */
    /* 3.0 phase 9, "Find best VRAM speed" */
    double best_bw;                  /* the best bandwidth of the steps that passed (GB/s; 0 = none yet) */
    int best_bw_v;                   /* ... at this memory clock (BS_NONE = none yet) */
    int probe_mb;                    /* the bandwidth probe's buffer size of the first step that passed (0 = none yet) */
    int ras;                         /* the card's memory error counters can be read (amdgpu ras/umc_err_count): 1 */
    char rasp[600];                  /* ... that file */
    bs_ras rast;                     /* ... across the whole search (3.0 phase 9 triple check: the last good sum) */
    int probe_reps;                  /* the probe's copies per timed run of the first step that passed (0 = none yet): passed to
                                        every later step (gpu-burn --probe-reps), so every step's probe is the same */
    int vram_sent;                   /* the first step's memory clock was taken: the card's present one, with no write (3.1.0) */
    int mem_c;                       /* the card's memory temperature at the start (C; -1 = it reports none) */
    int mem_limit;                   /* 3.1: the memory sensor's limit for the step test (gtr_mem_limit) */
    /* 3.0 Codex review run 3 F7 / F8: the search's own kernel-log cursor, taken before the first write: the reset lines and
       the lost lines judged so far. A step, a pause and the quiet wait judge everything after it (also what came while a
       value was being set or the step test was starting), and only then move it on */
    long k_seen, k_lost_seen;
    int quiet_max_s;                 /* the quiet wait after a failure waits at most this long (300 s; a test's own) */
    int not_quiet;                   /* F2: the reset watches were not quiet within it: nothing more is written */
    int fc_total, fc_pass;           /* 3.1.0 (owner): the final check's planned loads and those that passed (0/0 = it never
                                        began) - said in the summary and search_end, so a Stop after some passes says how many */
    const char *fc_end;              /* 3.1.0 (review of 0031b1d): why the final check that was asked for did not pass - stopped,
                                        temperature-limit, service-gone, session-ended ("" = it passed, failed, or was not asked
                                        for). Its own field: when the steps ended on a failing value, "ending" stays "failure"
                                        with the step's reason (the safe return and the suggestion depend on them), so the
                                        window could not tell a Stop during the final check from that reason */
} gtr_ctx;

/* (3.0 phase 9: every axis named, so a new one can never fall through to the voltage offset) */
static int ax_gtv(int ax) { return ax == BS_AX_CLOCK ? GTV_SCLK : ax == BS_AX_POWER ? GTV_POWER : ax == BS_AX_VRAM ? GTV_MCLK : GTV_VO; }
static int ax_value(int ax, const gtune_gpu *g)
{
    return ax == BS_AX_CLOCK ? g->sclk_off_mhz : ax == BS_AX_POWER ? g->cap_w : ax == BS_AX_VRAM ? g->mclk_max_mhz : ax == BS_AX_VOLTAGE ? g->vo_mv : GTN_NONE;
}
/* "-80 mV", "+25 MHz", "290 W": a value of the search's axis with its unit, for messages (a small ring of buffers) */
static const char *vu(const gtr_ctx *x, int v)
{
    static char ring[8][32];
    static unsigned k;
    char *b = ring[k++ & 7], n[16];
    snprintf(b, sizeof ring[0], "%s %s", bs_val(x->ax, v, n, sizeof n), x->a->unit);
    return b;
}

#define GTR_NOSVC_BEATS 3            /* about 15 s: heartbeats 5 s apart that find no service before the search ends */

/* one event: the log always, standard output with --events */
static void emit(gtr_ctx *x, const char *event, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void emit(gtr_ctx *x, const char *event, const char *fmt, ...)
{
    jbuf j;
    FILE *f = jb_open(&j);
    char *line;
    va_list ap;
    if (!f) return;
    fprintf(f, "{\"event\":\"%s\",\"t_s\":%.1f,\"run\":\"%s\"", event, mono_s() - x->t0, x->run);
    if (fmt && *fmt) { va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap); }
    fputs("}\n", f);
    if (!(line = jb_close(&j))) return;
    if (x->ev && (fputs(line, x->ev) < 0 || fflush(x->ev)) && !x->io_failed) {   /* the window follows this file: said, and the search ends */
        x->io_failed = 1;
        snprintf(x->io_why, sizeof x->io_why, "the event log %s could not be written (%s)", x->evp, strerror(errno));
    }
    if (x->o->events) { fputs(line, stdout); fflush(stdout); }
    free(line);
}
/* a string field for emit's format: built with srs_json_str (always valid JSON). A text whose escaped form does not fit
   is shortened BEFORE it is escaped (never cut in the middle of an escape; a letter cut in two becomes U+FFFD) */
static const char *jq(char *b, size_t n, const char *s)
{
    size_t len = s ? strlen(s) : 0;
    if (n < 3) { if (n) b[0] = 0; return b; }
    for (;;) {
        jbuf j;
        FILE *f = jb_open(&j);
        char *t, *cut;
        size_t tl, drop;
        if (!f) break;
        if (!(cut = strndup(s ? s : "", len))) { free(jb_close(&j)); break; }
        srs_json_str(f, cut);
        free(cut);
        if (!(t = jb_close(&j))) break;
        tl = strlen(t);
        if (tl < n) { memcpy(b, t, tl + 1); free(t); return b; }
        free(t);
        if (!len) break;
        drop = (tl - n + 1 + 5) / 6;   /* one byte of text is at most 6 escaped (\u0001) */
        len = drop >= len ? 0 : len - (drop ? drop : 1);
    }
    snprintf(b, n, "\"\"");
    return b;
}
static void say(gtr_ctx *x, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(gtr_ctx *x, const char *fmt, ...)
{
    char b[1200], q[1400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (!x->o->events) { puts(b); fflush(stdout); }
    emit(x, "note", ",\"text\":%s", jq(q, sizeof q, b));
}

/* the marker: written (fsync) before the card is set to v, unless a marker of this search is still on disk (a value the
   card may still be on - it stays, being the deeper one); removed only once the card is confirmed on a value that
   passed, or back on its start values (3.0 phase 6 review: a lock-up in the wait after a failure is remembered too) */
/* 3.0 triple check: a marker that cannot be written ends the search without a verdict (it is not set to v): a lock-up
   at v would not be remembered. 0 = on disk */
static int mark_put(gtr_ctx *x, int v, int ended)
{
    char p[500];
    int r;
    if (ended == GTR_ENDED_LOCKUP || ended == GTR_ENDED_PAUSED) now_iso(x->mark_when, sizeof x->mark_when);
    if ((r = marker_write(x->pci, (int)(x->a - bs_axes), v, x->mark_when, ended))) {
        int e = errno;
        if (r == -2) x->mark_v = v;   /* (it is in the folder, only not known to be on the disk: removed as any marker at the end) */
        if (!x->io_failed) {
            x->io_failed = 1;
            snprintf(x->io_why, sizeof x->io_why, "the step marker %s could not be written (%s), so a lock-up at %s would not be remembered",
                     marker_path(x->pci, p, sizeof p), strerror(e), vu(x, v));
        }
        say(x, "Warning: %s. The search ends here without a verdict.", x->io_why);
        return -1;   /* (an older marker of this search, if any, stays: the deeper value) */
    }
    x->mark_v = v;
    return 0;
}
static int mark(gtr_ctx *x, int v) { return x->mark_v == BS_NONE ? mark_put(x, v, GTR_ENDED_LOCKUP) : 0; }
/* the card is confirmed on v now (a value set and answered), off the value of the marker: the marker names v from now
   on (3.0 phase 6 review 3: the suggestion after a failed step back) */
static void remark(gtr_ctx *x, int v) { if (x->mark_v != v) mark_put(x, v, GTR_ENDED_LOCKUP); }
static void unmark(gtr_ctx *x) { if (x->mark_v != BS_NONE) marker_clear(x->pci); x->mark_v = BS_NONE; }

static void heartbeat_do(gtr_ctx *x, int force)
{
    int rc;
    if (!x->S.open || x->svc_gone || (!force && mono_s() - x->last_hb < 5)) return;
    x->last_hb = mono_s();
    rc = gtune_session_heartbeat(x->st, &x->S);
    if (rc == 1) { x->sess_lost = 1; return; }   /* the service ended it: it returns by itself */
    /* the service does not answer the connection at all (stopped, crashed): after a few beats in a row the search ends,
       because then NOTHING can put the card back (3.0 phase 6 review) */
    if (!strcmp(x->S.code, "no-service")) { if (++x->nosvc >= GTR_NOSVC_BEATS) x->svc_gone = 1; }
    else x->nosvc = 0;
}
static void heartbeat(gtr_ctx *x) { heartbeat_do(x, 0); }

/* is the card still in the system (its folder under /sys/class/drm names this PCI address)? 1 = yes; 0 = gone (the
   folder or the card's files are not there: ENOENT / ENODEV); -1 = SRS cannot tell (another error, such as no file
   descriptor left: 3.0 triple check - that is not a card that disappeared, so it gives no verdict) */
static int g_test_gone;      /* (test switch SRS_TEST_GONE_BEFORE: the card counts as gone from that step on) */
static int g_test_unread;    /* (test switch SRS_TEST_CARD_UNREADABLE: the card's folder counts as unreadable from that step on) */
static int card_state(const char *pci)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    char d[400], p[600], *t;
    DIR *dd;
    struct dirent *de;
    int hit = 0, unread = 0;
    if (g_test_gone) return 0;
    if (g_test_unread) return -1;
    if (!testing()) r = NULL;   /* the made-up /sys only in a test (SRS_TESTING=1), as everywhere in the runner */
    snprintf(d, sizeof d, "%s/sys/class/drm", r && *r == '/' ? r : "");
    if (!(dd = opendir(d))) return errno == ENOENT || errno == ENODEV ? 0 : -1;
    while (!hit && (de = readdir(dd))) {
        size_t pl = strlen(pci);
        if (strncmp(de->d_name, "card", 4) || strchr(de->d_name, '-')) continue;
        snprintf(p, sizeof p, "%s/%s/device/uevent", d, de->d_name);
        if ((t = slurp(p, 4096))) {
            char *s = strstr(t, "PCI_SLOT_NAME=");
            if (s && !strncasecmp(s + 14, pci, pl) && (s[14 + pl] == '\n' || !s[14 + pl])) hit = 1;
            free(t);
        } else if (errno != ENOENT && errno != ENODEV) unread = 1;
    }
    closedir(dd);
    return hit ? 1 : unread ? -1 : 0;
}
static int card_present(gtr_ctx *x)   /* 1 = there; 0 = gone or unknown (x->card_unread says which) */
{
    int c = card_state(x->pci);
    if (c < 0) x->card_unread = 1;
    return c == 1;
}

/* 3.0 phase 9: the card's memory error counters (amdgpu's ras/umc_err_count: "ue: N", "ce: N", "de: N"; readable by every
   user, offered by the driver only on cards with RAS - most desktop cards have none). Finds the file once (ras_find), then
   ras_read gives the sum of the counts: 1 = read (*sum); 0 = not now ("Query currently inaccessible", gone). The design
   calls them the third signal (4.6): a count that rose during a step fails it */
static void ras_find(gtr_ctx *x)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    char d[400], p[600], *t;
    DIR *dd;
    struct dirent *de;
    x->ras = 0;
    x->rasp[0] = 0;
    if (!testing()) r = NULL;
    snprintf(d, sizeof d, "%s/sys/class/drm", r && *r == '/' ? r : "");
    if (!(dd = opendir(d))) return;
    while (!x->ras && (de = readdir(dd))) {
        size_t pl = strlen(x->pci);
        if (strncmp(de->d_name, "card", 4) || strchr(de->d_name, '-')) continue;
        snprintf(p, sizeof p, "%s/%s/device/uevent", d, de->d_name);
        if (!(t = slurp(p, 4096))) continue;
        {
            char *sl = strstr(t, "PCI_SLOT_NAME=");
            if (sl && !strncasecmp(sl + 14, x->pci, pl) && (sl[14 + pl] == '\n' || !sl[14 + pl])) {
                struct stat sb;
                snprintf(x->rasp, sizeof x->rasp, "%s/%s/device/ras/umc_err_count", d, de->d_name);
                if (!stat(x->rasp, &sb) && S_ISREG(sb.st_mode)) x->ras = 1;
            }
        }
        free(t);
    }
    closedir(dd);
}
static int ras_read(gtr_ctx *x, long long *sum)
{
    char *t;
    int ok;
    *sum = 0;
    if (!x->ras) ras_find(x);   /* (3.0 phase 9 triple check: counters that appear in the middle of a search are seen too) */
    if (!x->ras || !(t = slurp(x->rasp, 4096))) return 0;
    ok = bs_ras_parse(t, sum);   /* (burner_search.c, unit-tested and fuzzed) */
    free(t);
    return ok;
}

/* the kernel log's events of this card (or of no card) so far: an uncapped count (kmsg_watch.c), so another card's
   flood of lines cannot hide this card's. Only reset lines (RTM review M27): a program that keeps using the GPU context
   an earlier reset took away logs "Failed to initialize parser" at every try - that is no reset of this step, and it
   kept every later step, pause and quiet wait from ever being quiet */
static long kw_count(gtr_ctx *x)
{
    if (!x->k) return 0;
    kw_poll(x->k);
    return kw_count_card_resets(x->k, x->pci);
}
/* the kernel log was judged up to now (F7): the cursor moves on */
static void kw_judged(gtr_ctx *x)
{
    if (!x->k) return;
    x->k_seen = kw_count(x);
    x->k_lost_seen = kw_lost(x->k);
}
/* lines the reader lost since the cursor (F8): NULL = none, else in words */
static const char *kw_gap(gtr_ctx *x, char *b, size_t n)
{
    long l = x->k ? kw_lost(x->k) - x->k_lost_seen : 0;
    if (l <= 0) return NULL;
    snprintf(b, n, "%ld kernel-log line%s lost: the log overran SRS's reader, or it could not be read", l, l == 1 ? "" : "s");
    return b;
}

/* the service's reset count now (one status request): the new resets since the last good read (0 when unchanged or not
   readable: x->svc_unread). Another start id, or a reset count or an event count lower than the last good one = the
   service restarted (x->svc_restarted; 3.0 phase 6 review 3: the start id also shows a restart from 0 to 0); the new
   counts are the baseline then. The time is taken BEFORE the request, so no reset counted in it is older than it */
static long svc_poll(gtr_ctx *x)
{
    gtune_svc_count c;
    double b = boot_s();
    long d = 0;
    if (gtune_svc_watch(x->st, &c) || c.resets < 0) { x->svc_unread++; x->svc_ok = 0; return 0; }
    x->svc_ok = 1;
    if (bs_svc_restarted(x->svc_last, x->svc_last_seen, x->svc_start_id, c.resets, c.seen, c.start_id))   /* (unit-tested) */
        x->svc_restarted = 1;
    else if (x->svc_last >= 0) d = c.resets - x->svc_last;
    x->svc_last = c.resets;
    x->svc_last_seen = c.seen;
    snprintf(x->svc_start_id, sizeof x->svc_start_id, "%s", c.start_id);
    x->svc_last_boot = b;
    return d;
}

/* which card `seen` new resets of the service (since `since`, seconds since the PC started) were about (decision 7.s
   (c)): *mine = this card's, those that name no card and lost events (a failure); *others = only another card's (no
   verdict). When SRS cannot tell (the request fails, the service's list of its last 64 is full, or fewer events come
   back than were counted) and none of this card's is among those it got: *unclear (no verdict, as the owner decided:
   a reset that cannot be pinned on this card does not fail it) */
static void svc_attribute(gtr_ctx *x, long seen, double since, int *mine, int *others, int *unclear)
{
    int m = 0, o = 0, kept = 0, bad;
    *mine = *others = *unclear = 0;
    x->svc_pinned_by_one = 0;
    if (seen <= 0) return;
    bad = gtune_svc_events_since(x->st, x->pci, since - 1.0, &m, &o, &kept) != 0;
    /* (burner_search.c, unit-tested; 3.0 phase 6 review 3: on a PC with one graphics card, a reset SRS cannot pin on a
       card can only be this one's) */
    bs_svc_pin(seen, bad, m, o, kept, GTUNE_SVC_EVENTS_KEPT, x->one_gpu, mine, others, unclear, &x->svc_pinned_by_one);
}

/* how many graphics cards the PC has (the DRM cards, by their PCI address: a built-in GPU counts too) */
static int gpu_count(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    char d[400], p[600], seen[8][20], *t;
    DIR *dd;
    struct dirent *de;
    int n = 0, i;
    if (!testing()) r = NULL;
    snprintf(d, sizeof d, "%s/sys/class/drm", r && *r == '/' ? r : "");
    if (!(dd = opendir(d))) return 0;
    while ((de = readdir(dd))) {
        char *sl;
        if (strncmp(de->d_name, "card", 4) || strchr(de->d_name, '-')) continue;
        snprintf(p, sizeof p, "%s/%s/device/uevent", d, de->d_name);
        if (!(t = slurp(p, 4096))) continue;
        if ((sl = strstr(t, "PCI_SLOT_NAME="))) {
            char a[20];
            int dup = 0;
            snprintf(a, sizeof a, "%.*s", (int)strcspn(sl + 14, "\n"), sl + 14);
            for (i = 0; i < n && i < 8; i++) if (!strcasecmp(seen[i], a)) dup = 1;
            if (!dup) { if (n < 8) snprintf(seen[n], sizeof seen[0], "%s", a); n++; }
        } else n++;   /* a DRM card without a PCI address: it counts, too */
        free(t);
    }
    closedir(dd);
    return n;
}

/* wait until both reset watches were quiet for the quiet time (at most max_s); the heartbeat goes on. Stop ends it at
   once: SRS's GPU service itself writes nothing during its own quiet wait after a reset (the return then waits there).
   1 = quiet; 0 = not quiet (the time was over, Stop, the service gone). 3.0 Codex review run 3 F2: the caller writes
   nothing after a 0 - it stepped back and ran the final check after 300 s of faults */
static int quiet_wait(gtr_ctx *x, const char *why, int max_s)
{
    double t0 = mono_s(), last = t0, last_svc = t0;
    long k0 = kw_count(x), k, l0 = x->k ? kw_lost(x->k) : 0, l;
    char q[400];
    int quiet = 0;
    emit(x, "quiet_wait", ",\"seconds\":%d,\"text\":%s", x->quiet_ms / 1000, jq(q, sizeof q, why));
    svc_poll(x);
    while (mono_s() - t0 < max_s && !g_stop && !x->svc_gone) {
        heartbeat(x);
        if (mono_s() - last_svc >= 2) {   /* the service every 2 s, as during a step */
            int rs = x->svc_restarted;
            last_svc = mono_s();
            if (svc_poll(x) > 0 || x->svc_restarted != rs) last = mono_s();
        }
        if ((k = kw_count(x)) != k0) { k0 = k; last = mono_s(); }
        if (x->k && (l = kw_lost(x->k)) != l0) { l0 = l; last = mono_s(); }   /* (lost lines may have been a reset: not quiet, F8) */
        if ((mono_s() - last) * 1000 >= x->quiet_ms) { quiet = 1; break; }
        nap_ms(200);
    }
    kw_judged(x);   /* (what came in the wait belongs to the failure before it, F7) */
    return quiet;
}

/* a refusal because of a limit (the floor, the driver's range, the ceiling): the search reached its end, not a failure */
static int limit_code(const char *c) { return !strcmp(c, "below-floor") || !strcmp(c, "out-of-range") || !strcmp(c, "above-ceiling"); }

/* a refusal of SRS's GPU service that comes before it writes anything to the card (3.0 phase 6 review 3): only these
   clear the marker; any other code (write-failed, read-back after a commit whose put-back may have failed too, an
   unknown code) may have left the card on another value */
static int refused_before_write(const char *c)
{
    /* (3.0 triple check: also the session's and the door's refusals - srs-burnerd answers them before its planner) */
    static const char *const k[] = { "below-floor", "out-of-range", "above-ceiling", "reset-wait", "busy", "stopped", "no-service",
                                      "lact-running", "other-service", "no-card", "wrong-card", "state-unwritable", "foreign-value",
                                      "asleep", "no-session", "session-returning", "session-active", "no-agreement", "bad-limits",
                                      "not-allowed", "session-ended", "below-start", "needs-confirmation" };
    size_t i;
    for (i = 0; i < sizeof k / sizeof k[0]; i++) if (!strcmp(c, k[i])) return 1;
    return 0;
}

/* set the axis to v through SRS's GPU service (its planner and all its checks), in the search's session. 0 = set; 1 =
   refused because of a limit (code); -1 = refused before anything was written (code, msg: SRS's own check, a request
   never sent, or a refusal the service makes before it writes; "stopped": Stop came before or during the retries;
   "session-ended": the search's session is not open any more - 3.0 triple check: NOTHING is sent then, so no value can
   reach the card without the session whose automatic return would put it back); -2 = the card may have changed: sent
   without an answer, or a failure after the service began to write (write-failed, read-back, an unknown code) - SRS
   cannot say which value the card has now */
static int set_value(gtr_ctx *x, int v, char *code, size_t cn, char *msg, size_t mn, int retry_s)
{
    bp_want w;
    gtune_result r;
    char c2[32], m2[600];
    double t0 = mono_s();
    memset(&w, 0, sizeof w);
    /* ONE value, the search's own, and nothing else. The undervolt sends the voltage offset only. The overclock sends
       the core clock offset only - never the power limit, never the voltage - and a value above the suggested cap only
       after the user typed the number at this search's pause (the service refuses it without the flag anyway). The
       efficiency search sends the power limit only, and never one above its origin (the lower of the limit the card had
       and its factory limit) - 3.1.0: or, when the user typed a start above factory (bs_cfg.above_ok, checked against the
       card's present limit by bs_check), never one above that start. Only then, and only for a value above factory, is
       "above_factory_power" set; no other search sets it (3.0 phase 8, the owner's rule: a search never raises the
       power limit above the one the card had, and SRS never suggests more power than factory) */
    if (x->ax == BS_AX_CLOCK) {
        if (v < 0 || x->cap == BS_NONE || (v > x->cap && !x->past_ok)) {
            snprintf(code, cn, "needs-confirmation");
            snprintf(msg, mn, "the search does not send a core clock offset above the suggested cap that was not confirmed at its pause (or one below 0)");
            return -1;
        }
        w.has_sclk = 1;
        w.sclk_off_mhz = v;
        w.past_suggested_cap = v > x->cap;
    } else if (x->ax == BS_AX_POWER) {
        int top = x->b.origin;
        if (x->c.above_ok && x->c.start != BS_NONE && x->b.origin != BS_NONE && x->c.start > x->b.origin && x->b.now != BS_NONE &&
            x->c.start <= x->b.now && (x->max_w == BS_NONE || x->c.start <= x->max_w))
            top = x->c.start;   /* (3.1.0: the start above factory the user typed - never above the card's limit at its start) */
        if (x->b.origin == BS_NONE || top == BS_NONE || v > top || v < 1) {
            snprintf(code, cn, "above-start");
            snprintf(msg, mn, "the search does not send a power limit above its start (the lower of the card's limit at its start and its "
                     "factory limit, or a start above factory that was typed to confirm it)");
            return -1;
        }
        w.has_power = 1;
        w.power_w = v;
        w.above_factory_power = x->factory_w != BS_NONE && v > x->factory_w;   /* (only after the typed start: top above) */
    } else if (x->ax == BS_AX_VRAM) {
        /* 3.0 phase 9: the highest memory clock only, never below the search's start and never outside the driver's
           range (the service checks the range and the card's lowest memory clock again). Never the power limit, the
           voltage or the core clock */
        /* 3.1.0 (the owner's hands-on test, 2026-12-01): and never below the memory clock the card had when the search
           began - 3.0.99 sent 1259 MHz to a card at 1375 MHz as its first step, and that change froze the PC */
        if (x->c.start == BS_NONE || x->b.now == BS_NONE || v < x->c.start || v < x->b.now || v < x->b.driver_lo || v > x->b.driver_hi) {
            snprintf(code, cn, "out-of-search");
            snprintf(msg, mn, "the search does not send a memory clock below its start, below the card's memory clock when it began, or "
                     "outside the driver's range");
            return -1;
        }
        /* 3.0 phase 9 triple check: the FIRST value is never above the card's present one (bs_check refuses such a start
           already; this is the second line). 3.1.0: it IS the card's present one, and it is not written - the first step
           measures the card as it is (every change of the memory clock is a risk of its own: the card retrains its memory
           while the screen is on), so the first write of a search is always a step UP */
        if (!x->vram_sent) {
            if (v != x->b.now) {
                snprintf(code, cn, "out-of-search");
                snprintf(msg, mn, "the search's first memory clock is the one the card had when it began, never another");
                return -1;
            }
            /* (as before a write: no step after Stop, and none without the search's session) */
            if (g_stop) {
                snprintf(code, cn, "stopped");
                snprintf(msg, mn, "stopped before the value was sent");
                return -1;
            }
            if (!x->S.open || x->sess_lost) {
                snprintf(code, cn, "session-ended");
                snprintf(msg, mn, "SRS's GPU service ended the search's tuning session, so nothing more is sent");
                x->sess_lost = 1;
                return -1;
            }
            x->vram_sent = 1;
            x->cur = v;
            code[0] = 0;
            msg[0] = 0;
            return 0;
        }
        w.has_mclk = 1;
        w.mclk_max_mhz = v;
    } else if (x->ax == BS_AX_VOLTAGE) {
        w.has_vo = 1;
        w.vo_mv = v;
    } else {
        snprintf(code, cn, "no-axis");
        snprintf(msg, mn, "there is no such search");
        return -1;
    }
    w.override_lact = x->o->override_lact;
    for (;;) {
        int rc;
        if (g_stop) {   /* Stop just before this value: it is not sent (3.0 triple check) */
            snprintf(code, cn, "stopped");
            snprintf(msg, mn, "stopped before the value was sent");
            return -1;
        }
        if (!x->S.open || x->sess_lost) {   /* never a change without the session (3.0 triple check) */
            snprintf(code, cn, "session-ended");
            snprintf(msg, mn, "SRS's GPU service ended the search's tuning session, so nothing more is sent");
            x->sess_lost = 1;
            return -1;
        }
        rc = gtune_plan_check(x->st, x->idx, &w, c2, sizeof c2, m2, sizeof m2);
        if (rc == 1 && strcmp(c2, "lact-running")) {   /* SRS checks first: a value the service would refuse is not sent */
            snprintf(code, cn, "%s", c2);
            snprintf(msg, mn, "%s", m2);
            return limit_code(c2) ? 1 : -1;
        }
        rc = gtune_send(x->st, x->idx, &w, x->S.token, &r);
        if (!rc) { x->cur = v; code[0] = 0; msg[0] = 0; return 0; }
        snprintf(code, cn, "%s", r.code);
        snprintf(msg, mn, "%s", r.error);
        if (!strcmp(r.code, "no-session") || !strcmp(r.code, "session-returning") || !strcmp(r.code, "not-yours")) {
            x->sess_lost = 1;   /* the service has ended the session: nothing more is sent (3.0 triple check) */
            x->S.open = 0;
        }
        if ((!strcmp(r.code, "reset-wait") || !strcmp(r.code, "busy")) && mono_s() - t0 < retry_s && !g_stop && !x->svc_gone) {
            int k;
            heartbeat(x);
            for (k = 0; k < 10 && !g_stop; k++) nap_ms(200);   /* 2 s, but Stop is seen at once */
            if (!g_stop) continue;
        }
        if (g_stop && (!strcmp(r.code, "reset-wait") || !strcmp(r.code, "busy"))) {
            snprintf(code, cn, "stopped");
            snprintf(msg, mn, "stopped while SRS's GPU service still waited (%s)", r.code);
            return -1;
        }
        if (r.unknown || (r.sent && !refused_before_write(r.code))) { x->cur = BS_NONE; return -2; }   /* the card may have changed */
        return limit_code(r.code) ? 1 : -1;
    }
}

/* the step test's command line */
static int step_argv(gtr_ctx *x, int seconds, char **av, char buf[][64])
{
    const char *cmd = testing() ? getenv("SRS_TEST_STEP_CMD") : NULL;
    int n = 0;
#define A(...) (snprintf(buf[n], 64, __VA_ARGS__), av[n] = buf[n], n++)
    av[n++] = cmd && *cmd ? (char *)cmd : x->self;
    A("gpu-burn"); A("--json-live"); A("--yes"); A("--watch-kernel");
    A("--seconds"); A("%d", seconds);
    A("--backend"); A("%s", x->o->backend);
    A("--limit"); A("%d", x->o->limit_c);
    if (x->o->limit_c > 100) A("--accept-high-limit");   /* 3.1: checked against the card's own critical point before the search began */
    if (x->mem_limit > 0 && x->mem_limit != x->o->limit_c) { A("--mem-limit"); A("%d", x->mem_limit); }
    if (x->o->rocm_choice == GB_ROCM_ALLOW) A("--allow-rocm-rdna4");   /* 4.0: the user's answer, passed to every step */
    else if (x->o->rocm_choice == GB_ROCM_AVOID) A("--skip-rocm-rdna4");
    if (x->ax == BS_AX_VRAM) { A("--load"); A("vram"); }   /* 3.0 phase 9: GPU Burnin's checked VRAM pattern load and its bandwidth probe */
    if (x->ax == BS_AX_VRAM && x->probe_reps > 0) { A("--probe-reps"); A("%d", x->probe_reps); }   /* (triple check: the same probe in every step) */
    if (x->c.pulse_on_s > 0 && x->c.pulse_off_s > 0) { A("--pulse"); A("%d:%d", x->c.pulse_on_s, x->c.pulse_off_s); }   /* 4.2.1: every load */
    if (!(testing() && getenv("SRS_TEST_STEP_NO_PCI") && !strcmp(getenv("SRS_TEST_STEP_NO_PCI"), "1"))) { A("--pci"); A("%s", x->pci); }
#undef A
    av[n] = NULL;
    return n;
}

/* a step test that did not end even after SIGKILL (stuck in the driver): SIGKILL again and reap it, waiting at most
   wait_s. 1 = it is gone (or there was none). Tests: SRS_TEST_STEP_STUCK_S=N (with SRS_TESTING=1) makes the runner
   take a killed step test for stuck until N seconds after its SIGKILL */
static int reap_stuck(gtr_ctx *x, int wait_s)
{
    double t0 = mono_s();
    int st, w;
    if (!x->stuck_pid) return 1;
    for (;;) {
        kill(-x->stuck_pid, SIGKILL);
        if (!(x->stuck_seam_s > 0 && mono_s() - x->stuck_kill_t < x->stuck_seam_s)) {
            w = waitpid(x->stuck_pid, &st, WNOHANG);
            if (w == x->stuck_pid || (w < 0 && errno == ECHILD)) { x->stuck_pid = 0; return 1; }
        }
        if (mono_s() - t0 >= wait_s) return 0;
        heartbeat(x);   /* the session stays open meanwhile */
        nap_ms(200);
    }
}

/* a step whose test could not be started: no verdict, said in its result line (3.0 phase 6 review 3: every path) */
static void step_not_started(gtr_ctx *x, int v, int index, int total, int final, st_rec *s, const char *detail)
{
    char q2[700];
    s->verdict = BSV_NOVERDICT;
    snprintf(s->failure, sizeof s->failure, "not-started");
    snprintf(s->detail, sizeof s->detail, "%s", detail);
    s->gflops = -1; s->watts = -1; s->errors = -1; s->hot_c = s->power_w = s->clock_mhz = BS_NONE;
    emit(x, final ? "final_result" : "step_result", ",\"value\":%d,\"index\":%d,\"total\":%d,\"verdict\":\"none\",\"failure\":\"not-started\",\"detail\":%s",
         v, index, total, jq(q2, sizeof q2, s->detail));
    if (!x->o->events) { printf("  no verdict: %s\n", s->detail); fflush(stdout); }
}

/* one line of the step test's output (gpu-burn --json-live): a sample is passed on as an event; the result line is
   kept - only a line that starts with "{" and has gpu-burn's "tool" key (3.0 triple check: not any line that merely
   contains the word "tool") */
static void step_line(gtr_ctx *x, int v, const char *line, char **last)
{
    if (line[0] != '{') return;
    if (strstr(line, "\"event\":\"sample\"")) {
        double t = -1, gf = -1;
        int e = 0, hc = BS_NONE, pw = BS_NONE, ck = BS_NONE, xx;
        const char *tv = tj_key(line, "t_s"), *gv = tj_key(line, "gflops");
        char o1[40], o2[40], o3[40];
        if (tv) tj_decimal(tj_ws(tv), &t);
        if (gv) tj_decimal(tj_ws(gv), &gf);
        tj_num(tj_key(line, "errors"), &e);
        if (tj_num(tj_key(line, "junction_c"), &xx)) hc = xx;
        if (tj_num(tj_key(line, "edge_c"), &xx) && (hc == BS_NONE || xx > hc)) hc = xx;
        if (tj_num(tj_key(line, "power_w"), &xx)) pw = xx;
        if (tj_num(tj_key(line, "clock_mhz"), &xx)) ck = xx;
        if (t >= 0.75 && x->ax == BS_AX_VOLTAGE && tj_num(tj_key(line, "vddgfx_mv"), &xx) && ck != BS_NONE) {
            char pz[8] = "";   /* 4.2.1: the core voltage under load (not in an idle part of a pulsed load) */
            tj_text(tj_key(line, "pulse"), pz, sizeof pz);
            if (strcmp(pz, "idle")) bs_vf_add(&x->vf_step, ck, xx);
        }
        if (t >= 0.75) {   /* (not the first sample: the load is still starting) */
            x->samp_n++;
            if (pw != BS_NONE && pw > 0) { x->watts_sum += pw; x->watts_n++; x->watts_last_t = t; }
        }
        {   /* the VRAM load's samples carry its pattern bandwidth now (3.0 phase 9) */
            double bw = -1;
            const char *bv = tj_key(line, "gbs");
            char o4[48] = "";
            if (bv) tj_decimal(tj_ws(bv), &bw);
            if (isfinite(bw) && bw > 0 && bw <= BS_BW_MAX_GBS) snprintf(o4, sizeof o4, ",\"bandwidth_gbs\":%.1f", bw);
            emit(x, "sample", ",\"value\":%d,\"step_t_s\":%.1f,\"gflops\":%.1f,\"errors\":%d%s%s%s%s", v, t, gf, e == TJ_NONE ? 0 : e,
                 oi(o1, sizeof o1, "hot_c", hc), oi(o2, sizeof o2, "power_w", pw), oi(o3, sizeof o3, "clock_mhz", ck), o4);
        }
    } else if (tj_key(line, "tool")) { free(*last); *last = strdup(line); }
}

/* 4.2.1 (drm/amd 5935): after a passing undervolt step, did the offset take effect? The first step at 0 mV is the measurement
   without an offset; every later step is compared with it at the same core clock (bs_vf_compare). Said in the text and
   event logs; the deepest compared step goes in the result record. Never a failure: the file shows the value either way, and
   only a measurement can tell */
static void vf_check(gtr_ctx *x, int v, int i)
{
    char t[700];
    int r;
    double dd = 0;
    if (i == 0 && v == 0) {
        x->vf_base = x->vf_step;
        x->vf_have_base = x->vf_step.total > 0;
        if (!x->vf_have_base && !x->vf_said) {
            x->vf_said = 1;
            bs_vf_compare(&x->vf_base, &x->vf_step, -100, NULL, t, sizeof t);
            say(x, "  Undervolt check: %s.", t);
            x->vf_result = BS_VF_CANNOT; x->vf_value = BS_NONE; snprintf(x->vf_text, sizeof x->vf_text, "%s", t);
        }
        return;
    }
    if (v >= 0) return;
    r = bs_vf_compare(x->vf_have_base ? &x->vf_base : NULL, &x->vf_step, v, &dd, t, sizeof t);
    if (r == BS_VF_CANNOT && x->vf_said) {   /* (the same reason again: said once) */
        if (x->vf_value == BS_NONE || x->vf_result == BS_VF_CANNOT) { x->vf_value = v; x->vf_result = r; snprintf(x->vf_text, sizeof x->vf_text, "%s", t); }
        return;
    }
    if (r == BS_VF_CANNOT) x->vf_said = 1;
    say(x, "  Undervolt check at %s: %s.", vu(x, v), t);
    x->vf_value = v; x->vf_result = r; x->vf_diff = dd;
    snprintf(x->vf_text, sizeof x->vf_text, "%s", t);
}

/* 3.0 triple check: a pass counts only when, after the step test ended, (1) a heartbeat of the search's session is
   answered "open" (the service gives a session up after 20 s without one and then puts the start values back - perhaps
   during the step, while the runner was stalled), (2) the service's reset watch was read after the step, and (3) the
   card reads the tested value (the driver's table, as sysfs shows it). 1 = confirmed; 0 = not (why says what failed) */
static void card_values(const gtune_gpu *g, int v[GTV_N]);
static int confirm_step(gtr_ctx *x, int v, char *why, size_t n)
{
    gtune_status *now;
    int j, vo = GTN_NONE;
    x->S.answered = 0;
    heartbeat_do(x, 1);   /* now, whatever the last one was */
    if (!x->S.open || x->sess_lost || !x->S.answered) {
        snprintf(why, n, "SRS's GPU service did not answer the search's heartbeat with \"open\" after the step (%s)",
                 !x->S.open || x->sess_lost ? "the session has ended" : x->S.code[0] ? x->S.code : "no answer");
        return 0;
    }
    if (!x->svc_ok) { snprintf(why, n, "SRS's GPU service's reset watch could not be read after the step"); return 0; }
    if (!(now = calloc(1, sizeof *now))) { snprintf(why, n, "out of memory"); return 0; }
    gtune_read(now, 0);
    if ((j = gtune_find_pci(now, x->pci)) >= 0) {
        int cv[GTV_N], k, own = ax_gtv(x->ax);
        static const char *const nm[GTV_N] = { "voltage offset", "core clock offset", "highest memory clock", "power limit" };
        static const char *const un[GTV_N] = { "mV", "MHz", "MHz", "W" };
        vo = ax_value(x->ax, &now->gpu[j]);
        /* 3.0 phase 9 triple check: the card's OTHER values must still be the ones it had when the search began. The driver
           shows only its staged table, and every commit sends all of it: a value another program staged (inside SRS's
           limits) would be committed by the next step and recorded as "checked with" the start values */
        card_values(&now->gpu[j], cv);
        for (k = 0; k < GTV_N && vo != GTN_NONE; k++) {
            if (k == own || x->start_v[k] == GTN_NONE) continue;
            if (cv[k] == x->start_v[k] || (k == GTV_POWER && cv[k] != GTN_NONE && bp_power_ok(x->start_v[k], cv[k], x->factory_w, x->max_w))) continue;
            x->other_changed = 1;   /* (RTM review L85: the step back would commit it too) */
            if (cv[k] == GTN_NONE) snprintf(why, n, "the card's %s could not be read after the step (it was %d %s when the search began)", nm[k], x->start_v[k], un[k]);
            else snprintf(why, n, "the card's %s read %d %s after the step, not the %d %s it had when the search began: another program changed or "
                          "staged it, and the next commit would send it to the card", nm[k], cv[k], un[k], x->start_v[k], un[k]);
            free(now);
            return 0;
        }
    }
    free(now);
    if (vo == GTN_NONE) { snprintf(why, n, "the card's %s could not be read after the step", x->a->what); return 0; }
    /* (3.1.0: above the factory limit the card keeps the power limit in whole percent steps - 340 W reads 337 W) */
    if (vo != v && !(x->ax == BS_AX_POWER && bp_power_ok(v, vo, x->factory_w, x->max_w))) {
        snprintf(why, n, "the card read %s after the step, not the tested %s", vu(x, vo), vu(x, v));
        return 0;
    }
    return 1;
}

#define GTR_LINE_MAX (1 << 20)       /* a line of the step test longer than this is dropped (its result is about 1 KB) */

/* one load run of the step test at value v (already set); fills in and judges *s */
static void run_step(gtr_ctx *x, int v, int seconds, int index, int total, int final, st_rec *s)
{
    char buf[24][64], *av[26], q2[700], *last = NULL, *lb, cwhy[300], kgap[160];
    size_t ll = 0, lcap = 8192;
    int pfd[2], pid, status = 0, reaped = 0, sig = 0, ex = -1, gone = 0, termed = 0, mine = 0, others = 0, unclear = 0, skipping = 0, ras_ok0, ras_r0, ras_r1;
    const char *ras_why0 = NULL, *ras_why1 = NULL;
    long k0, svc_seen;
    long long ras0 = 0, ras1 = 0;
    pid_t me = getpid();
    double t0 = mono_s(), deadline = t0 + seconds + 5 + x->grace_s, last_card = 0, last_svc = t0, killed_at = 0, kill9_at = 0, since, reaped_t = 0;
    bs_step_in in;
    bs_step_out out;
    memset(s, 0, sizeof *s);
    s->value = v;
    s->seconds_planned = seconds;
    s->final = final;
    emit(x, final ? "final_check" : "step_start", ",\"value\":%d,\"index\":%d,\"total\":%d,\"seconds\":%d", v, index, total, seconds);
    if (!x->o->events) { char b1[16]; printf("%s %d of %d: %s %s, %d s of GPU Burnin ...\n", final ? "Final check, load" : "Step", index, total, sval(b1, sizeof b1, v), x->a->unit, seconds); fflush(stdout); }
    if (!reap_stuck(x, 10)) {   /* never a second GPU Burnin beside one that does not end */
        char d2[300];
        snprintf(d2, sizeof d2, "the step test of an earlier step (process %d) does not end (it is stuck in the graphics driver), so SRS does not start a second GPU Burnin beside it", x->stuck_pid);
        step_not_started(x, v, index, total, final, s, d2);
        return;
    }
    /* the reset watches of this step: the service's from its last good read (a reset since then counts for this step:
       the careful side), the kernel log's from now */
    x->svc_unread = 0;
    x->svc_restarted = 0;
    x->card_unread = 0;
    x->watts_sum = 0;
    x->watts_n = 0;
    memset(&x->vf_step, 0, sizeof x->vf_step);
    x->samp_n = 0;
    x->watts_last_t = -1;
    since = x->svc_last >= 0 ? x->svc_last_boot : boot_s();
    svc_seen = svc_poll(x);
    /* 3.0 Codex review run 3 F7: from the search's cursor, not from now - a ring timeout while the value was being set
       counted for no step */
    k0 = x->k_seen;
    /* (3.0 phase 9: the memory error counters before the step; triple check: against the last good read of the search) */
    /* (only the VRAM search judges them: on the other axes the tracker was never started - an advisor finding) */
    ras_ok0 = x->ax == BS_AX_VRAM ? ras_read(x, &ras0) : 0;
    ras_r0 = x->ax == BS_AX_VRAM ? bs_ras_next(&x->rast, ras_ok0, ras0, &ras_why0) : BS_RAS_SAME;
    step_argv(x, seconds, av, buf);
    /* (test switch SRS_TEST_STEP_NOPIPE=1 with SRS_TESTING=1: as if no pipe could be made) */
    if ((testing() && getenv("SRS_TEST_STEP_NOPIPE") && !strcmp(getenv("SRS_TEST_STEP_NOPIPE"), "1") && (errno = EMFILE)) || pipe2(pfd, O_CLOEXEC)) {
        char d2[300];
        snprintf(d2, sizeof d2, "the step test could not be started: no pipe (%s)", strerror(errno));
        step_not_started(x, v, index, total, final, s, d2);
        return;
    }
    if (!(lb = malloc(lcap))) {
        close(pfd[0]); close(pfd[1]);
        step_not_started(x, v, index, total, final, s, "the step test could not be started: out of memory");
        return;
    }
    if ((pid = fork()) < 0) {
        char d2[300];
        int e = errno;
        close(pfd[0]); close(pfd[1]);
        free(lb);
        snprintf(d2, sizeof d2, "the step test could not be started: no new process (%s)", strerror(e));
        step_not_started(x, v, index, total, final, s, d2);
        return;
    }
    if (pid == 0) {
        char sv[24];
        int nul;
        prctl(PR_SET_PDEATHSIG, SIGKILL);   /* the runner dies (even by SIGKILL): its GPU load dies with it */
        if (getppid() != me) _exit(127);     /* ... it died before the line above */
        nul = open("/dev/null", O_RDONLY);
        setpgid(0, 0);
        signal(SIGTERM, SIG_DFL); signal(SIGINT, SIG_DFL); signal(SIGHUP, SIG_DFL); signal(SIGPIPE, SIG_DFL);
        if (nul >= 0) dup2(nul, 0);
        dup2(pfd[1], 1);
        if (x->txt_fd >= 0) dup2(x->txt_fd, 2);
        snprintf(sv, sizeof sv, "%d", v);
        setenv("SRS_BURNER_STEP", sv, 1);
        execv(av[0], av);
        _exit(127);
    }
    setpgid(pid, pid);   /* also here: a kill of the group right after the fork must reach it */
    close(pfd[1]);
    fcntl(pfd[0], F_SETFL, O_NONBLOCK);
    for (;;) {
        struct pollfd p = { pfd[0], POLLIN, 0 };
        double now;
        /* (test switch: a step test SRS killed with SIGKILL is taken for stuck in the driver) */
        if (!reaped && !(x->stuck_seam_s > 0 && kill9_at > 0) && waitpid(pid, &status, WNOHANG) == pid) {
            reaped = 1;
            reaped_t = mono_s();
            kill(-pid, SIGKILL);   /* 3.0 triple check: a helper it left behind in its group (it may keep the pipe open) */
        }
        if (poll(&p, 1, 200) > 0) {
            ssize_t got = 0;
            size_t tick = 0;
            /* at most 64 KiB a tick: a test that floods its output cannot keep the checks below from running */
            while (tick < 65536) {
                char *nl;
                if (ll + 4097 > lcap) {   /* room for the next read: the line buffer grows (any length up to GTR_LINE_MAX) */
                    char *nb = lcap < GTR_LINE_MAX ? realloc(lb, lcap * 2) : NULL;
                    if (nb) { lb = nb; lcap *= 2; }
                    else { ll = 0; skipping = 1; }   /* one line far too long: dropped, up to its end */
                }
                if ((got = read(pfd[0], lb + ll, lcap - 1 - ll)) <= 0) break;
                tick += (size_t)got;
                ll += (size_t)got;
                lb[ll] = 0;
                while ((nl = memchr(lb, '\n', ll))) {
                    *nl = 0;
                    if (!skipping) step_line(x, v, lb, &last);
                    skipping = 0;
                    memmove(lb, nl + 1, ll - (size_t)(nl + 1 - lb));
                    ll -= (size_t)(nl + 1 - lb);
                    lb[ll] = 0;
                }
            }
            if (got == 0 && reaped) break;   /* the end of the pipe */
            if (got == 0) nap_ms(100);       /* the pipe is closed but the child still runs: do not spin */
        } else if (reaped) break;            /* the child is gone and the pipe has nothing more */
        now = mono_s();
        /* 3.0 triple check: once the child is reaped, its output is read for at most 1 s more - a helper it left behind
           that keeps the pipe open (and writes) cannot keep the search in the step */
        if (reaped && now - reaped_t > 1.0) break;
        heartbeat(x);
        if ((x->sess_lost || x->svc_gone) && !termed) { kill(-pid, SIGTERM); termed = 1; killed_at = now; }
        if (now - last_card >= 1) {
            int cs = card_state(x->pci);
            last_card = now;
            if (cs < 0) x->card_unread = 1;
            else if (!cs && !gone) { gone = 1; if (!termed) { kill(-pid, SIGTERM); termed = 1; killed_at = now; } }
        }
        if (now - last_svc >= 2) {   /* the service's reset watch every 2 s: any new reset (or a restart) ends the step */
            last_svc = now;
            svc_seen += svc_poll(x);
            if ((svc_seen > 0 || x->svc_restarted) && !termed) { kill(-pid, SIGTERM); termed = 1; killed_at = now; }
        }
        if (kw_count(x) > k0 && !termed) { kill(-pid, SIGTERM); termed = 1; killed_at = now; }
        if (g_stop && !termed) { kill(-pid, SIGTERM); termed = 3; killed_at = now; }
        if (now > deadline && !termed && !reaped) { kill(-pid, SIGTERM); termed = 2; killed_at = now; }   /* (never once it has ended) */
        if (termed && !reaped && now - killed_at > 5) { kill(-pid, SIGKILL); if (!kill9_at) kill9_at = now; }
        if (termed && !reaped && now - killed_at > 15) break;   /* it does not end (stuck in the driver): judged without it */
    }
    close(pfd[0]);
    if (ll && !skipping) step_line(x, v, lb, &last);   /* a last line without its newline (3.0 triple check) */
    free(lb);
    if (!reaped && !(x->stuck_seam_s > 0 && kill9_at > 0) && waitpid(pid, &status, WNOHANG) == pid) reaped = 1;
    if (!reaped) {   /* kept: reaped (and killed again) before any other step test, and at the end */
        kill(-pid, SIGKILL);
        x->stuck_pid = pid;
        x->stuck_kill_t = kill9_at > 0 ? kill9_at : mono_s();
    }
    if (reaped) {
        if (WIFEXITED(status)) ex = WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) sig = WTERMSIG(status);
    }
    memset(&in, 0, sizeof in);
    in.timed_out = termed == 2;
    in.stuck = !reaped;   /* it did not end even after SIGKILL: stuck in the driver (a failure, before the no-verdict endings) */
    in.exit_code = ex;
    in.signal = sig;
    {
        int cs = card_state(x->pci);
        if (cs < 0) x->card_unread = 1;
        in.card_gone = gone || !cs;
    }
    in.card_unknown = x->card_unread;
    svc_seen += svc_poll(x);
    svc_attribute(x, svc_seen, since, &mine, &others, &unclear);
    in.svc_resets = mine;
    in.svc_other = others;
    in.svc_unclear = unclear;
    in.svc_restarted = x->svc_restarted;
    in.svc_gone = x->svc_gone;
    in.kmsg_events = (int)(kw_count(x) - k0);
    in.kmsg_gap = kw_gap(x, kgap, sizeof kgap);   /* (F8: lines the reader lost: no verdict) */
    kw_judged(x);
    in.stopped = termed == 3;
    in.session_lost = x->sess_lost;
    in.json = last;
    if (ex == 127 && !last) { in.exit_code = 12; }   /* the step test's program could not be started */
    in.vram_load = x->ax == BS_AX_VRAM;   /* (3.0 phase 9: its wrong values are values read back from video memory) */
    {   /* the memory error counters: a rise during the step, or between the step before and this one, fails it; counters that
           cannot be compared give no verdict (bs_ras_next, unit-tested) */
        int ok1 = x->ax == BS_AX_VRAM ? ras_read(x, &ras1) : 0;
        ras_r1 = x->ax == BS_AX_VRAM ? bs_ras_next(&x->rast, ok1, ras1, &ras_why1) : BS_RAS_SAME;
        if (ras_r1 == BS_RAS_ROSE) in.mem_errors = 1;
        else if (ras_r0 == BS_RAS_ROSE) in.mem_errors = 2;
        if (ras_r0 == BS_RAS_UNCLEAR) in.mem_unclear = ras_why0;
        else if (ras_r1 == BS_RAS_UNCLEAR) in.mem_unclear = ras_why1;
    }
    if (!final) {   /* the speed rules of the overclock, the efficiency and the VRAM search: steps only, never a final-check load */
        in.speed_rule = x->a->judge == BSJ_SPEED_DROP ? BS_SPEED_DROP : x->a->judge == BSJ_TABLE ? BS_SPEED_TABLE :
                        x->a->judge == BSJ_BANDWIDTH ? BS_SPEED_BANDWIDTH : BS_SPEED_NONE;
        in.best_bw = x->best_bw;
        in.probe_mb = x->probe_mb;
        in.probe_reps = x->probe_reps;
        in.value = v;
        in.best_value = x->best_bw_v == BS_NONE ? 0 : x->best_bw_v;
        in.prev_gflops = x->prev_gf;
        in.best_gflops = x->best_gf;
        in.drop_pct = x->c.drop_pct;
    }
    in.watts = x->watts_n > 0 ? x->watts_sum / x->watts_n : -1;
    if (!final && x->a->judge == BSJ_TABLE) {   /* (3.0 phase 8 triple check: is that power draw believable for this row?) */
        in.watts_limit = v;
        in.samples = x->samp_n;
        in.watts_samples = x->watts_n;
        in.watts_last_t = x->watts_last_t;
        in.seconds_planned = seconds;
    }
    bs_judge(&in, &out);
    /* a pass needs the session and the value confirmed - and so does a speed drop (3.0 phase 8): a card that the
       service put back on its start values in the middle of the step is slower too, and that is no verdict */
    /* (3.0 phase 9: and so does a bandwidth that stopped rising or fell) */
    if ((out.verdict == BSV_PASS || !strcmp(out.failure, "speed-drop") || !strcmp(out.failure, "bandwidth-flat") || !strcmp(out.failure, "bandwidth-fell")) &&
        !confirm_step(x, v, cwhy, sizeof cwhy)) {
        in.unconfirmed = cwhy;
        in.session_lost = x->sess_lost;
        in.svc_gone = x->svc_gone;
        bs_judge(&in, &out);
    }
    free(last);
    s->verdict = out.verdict;
    snprintf(s->failure, sizeof s->failure, "%s", out.failure);
    snprintf(s->detail, sizeof s->detail, "%s", ex == 127 && !in.json ? "the step test's program could not be started" : out.detail);
    if (x->svc_pinned_by_one && !strcmp(s->failure, "service-reset")) {
        size_t l = strlen(s->detail);
        snprintf(s->detail + l, sizeof s->detail - l, " (SRS could not tell which card it was about, and this PC has only this graphics card)");
    }
    if (x->svc_unread > 0) {   /* said plainly: the service's watch was not read the whole time */
        size_t l = strlen(s->detail);
        snprintf(s->detail + l, sizeof s->detail - l, "%sSRS's GPU service's reset watch could not be read %d time%s during this step", l ? "; " : "",
                 x->svc_unread, x->svc_unread == 1 ? "" : "s");
    }
    s->seconds = mono_s() - t0;
    s->watts = in.watts;
    s->bw = out.bw;
    s->probe_mb = out.probe_mb;
    s->probe_reps = out.probe_reps;
    if (!final && s->verdict == BSV_PASS && x->ax == BS_AX_VRAM && out.bw > x->best_bw) {   /* the best bandwidth so far, and the probe's size */
        x->best_bw = out.bw;
        x->best_bw_v = v;
        if (!x->probe_mb) x->probe_mb = out.probe_mb;
        if (!x->probe_reps) x->probe_reps = out.probe_reps;
    }
    if (!final && s->verdict == BSV_PASS && out.gflops > 0) { x->prev_gf = out.gflops; if (out.gflops > x->best_gf) x->best_gf = out.gflops; }
    s->gflops = out.gflops;
    s->errors = out.errors;
    s->hot_c = out.hot_c;
    s->power_w = out.power_w;
    s->clock_mhz = out.clock_mhz;
    {
        char o1[40], o2[40], o3[40] = "", o4[64] = "";
        if (s->watts > 0) snprintf(o3, sizeof o3, ",\"watts\":%.1f", s->watts);
        if (s->bw > 0) snprintf(o4, sizeof o4, ",\"bandwidth_gbs\":%.1f,\"probe_mb\":%d,\"probe_reps\":%d", s->bw, s->probe_mb, s->probe_reps);
        emit(x, final ? "final_result" : "step_result",
             ",\"value\":%d,\"index\":%d,\"total\":%d,\"verdict\":\"%s\",\"failure\":\"%s\",\"detail\":%s,\"seconds\":%.0f,\"gflops\":%.1f,\"errors\":%ld%s%s%s%s",
             v, index, total, s->verdict == BSV_PASS ? "pass" : s->verdict == BSV_FAIL ? "fail" : "none", s->failure, jq(q2, sizeof q2, s->detail),
             s->seconds, s->gflops, s->errors < 0 ? 0 : s->errors, oi(o1, sizeof o1, "hot_c", s->hot_c), oi(o2, sizeof o2, "power_w", s->power_w), o3, o4);
    }
    if (!x->o->events && x->ax == BS_AX_VRAM && s->bw > 0)   /* the number the bandwidth rule judges (3.0 phase 9) */
        printf("  bandwidth %.1f GB/s (median of the probe's copies, %d MiB)%s\n", s->bw, s->probe_mb, final ? " - not judged in the final check" : "");
    else if (!x->o->events && !final && x->a->judge != BSJ_ERRORS && s->gflops > 0) {   /* the number the speed rules judge */
        if (x->a->judge == BSJ_TABLE && s->watts > 0) printf("  speed %.1f GFLOPS at %.0f W drawn: %.3f GFLOPS per watt\n", s->gflops, s->watts, s->gflops / s->watts);
        else printf("  speed %.1f GFLOPS\n", s->gflops);
    }
    if (!x->o->events) {   /* "passed (65 s)", "FAILED: wrong results - 7 wrong results (12 s)" (3.0 triple check: no "passed: passed") */
        if (s->verdict == BSV_PASS) printf("  passed%s%s (%.0f s)\n", s->detail[0] ? " - " : "", s->detail, s->seconds);
        else printf("  %s: %s%s%s (%.0f s)\n", s->verdict == BSV_FAIL ? "FAILED" : "no verdict", bs_failure_words(s->failure), s->detail[0] ? " - " : "",
                    s->detail, s->seconds);
        fflush(stdout);
    }
}

/* an idle wait (the final check's pause between two loads; the wait for the typed number at the suggested cap): the
   heartbeat goes on, and both reset watches and the card are watched as during a step. What they find is judged by
   bs_judge itself (pause = 1), so the order of findings is the steps' order; *out is that verdict (BSV_PASS = nothing
   found). done (may be NULL) is asked four times a second: a non-zero answer ends the wait and is returned (0 = the
   time is over, Stop, the service gone, or a finding) */
static int idle_watch(gtr_ctx *x, double max_s, int (*done)(gtr_ctx *), bs_step_out *out)
{
    double t0 = mono_s(), last_svc = t0, since = x->svc_last >= 0 ? x->svc_last_boot : boot_s();
    long k0 = x->k_seen, seen = 0;   /* (from the search's cursor, F7) */
    int bad = 0, rc = 0, gone = 0, unread = 0;
    char kgap[160];
    x->svc_restarted = 0;
    x->svc_unread = 0;
    while (mono_s() - t0 < max_s && !g_stop && !x->svc_gone) {
        int cs;
        heartbeat(x);
        if (mono_s() - last_svc >= 2) { last_svc = mono_s(); seen += svc_poll(x); }   /* every 2 s, as during a step */
        /* RTM review L86: what the card's folder showed is remembered here - gone, or unreadable (no verdict) - and not
           read again afterwards: one unreadable read ended the pause, the reads after it worked, and the wait counted as
           "no answer in time" */
        cs = card_state(x->pci);
        {   /* (test switch SRS_TEST_PAUSE_UNREADABLE_ONCE: one read of the card's folder, a second into the first wait, counts
               as unreadable - the reads before and after it work) */
            static int once;
            if (!once && testing() && getenv("SRS_TEST_PAUSE_UNREADABLE_ONCE") && mono_s() - t0 > 1.0) { once = 1; cs = -1; }
        }
        if (!cs) gone = 1;
        else if (cs < 0) unread = 1;
        if (kw_count(x) > k0 || kw_gap(x, kgap, sizeof kgap) || seen > 0 || x->svc_restarted || gone || unread) { bad = 1; break; }
        if (done && (rc = done(x))) break;
        nap_ms(250);
    }
    seen += svc_poll(x);
    if (!bad && (seen > 0 || x->svc_restarted || x->svc_gone || kw_count(x) > k0 || kw_gap(x, kgap, sizeof kgap))) bad = 1;
    memset(out, 0, sizeof *out);
    out->failure = "";
    out->verdict = BSV_PASS;
    if (bad) {   /* judged by the same rules, in the same order, as a step (3.0 phase 6 review 3) */
        bs_step_in in;
        int mine = 0, others = 0, unclear = 0;
        memset(&in, 0, sizeof in);
        svc_attribute(x, seen, since, &mine, &others, &unclear);
        int cs = card_state(x->pci);
        in.pause = 1;
        in.card_gone = gone || !cs;
        in.card_unknown = unread || cs < 0;
        in.kmsg_events = (int)(kw_count(x) - k0);
        in.kmsg_gap = kw_gap(x, kgap, sizeof kgap);
        in.svc_resets = mine;
        in.svc_other = others;
        in.svc_unclear = unclear;
        in.svc_restarted = x->svc_restarted;
        in.svc_gone = x->svc_gone;
        bs_judge(&in, out);
        if (out->verdict != BSV_PASS) rc = 0;
    }
    kw_judged(x);
    return rc;
}

/* ------------------------------------------------------------------ the pause at the suggested cap (3.0 phase 8)
   "Find a safe overclock" stops before the first value above the suggested cap (+500 MHz) and goes on only when the
   user types the search's LAST value THEN - the same typed number as Try a setting asks for a clock offset above the
   cap (burner_warn.c bw_typed_ok). Nothing given before the pause counts: not --yes, not an option, not an answer file
   that was there already (it is removed when the pause begins). The answer comes from the terminal the search runs
   in, or from the answer file that "burner search continue" and the SRS window write for THIS run while it waits; no
   answer in pause_s (10 minutes) ends the search at the cap. The card waits on the last value that passed, with its
   marker on disk, the session's heartbeat going and both reset watches read. */
#define GTR_ANS_NONE 0
#define GTR_ANS_YES 1
#define GTR_ANS_NO 2
#define GTR_ANS_LOST 3               /* the session ended meanwhile */
static int g_pause_to;               /* the number that must be typed (the search's last value) */

/* (the typed number is checked by burner_search.c bs_typed_is: Try a setting's own rule for a clock offset) */
#define typed_is bs_typed_is

/* the answer files of run in the runs folder: written whole (a temporary file, then linked or renamed), 0600, the user's
   own. RUN.answer = a confirmation (link(): the first one stands), RUN.decline = a decline (read first: it always wins
   over a confirmation the search has not taken yet) - 3.0 phase 8 triple check */
static const char *answer_path(const char *run, char *b, size_t n) { char d[400]; snprintf(b, n, "%s/%s.answer", gtr_runs_dir(d, sizeof d), run); return b; }
static const char *decline_path(const char *run, char *b, size_t n) { char d[400]; snprintf(b, n, "%s/%s.decline", gtr_runs_dir(d, sizeof d), run); return b; }
static const char *pause_path(const char *run, char *b, size_t n) { char d[400]; snprintf(b, n, "%s/%s.pause", gtr_runs_dir(d, sizeof d), run); return b; }

/* read (and remove) one answer file: GTR_ANS_YES / GTR_ANS_NO; GTR_ANS_NONE = none, or one that does not count (said).
   The file is first renamed to a name of this search's own, then read (3.0 phase 8 triple check: an answer written in
   the moment between the read and the removal is never removed unread) */
static int answer_take_one(gtr_ctx *x, const char *path, int decline)
{
    struct stat sb;
    char buf[600], typed[40] = "", took[600];
    ssize_t l;
    int fd, ok, k;
    snprintf(took, sizeof took, "%s.taken%d", path, (int)getpid());
    if (rename(path, took)) return GTR_ANS_NONE;   /* (none there) */
    fd = open(took, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    ok = fd >= 0 && !fstat(fd, &sb) && S_ISREG(sb.st_mode) && sb.st_uid == getuid() && sb.st_size > 0 && sb.st_size < (off_t)sizeof buf;
    l = ok ? read(fd, buf, sizeof buf - 1) : -1;
    if (fd >= 0) close(fd);
    unlink(took);   /* read once */
    if (l <= 0) { say(x, "An answer file that is not this user's own small file was ignored. The search still waits."); return GTR_ANS_NONE; }
    buf[l] = 0;
    k = bs_answer_parse(buf, x->run, typed, sizeof typed);   /* (burner_search.c: unit-tested and fuzzed) */
    if (k == BS_ANSWER_NONE) { say(x, "An answer that is not for this search was ignored. The search still waits."); return GTR_ANS_NONE; }
    if (k == BS_ANSWER_DECLINE) return GTR_ANS_NO;
    if (decline) { say(x, "A decline file that does not decline was ignored. The search still waits."); return GTR_ANS_NONE; }
    if (typed_is(typed, g_pause_to)) return GTR_ANS_YES;
    say(x, "The number typed does not match (%s needs %d typed). Not confirmed; the search still waits.", x->a->title, g_pause_to);
    return GTR_ANS_NONE;
}
/* the decline first: it always wins over a confirmation not taken yet */
static int answer_take(gtr_ctx *x)
{
    int a = answer_take_one(x, x->decp, 1);
    return a != GTR_ANS_NONE ? a : answer_take_one(x, x->ansp, 0);
}

/* one whole line typed on the terminal (3.0 phase 8 triple check): -1 = no whole line yet; 0 = a line that cannot be the
   number (longer than the buffer: it is thrown away up to its end); 1 = the line, in x->tline */
static int tty_line(gtr_ctx *x, const char *b, size_t n, size_t *used)
{
    size_t i;
    for (i = 0; i < n; i++) {
        char c = b[i];
        if (c == '\n') {
            int whole = !x->tdiscard;
            x->tline[x->tlen < sizeof x->tline ? x->tlen : sizeof x->tline - 1] = 0;
            x->tlen = 0;
            x->tdiscard = 0;
            *used = i + 1;
            return whole;
        }
        if (x->tdiscard) continue;
        if (x->tlen + 1 >= sizeof x->tline) { x->tdiscard = 1; x->tlen = 0; continue; }   /* too long: not the number */
        x->tline[x->tlen++] = c;
    }
    *used = n;
    return -1;
}

static int pause_done(gtr_ctx *x)
{
    int a;
    if (x->sess_lost) return GTR_ANS_LOST;
    if ((a = answer_take(x)) != GTR_ANS_NONE) return a;
    if (x->tty) {   /* the terminal: never a blocking read - the session's heartbeat must go on */
        struct pollfd p = { 0, POLLIN, 0 };
        if (poll(&p, 1, 0) > 0) {
            char buf[256];
            size_t o = 0, used;
            ssize_t l = read(0, buf, sizeof buf);
            if (l <= 0) {   /* Ctrl-D (or the terminal is gone): said, and only the answer files are left */
                x->tty = 0;
                printf("\nThe terminal gave no more input (Ctrl-D). This terminal is not asked any more: answer from another terminal with\n"
                       "  sysreport-search burner search continue --confirm to=%d   (or --no to end the search here)\n"
                       "or the search ends at the suggested cap when its wait is over.\n", g_pause_to);
                fflush(stdout);
                return GTR_ANS_NONE;
            }
            /* every whole line of what was read: the first that answers decides; a line without its Enter is kept for the
               next read; a line longer than the buffer is not the number, whatever it ends with */
            while (o < (size_t)l) {
                int w = tty_line(x, buf + o, (size_t)l - o, &used);
                o += used;
                if (w < 0) break;
                if (w == 1) {
                    x->tline[strcspn(x->tline, "\r")] = 0;
                    if (typed_is(x->tline, g_pause_to)) return GTR_ANS_YES;
                    if (!x->tline[strspn(x->tline, " \t")] || !strcasecmp(x->tline, "no") || !strcasecmp(x->tline, "n")) return GTR_ANS_NO;
                }
                printf("That is not %d. Type %d to go on past the suggested cap, or press Enter to end the search here: ", g_pause_to, g_pause_to);
                fflush(stdout);
            }
        }
    }
    return GTR_ANS_NONE;
}

/* the pause before next (the first value above the suggested cap); held = the value the card is on (BS_NONE = nothing
   set yet). Returns GTR_ANS_YES (go on; x->past_ok is set), GTR_ANS_NO (not confirmed: declined, or no answer in time),
   GTR_ANS_LOST (Stop, the session or the service gone: the caller's endings say which), or -1 with *out a finding of
   the watches during the wait (not a pass) */
static int cap_pause(gtr_ctx *x, int next, int held, bs_step_out *out)
{
    char body[400], q[900], text[700];
    int last = x->vals[x->nval - 1], r, wrote;
    memset(out, 0, sizeof *out);
    out->failure = "";
    out->verdict = BSV_PASS;
    g_pause_to = last;
    unlink(x->ansp);   /* an answer from before the pause never counts */
    unlink(x->decp);
    if (x->tty && (!isatty(0) || !isatty(1) || tcgetpgrp(0) != getpgrp() || tcgetpgrp(1) != getpgrp())) x->tty = 0;
    /* the card waits on held: a lock-up (or a kill) meanwhile is remembered - as a step that never finished WHILE THE
       SEARCH WAITED (3.0 phase 8 triple check: held had passed its step; the note says so) */
    if (held != BS_NONE && mark_put(x, held, GTR_ENDED_PAUSED)) return GTR_ANS_LOST;   /* (written over any marker of held) */
    snprintf(body, sizeof body, "{\"format\":\"srs-burner-pause\",\"run\":\"%s\",\"pid\":%d,\"next\":%d,\"to\":%d,\"cap\":%d,\"wait_s\":%d}\n", x->run,
             (int)getpid(), next, last, x->cap, x->pause_s);
    wrote = write_synced(x->pausep, body) != -1;   /* (the window's note: in place is enough) */
    snprintf(text, sizeof text, "The search has reached the suggested cap (%s). Clock offsets above it have frozen and reset cards in testing. "
             "To let the search go on, up to %s at most, type %d now (Try a setting asks for the same typed number above the cap). Without "
             "it the search ends here, with what it has found so far. It waits %d minutes.", vu(x, x->cap), vu(x, last), last, (x->pause_s + 59) / 60);
    emit(x, "pause", ",\"value\":%d,\"to\":%d,\"cap\":%d,\"wait_s\":%d,\"text\":%s", next, last, x->cap, x->pause_s, jq(q, sizeof q, text));
    if (!x->o->events) {
        printf("\nPAUSED at the suggested cap.\n%s\n", text);
        fflush(stdout);
        /* nothing typed on the terminal before the question counts: whatever waits in its input (a "600" typed ahead
           during the earlier steps) is thrown away right before the prompt (3.0 phase 8 triple check: not before the
           files are written, which takes a moment) */
        if (x->tty) { tcflush(0, TCIFLUSH); x->tlen = 0; x->tdiscard = 0; }
        if (x->tty) printf("Type %d to go on past the suggested cap, or press Enter to end the search here: ", last);
        else printf("(No terminal to ask on: answer from another terminal with  sysreport-search burner search continue --confirm to=%d\n"
                    " or end it here with  sysreport-search burner search continue --no)\n", last);
        fflush(stdout);
    }
    if (!wrote && !x->tty) {   /* nobody could answer: said, and the search ends at the cap */
        say(x, "The pause's file %s could not be written, so no answer could reach the search: it ends at the suggested cap.", x->pausep);
        r = GTR_ANS_NO;
    } else r = idle_watch(x, x->pause_s, pause_done, out);
    unlink(x->pausep);
    unlink(x->ansp);
    unlink(x->decp);
    if (out->verdict != BSV_PASS) {
        emit(x, "pause_end", ",\"confirmed\":false,\"text\":%s", jq(q, sizeof q, out->verdict == BSV_FAIL ? "the wait ended with a finding of the reset watches or the card's folder" : "the wait ended without a verdict (see the step's result)"));
        return -1;   /* the marker stays: the card is on held, and something happened there */
    }
    if (g_stop || x->svc_gone || r == GTR_ANS_LOST || x->sess_lost) {
        emit(x, "pause_end", ",\"confirmed\":false,\"text\":%s", jq(q, sizeof q, "the search ended while it waited"));
        return GTR_ANS_LOST;
    }
    if (held != BS_NONE && x->mark_v == held) unmark(x);   /* held passed its step, and nothing happened while the card waited on it */
    if (r == GTR_ANS_YES) {
        x->past_ok = 1;
        x->c.past_ok = 1;
        emit(x, "pause_end", ",\"confirmed\":true,\"to\":%d,\"text\":%s", last, jq(q, sizeof q, "the number was typed: the search goes on past the suggested cap"));
        say(x, "Confirmed (%d typed): the search goes on past the suggested cap, up to %s at most.", last, vu(x, last));
        return GTR_ANS_YES;
    }
    snprintf(text, sizeof text, "%s: the search ends at the suggested cap (%s) and sends no value above it.",
             r == GTR_ANS_NO ? "Not confirmed" : "No answer in time", vu(x, x->cap));
    emit(x, "pause_end", ",\"confirmed\":false,\"text\":%s", jq(q, sizeof q, text));
    say(x, "%s", text);
    return GTR_ANS_NO;
}

int gtr_pause_get(char *run, size_t rn, int *next, int *to, int *cap)
{
    char r[64] = "", p[500], *t, fr[80] = "";
    int pid = 0, keep = g_nomkdir, a = BS_NONE, b = BS_NONE, c = BS_NONE, ok;
    if (!gtr_running(&pid, r, sizeof r) || !r[0]) return 0;
    g_nomkdir = 1;
    t = slurp(pause_path(r, p, sizeof p), 1024);
    g_nomkdir = keep;
    if (!t) return 0;
    ok = tj_text(tj_key(t, "run"), fr, sizeof fr) && !strcmp(fr, r) && tj_num(tj_key(t, "next"), &a) && tj_num(tj_key(t, "to"), &b) && tj_num(tj_key(t, "cap"), &c);
    free(t);
    if (!ok) return 0;
    if (run && rn) snprintf(run, rn, "%s", r);
    if (next) *next = a;
    if (to) *to = b;
    if (cap) *cap = c;
    return 1;
}

int gtr_answer_run(const char *typed, char *rrun, size_t rn, char *why, size_t n)
{
    char run[64], p[500], tmp[540], body[300];
    int to = BS_NONE, fd, keep = g_nomkdir, rc = -1, e = 0;
    if (n) why[0] = 0;
    if (rn) rrun[0] = 0;
    if (!gtr_pause_get(run, sizeof run, NULL, &to, NULL)) {
        snprintf(why, n, "no search is waiting for an answer now (a search asks only while it is paused at the suggested cap)");
        return -1;
    }
    if (rn) snprintf(rrun, rn, "%s", run);
    if (typed && !typed_is(typed, to)) {
        snprintf(why, n, "that is not the number the search asks for (%d: its last value). Nothing was confirmed; the search still waits", to);
        return -1;
    }
    /* the number itself is written, not what was typed around it (3.0 phase 8 triple check: "   600" passed the check
       here but could be cut by the search's reader, which then ignored it) */
    if (typed) snprintf(body, sizeof body, "{\"format\":\"srs-burner-answer\",\"run\":\"%s\",\"typed\":\"%d\"}\n", run, to);
    else snprintf(body, sizeof body, "{\"format\":\"srs-burner-answer\",\"run\":\"%s\",\"decline\":true}\n", run);
    g_nomkdir = 1;
    if (typed) answer_path(run, p, sizeof p); else decline_path(run, p, sizeof p);
    g_nomkdir = keep;
    snprintf(tmp, sizeof tmp, "%s.new%d", p, (int)getpid());
    unlink(tmp);
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0) {
        if (write(fd, body, strlen(body)) == (ssize_t)strlen(body) && !fsync(fd) && !close(fd)) {
            fd = -1;
            /* a confirmation: link() refuses an existing one - the first answer stands. A decline replaces whatever is
               there (the search reads it first anyway) */
            if (typed ? !link(tmp, p) : !rename(tmp, p)) rc = 0;
            else if (typed && errno == EEXIST) rc = 1;
            e = errno;
        } else { e = errno; close(fd); }
        unlink(tmp);
    } else e = errno;
    if (rc == 1) snprintf(why, n, "an answer for this pause was already sent (the first one stands)");
    else if (rc) snprintf(why, n, "the answer could not be written (%s)", strerror(e));
    return rc;
}
int gtr_answer(const char *typed, char *why, size_t n) { return gtr_answer_run(typed, NULL, 0, why, n); }

int gtr_pause_outcome(const char *run, double wait_s, int *confirmed, char *text, size_t tn)
{
    double t0 = mono_s();
    char p[600];
    int keep = g_nomkdir;
    if (tn) text[0] = 0;
    *confirmed = 0;
    g_nomkdir = 1;
    gtr_events_path(run, p, sizeof p);
    g_nomkdir = keep;
    for (;;) {
        FILE *f = fopen(p, "re");
        char *line = NULL;
        size_t cap = 0;
        int found = 0;
        if (f) {
            while (getline(&line, &cap, f) > 0) {
                bs_event e;
                if (strstr(line, "\"pause_end\"") && bs_event_parse(line, &e) && e.kind == BSE_PAUSE_END) {
                    *confirmed = e.confirmed;
                    if (tn) snprintf(text, tn, "%s", e.text);
                    found = 1;
                }
            }
            free(line);
            fclose(f);
        }
        if (found) return 1;
        if (mono_s() - t0 >= wait_s) return 0;
        nap_ms(100);
    }
}

/* "key":{"voltage_offset_mv":..,"sclk_offset_mhz":..,"mclk_max_mhz":..,"power_limit_w":..}, null for a value not known */
static void vals_json(FILE *f, const char *key, const int v[GTV_N])
{
    fprintf(f, ",\"%s\":{\"voltage_offset_mv\":", key);
    if (v[GTV_VO] == GTN_NONE) fputs("null", f); else fprintf(f, "%d", v[GTV_VO]);
    j_i(f, "sclk_offset_mhz", v[GTV_SCLK]); j_i(f, "mclk_max_mhz", v[GTV_MCLK]); j_i(f, "power_limit_w", v[GTV_POWER]);
    fputc('}', f);
}

/* the result record (with a suggestion; SRS's profiles import it: burner profile import-result), then the run record (history). Returns
   GTR_REC_FAILED and / or GTR_RES_FAILED (3.0 triple check: a record that could not be written is said, never named as
   written; x->io_why says why) */
#define GTR_REC_FAILED 1
#define GTR_RES_FAILED 2
static int write_records(gtr_ctx *x, const char *started, const char *ending, const char *failure, int have_good, int last_good,
                          int first_fail, int have_sug, int sug, int have_part, int part, int checked, const char *final_result,
                          const char *summary, const int end_v[GTV_N])
{
    jbuf j;
    FILE *f;
    char *t, fin[40], d[400];
    int i, rc = 0, res_ok = 0, res_errno = 0, rec_errno = 0, n2b = 0;
    const gtune_gpu *g = &x->st->gpu[x->idx];
    now_iso(fin, sizeof fin);
    if (have_sug && (f = jb_open(&j))) {
        /* the result record: what SRS's profiles import (format srs-burner-result 1; burner_profile.c bpf_from_result) */
        fprintf(f, "{\"format\":\"srs-burner-result\",\"format_version\":1");
        j_s(f, "kind", x->a->id); j_s(f, "run", x->run); j_s(f, "created", fin); j_s(f, "srs_version", SRS_VERSION);
        fprintf(f, ",\"card\":{\"pci\":\"%s\",\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\",\"subsystem_vendor_id\":\"0x%04x\",\"subsystem_device_id\":\"0x%04x\"",
                x->pci, g->vendor_id & 0xffff, g->device_id & 0xffff, g->sub_vendor & 0xffff, g->sub_device & 0xffff);
        j_s(f, "name", x->name);
        fputc('}', f);
        fprintf(f, ",\"values\":{\"%s\":%d}", x->a->key, sug);
        /* the values the search did not change (as the card had them when it began) */
        {
            static const char *const k[GTV_N] = { "voltage_offset_mv", "sclk_offset_mhz", "mclk_max_mhz", "power_limit_w" };
            static const int gv[GTV_N] = { GTV_VO, GTV_SCLK, GTV_MCLK, GTV_POWER };
            int n2 = 0;
            fputs(",\"other_values_during_search\":{", f);
            for (i = 0; i < GTV_N; i++) {
                if (gv[i] == ax_gtv(x->ax)) continue;
                fprintf(f, "%s\"%s\":", n2++ ? "," : "", k[i]);
                if (x->start_v[gv[i]] == GTN_NONE) fputs("null", f); else fprintf(f, "%d", x->start_v[gv[i]]);
            }
            fputc('}', f);
        }
        /* 3.0 phase 8: what the importer checks. A clock offset above the suggested cap is a suggestion only when the
           number was typed at this search's pause; a power limit is one only below the limit the card had and at or
           below its factory limit */
        if (x->ax == BS_AX_CLOCK) fprintf(f, ",\"suggested_cap_mhz\":%d,\"past_cap_confirmed\":%s", x->cap, x->past_ok ? "true" : "false");
        if (x->ax == BS_AX_POWER) {
            fprintf(f, ",\"factory_power_w\":%d,\"start_power_w\":%d,\"keeps_percent\":%d", x->factory_w, x->start_v[GTV_POWER], x->c.share_pct);
            j_s(f, "measured", x->eff_note);
        }
        if (x->ax == BS_AX_VRAM) {   /* 3.0 phase 9: what the importer checks (above the start, one step below the best) and the curve */
            fprintf(f, ",\"start_mclk_mhz\":%d,\"best_mhz\":%d,\"best_gbs\":%.1f,\"bandwidth\":[", x->c.start, x->best_bw_v == BS_NONE ? 0 : x->best_bw_v, x->best_bw);
            for (i = 0, n2b = 0; i < x->nrec; i++)
                if (!x->rec[i].final && x->rec[i].bw > 0) fprintf(f, "%s{\"mhz\":%d,\"gbs\":%.1f,\"verdict\":\"%s\"}", n2b++ ? "," : "", x->rec[i].value, x->rec[i].bw,
                                                                x->rec[i].verdict == BSV_PASS ? "pass" : x->rec[i].verdict == BSV_FAIL ? "fail" : "none");
            fputc(']', f);
        }
        fputs(",\"tier\":null", f);
        fprintf(f, ",\"checked\":%s,\"checked_by\":{", checked ? "true" : "false");
        fprintf(f, "\"test\":\"SRS GPU Burnin (%s%s%s)\",\"seconds_per_step\":%d,\"step\":%d,\"margin\":%d,\"final_check_s\":%d", x->o->backend,
                x->ax == BS_AX_VRAM ? ", VRAM pattern + bandwidth" : "", x->c.pulse_on_s > 0 ? ", pulsed load" : "", x->c.seconds, x->c.step,
                x->ax == BS_AX_VRAM ? x->c.step : x->c.margin, checked ? x->c.final_s : 0);
        if (x->c.pulse_on_s > 0) fprintf(f, ",\"pulse_on_s\":%d,\"pulse_off_s\":%d", x->c.pulse_on_s, x->c.pulse_off_s);   /* (4.2.1) */
        j_s(f, "unit", x->a->unit);
        j_s(f, "final_check", final_result);
        fputc('}', f);
        j_i(f, "last_good", have_good ? last_good : BS_NONE);
        j_i(f, "first_fail", first_fail);
        j_s(f, "run_record", x->recp);
        fputs("}\n", f);
        if ((t = jb_close(&j))) { gtr_results_dir(d, sizeof d); if (write_synced(x->resp, t) != -1) res_ok = 1; else res_errno = errno; free(t); }
    }
    if ((f = jb_open(&j))) {
        fprintf(f, "{\"format\":\"srs-burner-run\",\"format_version\":1");
        j_s(f, "run", x->run); j_s(f, "kind", x->a->id); j_s(f, "srs_version", SRS_VERSION);
        j_s(f, "started", started); j_s(f, "finished", fin);
        fprintf(f, ",\"card\":{\"pci\":\"%s\",\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\",\"subsystem_vendor_id\":\"0x%04x\",\"subsystem_device_id\":\"0x%04x\"",
                x->pci, g->vendor_id & 0xffff, g->device_id & 0xffff, g->sub_vendor & 0xffff, g->sub_device & 0xffff);
        j_s(f, "name", x->name);
        fputc('}', f);
        fprintf(f, ",\"plan\":{\"start\":%d,\"stop\":%d,\"step\":%d,\"seconds\":%d,\"margin\":%d,\"final_s\":%d,\"final_on_s\":%d,\"final_off_s\":%d,"
                "\"backend\":\"%s\",\"limit_c\":%d,\"floor\":%d,\"suggest_floor\":%d,\"crash\":", x->c.start, x->c.stop, x->c.step, x->c.seconds, x->c.margin,
                x->c.final_s, x->c.final_on_s, x->c.final_off_s, x->o->backend, x->o->limit_c, x->b.floor, x->b.suggest_floor);
        if (x->b.crash == BS_NONE) fputs("null", f); else fprintf(f, "%d", x->b.crash);
        fprintf(f, ",\"load\":\"%s\",\"pulse_on_s\":%d,\"pulse_off_s\":%d", x->ax == BS_AX_VRAM ? "vram" : x->c.pulse_on_s > 0 ? "pulsed" : "steady",
                x->c.pulse_on_s, x->c.pulse_off_s);   /* 4.2.1 (0/0 = steady) */
        if (x->ax == BS_AX_CLOCK) fprintf(f, ",\"suggested_cap\":%d,\"drop_percent\":%d", x->cap, x->c.drop_pct);
        if (x->ax == BS_AX_POWER) fprintf(f, ",\"origin\":%d,\"factory_power_w\":%d,\"keeps_percent\":%d,\"start_above_factory_confirmed\":%s,\"one_row\":%s",
                                          x->b.origin, x->factory_w, x->c.share_pct, x->above_start ? "true" : "false", x->c.one_row ? "true" : "false");
        if (x->ax == BS_AX_VRAM) fprintf(f, ",\"noise_percent\":%d,\"min_gain_percent\":%.1f,\"memory_error_counters\":%s,\"memory_temperature\":%s",
                                         BS_BW_NOISE_PCT, BS_BW_MIN_GAIN_PCT, x->ras ? "true" : "false", x->mem_c >= 0 ? "true" : "false");
        fputs(",\"values\":[", f);
        for (i = 0; i < x->nval; i++) fprintf(f, "%s%d", i ? "," : "", x->vals[i]);
        fputs("]}", f);
        vals_json(f, "card_at_start", x->start_v);
        if (end_v) vals_json(f, "card_at_end", end_v);
        fputs(",\"steps\":[", f);
        for (i = 0; i < x->nrec; i++) {
            const st_rec *s = &x->rec[i];
            fprintf(f, "%s{\"value\":%d,\"final\":%s,\"verdict\":\"%s\"", i ? "," : "", s->value, s->final ? "true" : "false",
                    s->verdict == BSV_PASS ? "pass" : s->verdict == BSV_FAIL ? "fail" : s->verdict == BSV_LIMIT ? "limit" : "none");
            j_s(f, "failure", s->failure); j_s(f, "detail", s->detail);
            fprintf(f, ",\"seconds\":%.0f,\"planned_seconds\":%d,\"gflops\":%.1f,\"errors\":%ld", s->seconds, s->seconds_planned, s->gflops, s->errors);
            j_i(f, "hot_c", s->hot_c); j_i(f, "power_w", s->power_w); j_i(f, "clock_mhz", s->clock_mhz);
            if (s->watts > 0) fprintf(f, ",\"watts\":%.1f", s->watts);
            if (s->bw > 0) fprintf(f, ",\"bandwidth_gbs\":%.1f,\"probe_mb\":%d,\"probe_reps\":%d", s->bw, s->probe_mb, s->probe_reps);
            fputc('}', f);
        }
        fputc(']', f);
        { int done = 0; for (i = 0; i < x->nrec; i++) done += !x->rec[i].final; fprintf(f, ",\"steps_done\":%d", done); }
        j_i(f, "last_good", have_good ? last_good : BS_NONE);
        j_i(f, "first_fail", first_fail);
        j_s(f, "ending", ending); j_s(f, "failure", failure);
        j_s(f, "final_check_end", x->fc_end ? x->fc_end : "");   /* (3.1.0: why the final check asked for did not pass) */
        j_i(f, "suggestion", have_sug ? sug : BS_NONE);
        j_i(f, "partial_suggestion", have_part ? part : BS_NONE);   /* 7.s (d): after Stop or the temperature limit, NOT checked */
        fprintf(f, ",\"checked\":%s,\"card_returned\":%s", checked ? "true" : "false", x->returned ? "true" : "false");
        if (x->ax == BS_AX_CLOCK) fprintf(f, ",\"past_cap_confirmed\":%s", x->past_ok ? "true" : "false");
        j_s(f, "final_check", final_result);
        if (x->ax == BS_AX_VOLTAGE && x->vf_text[0]) {   /* 4.2.1: did the undervolt take effect (the deepest compared step) */
            fprintf(f, ",\"undervolt_check\":{\"result\":\"%s\"", bs_vf_word(x->vf_result));
            j_i(f, "value", x->vf_value);
            if (x->vf_result != BS_VF_CANNOT) fprintf(f, ",\"measured_mv\":%.1f", x->vf_diff);
            j_s(f, "text", x->vf_text);
            fputc('}', f);
        }
        j_s(f, "summary", summary);
        j_s(f, "kernel_watch", x->k ? "on (/dev/kmsg)" : x->kwhy);
        fprintf(f, ",\"service_watch\":%s", x->svc_listen ? "true" : "false");
        j_s(f, "events_log", x->evp); j_s(f, "text_log", x->logp);
        j_s(f, "result_file", res_ok ? x->resp : "");
        fputs("}\n", f);
        if ((t = jb_close(&j))) { if (write_synced(x->recp, t) == -1) rc |= GTR_REC_FAILED, rec_errno = errno; free(t); }
        else rc |= GTR_REC_FAILED;
    } else rc |= GTR_REC_FAILED;
    if (have_sug && !res_ok) {
        rc |= GTR_RES_FAILED;
        snprintf(x->io_why, sizeof x->io_why, "the result record %s could not be written (%s)", x->resp, res_errno ? strerror(res_errno) : "out of memory");
    }
    if (rc & GTR_REC_FAILED)
        snprintf(x->io_why, sizeof x->io_why, "the run record %s could not be written (%s)", x->recp, rec_errno ? strerror(rec_errno) : "out of memory");
    return rc;
}

/* can SRS write a file in folder d (a real create, write, fsync and removal)? 0 = yes; else why (3.0 triple check: a
   search does not start when its marker, its event log or its records could not be kept) */
static int probe_dir(const char *d, char *why, size_t n)
{
    char p[600];
    int fd, rc = 0, e = 0;
    snprintf(p, sizeof p, "%s/.srs-probe-%d", d, (int)getpid());
    if ((fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600)) < 0) e = errno, rc = -1;
    else {
        if (write(fd, "probe\n", 6) != 6 || fsync(fd)) { e = errno ? errno : ENOSPC; rc = -1; }
        close(fd);
        if (unlink(p) && !rc) { e = errno; rc = -1; }
    }
    if (rc) snprintf(why, n, "SRS cannot write files in %s (%s)", d, strerror(e));
    return rc;
}

/* standard input, output and error open (on /dev/null when one is closed): a file the search opens never lands on 0, 1
   or 2, where a step test's words or the plain text would go into it (3.0 triple check) */
static void std_fds(void)
{
    int k;
    for (k = 0; k < 3; k++)
        if (fcntl(k, F_GETFD) < 0 && errno == EBADF) {
            int fd = open("/dev/null", k ? O_WRONLY : O_RDONLY);
            if (fd >= 0 && fd != k) { dup2(fd, k); close(fd); }
        }
}

void gtr_opts_default(gtr_opts *o, int axis)
{
    memset(o, 0, sizeof *o);
    bs_cfg_default(&o->c, axis);
    snprintf(o->backend, sizeof o->backend, "vulkan");
    o->limit_c = BS_DEF_LIMIT_C;
}

/* the VRAM search: a step taken back (the card gone before the next step) is not the best any more - the best bandwidth is
   that of the steps that passed up to the new last good value (3.0 phase 9 triple check: the summary and best_mhz could
   name the withdrawn step) */
static void vram_best_back(gtr_ctx *x, int last_good)
{
    int i;
    if (x->ax != BS_AX_VRAM) return;
    x->best_bw = 0;
    x->best_bw_v = BS_NONE;
    for (i = 0; last_good != BS_NONE && i < x->nrec; i++) {
        const st_rec *r = &x->rec[i];
        if (r->final || r->verdict != BSV_PASS || r->value > last_good || !(r->bw > x->best_bw)) continue;
        x->best_bw = r->bw;
        x->best_bw_v = r->value;
    }
}

static void card_values(const gtune_gpu *g, int v[GTV_N])
{
    v[GTV_VO] = g->vo_mv; v[GTV_SCLK] = g->sclk_off_mhz; v[GTV_MCLK] = g->mclk_max_mhz; v[GTV_POWER] = g->cap_w;
}

#define CC_RUNNING_WHY "the Core Cycler is running; wait for it or stop it in its window or terminal"
static int refuse(const char *why) { fprintf(stderr, "burner search: not started - %s\nNothing was changed.\n", why); return 2; }

/* which temperature GPU Burnin's limit compares: the hotspot (junction) when the card has that sensor, else the edge;
   with neither, the limit cannot stop a step (said plainly) */
static const char *temp_words(const gtune_gpu *g) { return g->junction_c >= 0 ? "hotspot (junction)" : g->edge_c >= 0 ? "edge" : "none"; }
int gtr_limit_max(const gtune_gpu *g, int *crit, const char **sensor)
{
    int c = g->junction_c >= 0 || (g->edge_c < 0 && g->junction_crit_c > 0) ? g->junction_crit_c : g->edge_crit_c, m;
    if (sensor) *sensor = g->junction_c >= 0 || (g->edge_c < 0 && g->junction_crit_c > 0) ? "hotspot (junction)" : "edge";
    if (crit) *crit = c > 0 ? c : -1;
    if (c <= 0) return 100;
    m = c - GTR_CRIT_MARGIN;
    if (m > GTR_HIGH_LIMIT_MAX) m = GTR_HIGH_LIMIT_MAX;
    return m < 100 ? 100 : m;
}

int gtr_mem_limit(const gtune_gpu *g, int limit)
{
    int m;
    if (limit <= 100 || g->mem_crit_c <= 0) return limit;
    m = g->mem_crit_c - GTR_CRIT_MARGIN;
    if (m < 100) m = 100;
    return m < limit ? m : limit;
}

static const char *temp_limit(const gtune_gpu *g, int limit, char *b, size_t n)
{
    if (g->junction_c >= 0 || g->edge_c >= 0) snprintf(b, n, "%s %d C", temp_words(g), limit);
    else snprintf(b, n, "%d C, but this card reports no temperature, so GPU Burnin cannot stop at it - watch the card yourself", limit);
    return b;
}

/* the run record while the search runs (rewritten after every step): a lock-up or a killed runner leaves a record that
   says so, with the steps up to then (3.0 phase 6 review) */
static void record_unfinished(gtr_ctx *x, const char *started, int have_good, int last_good)
{
    char keep[sizeof x->io_why];
    snprintf(keep, sizeof keep, "%s", x->io_why);
    if (write_records(x, started, "unfinished", "", have_good, last_good, BS_NONE, 0, BS_NONE, 0, BS_NONE, 0, "none",
                      "not finished: the search is running, or it ended without its last record (the PC locked up or restarted, or the "
                      "search was killed). The steps up to then are listed; burner status says whether a step never finished", NULL)) {
        if (!x->io_failed) {   /* 3.0 triple check: the search ends without a verdict */
            x->io_failed = 1;
            say(x, "Warning: %s. The search ends here without a verdict.", x->io_why);
        } else snprintf(x->io_why, sizeof x->io_why, "%s", keep);   /* the first reason stays */
    }
}

static int safe_return(gtr_ctx *x, int sug);   /* (3.1.0) */
int gtr_search(const gtr_opts *o)
{
    static gtr_ctx X;
    gtr_ctx *x = &X;
    const gtune_gpu *g;
    char why[1200], code[32], msg[GTUNE_ERR_MAX], started[40], d[400], when[40] = "", q[6600], rrun[64] = "";
    int end_ok = 0, returned = 0, lockfd = -1, i, have_good = 0, last_good = BS_NONE, first_fail = BS_NONE, have_sug = 0, sug = BS_NONE, checked = 0,
        end_v[GTV_N], rc, have_part = 0, part = BS_NONE, running = 0, rpid = 0, keep_nomkdir = g_nomkdir, svc_last_try = 0;
    const char *ending = "completed", *failure = "";
    char final_result[200] = "none", summary[3200], end_sess[16] = "";
    _Static_assert(sizeof msg >= sizeof ((gtune_result *)0)->error, "msg must hold the service's longest sentence whole (4.2.2, R4 minor)");
    const char *sess_word;
    int wr;
    struct sigaction sa;
    std_fds();
    memset(x, 0, sizeof *x);
    x->vf_value = BS_NONE;   /* (4.2.1) */
    x->o = o;
    x->c = o->c;
    x->c.past_ok = 0;   /* (3.0 phase 8 triple check: only this search's own pause sets it, never a caller) */
    /* 3.1.0: the typed start above factory counts for the power limit only; a table of one row only for a Quick tune Test
       (the window's own run name, AXIS-test-DATE) */
    if (o->c.axis != BS_AX_POWER) x->c.above_ok = x->c.one_row = 0;
    else x->c.one_row = gtr_run_is_test(o->run_id) == 1;
    x->a = &bs_axes[o->c.axis];
    x->ax = o->c.axis;
    x->cap = x->factory_w = x->max_w = BS_NONE;
    x->best_bw_v = BS_NONE;
    x->pause_s = BS_PAUSE_WAIT_S;
    /* (only a terminal this search is in the foreground of: a search put in the background must not stop on a read.
       3.0 phase 8 triple check: and only when its output goes there too - with the output in a file, the question
       would not be seen while a typed number was still taken) */
    x->tty = !o->events && isatty(0) && isatty(1) && tcgetpgrp(0) == getpgrp() && tcgetpgrp(1) == getpgrp();
    g_sval_plain = !x->a->sign;
    x->cur = BS_NONE;
    x->mark_v = BS_NONE;
    x->svc_last = -1;
    x->txt_fd = -1;
    x->grace_s = 30;
    x->quiet_ms = BS_QUIET_S * 1000;
    x->quiet_max_s = 300;
    if (testing()) {
        const char *gs = getenv("SRS_TEST_SEARCH_GRACE_S"), *qm = getenv("SRS_TEST_SEARCH_QUIET_MS"), *ss = getenv("SRS_TEST_STEP_STUCK_S");
        if (gs && *gs) x->grace_s = atoi(gs);
        if (qm && *qm) x->quiet_ms = atoi(qm);
        if (getenv("SRS_TEST_SEARCH_QUIET_MAX_S") && *getenv("SRS_TEST_SEARCH_QUIET_MAX_S")) x->quiet_max_s = atoi(getenv("SRS_TEST_SEARCH_QUIET_MAX_S"));
        if (ss && *ss) x->stuck_seam_s = atof(ss);
        if (getenv("SRS_TEST_SEARCH_PAUSE_S") && *getenv("SRS_TEST_SEARCH_PAUSE_S")) x->pause_s = atoi(getenv("SRS_TEST_SEARCH_PAUSE_S"));
        /* a test runs the real step test only on a software renderer with a made-up kernel log */
        if (!(getenv("SRS_TEST_STEP_CMD") && *getenv("SRS_TEST_STEP_CMD")) &&
            !(getenv("SRS_GPU_SOFTWARE_ONLY") && !strcmp(getenv("SRS_GPU_SOFTWARE_ONLY"), "1") && getenv("SRS_TEST_KMSG")))
            return refuse("test mode: the real step test runs only with SRS_GPU_SOFTWARE_ONLY=1 and SRS_TEST_KMSG");
        /* 3.0 Codex review run 3 F14: a search in test mode (a scripted step test, or a load on the software renderer with a
           made-up kernel log) only on a made-up /sys and through a test socket - never on the real card and the real
           service, where a scripted pass would move the card's settings without testing it */
        if (!o->plan_only && !(getenv("SRS_TEST_SYSFS_ROOT") && *getenv("SRS_TEST_SYSFS_ROOT") == '/' &&
                               getenv("SRS_BURNERD_SOCKET") && *getenv("SRS_BURNERD_SOCKET") == '/'))
            return refuse("test mode: a search runs only on a made-up /sys (SRS_TEST_SYSFS_ROOT) through a test socket (SRS_BURNERD_SOCKET)");
    }
    if (o->run_id[0]) {
        if (strspn(o->run_id, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(o->run_id) || strlen(o->run_id) > 60) return refuse("not a run name");
        snprintf(x->run, sizeof x->run, "%s", o->run_id);
    } else {
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        snprintf(x->run, sizeof x->run, "%s-%04d%02d%02d-%02d%02d%02d-%d", x->a->id, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
                 tm.tm_sec, (int)getpid() % 100000);
    }
    {   /* our own program for the step test; never one that was replaced while running */
        ssize_t l = readlink("/proc/self/exe", x->self, sizeof x->self - 1);
        if (l <= 0) return refuse("SRS could not find its own program file (/proc/self/exe)");
        x->self[l] = 0;
        if (strstr(x->self, " (deleted)")) return refuse("SRS was updated while it was running; start it again");
    }
    if (srs_runenv_get()->sandbox) {   /* the VM / sandbox notice: said first, before the agreement (gtune_can_write says it again) */
        snprintf(why, sizeof why, "SRS runs inside the %s sandbox, and every change goes through SRS's GPU service (srs-burnerd), a root "
                 "service outside the sandbox that SRS cannot use from in here. To change settings, use the SRS package for your distribution",
                 srs_runenv_get()->sb_name);
        return refuse(why);
    }
    if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) return refuse("you have not accepted the GPU tuning agreement yet (sysreport-search burner agree)");
    if (o->plan_only) {   /* the plan changes nothing: no folder, no lock, no marker converted - and it also works while a search runs */
        g_nomkdir = 1;
        running = gtr_running(&rpid, rrun, sizeof rrun);
    } else if ((lockfd = lock_take(x->run, x->a->id, why, sizeof why)) < 0) return refuse(why);
#define BAIL(w) do { if (lockfd >= 0) { lock_text_clear(lockfd); close(lockfd); } free(x->st); g_nomkdir = keep_nomkdir; return refuse(w); } while (0)
    /* 3.2: one load at a time across SRS processes - a crash during the search must never be blamed on the core the Core
       Cycler is testing (its run lock is checked AFTER this search's own lock is held: one of the two always sees the other) */
    if (!o->plan_only && cc_running_anywhere()) BAIL(CC_RUNNING_WHY);
    if (!o->plan_only) {   /* 4.0 (Task 10): the cross-chain gate, also under this search's lock (its own row is never probed) */
        char gw[300];
        if (lg_blocked(LG_BURNER_SEARCH, gw, sizeof gw)) BAIL(gw);
    }
    if (!(x->st = calloc(1, sizeof *x->st))) BAIL("out of memory");
    gtune_read(x->st, 0);
    x->idx = o->pci[0] ? gtune_find_pci(x->st, o->pci) : gtune_pick(x->st);
    if (x->idx < 0) BAIL(o->pci[0] ? "no graphics card at that PCI address" : "no graphics card found");
    g = &x->st->gpu[x->idx];
    snprintf(x->pci, sizeof x->pci, "%s", g->pci);
    snprintf(x->name, sizeof x->name, "%s", g->name);
    if (gtune_is_nvidia(g))   /* (3.0, design question 6: no NVIDIA searches in 3.0) */
        BAIL("the searches are planned for NVIDIA cards in a later version (SRS's NVIDIA support is untested on real cards); use Try a setting");
    {   /* 3.1: the temperature limit - 50..100 C as before; above 100 C only when confirmed, and at most the card's own critical
           temperature of the watched sensor minus 5 C (110 C at most) */
        int crit, mx = gtr_limit_max(g, &crit, NULL);
        if (o->limit_c < 50 || o->limit_c > GTR_HIGH_LIMIT_MAX) BAIL("the temperature limit must be 50 .. 100 C (above 100 C see --accept-high-limit)");
        if (o->limit_c > 100 && !o->accept_high)
            BAIL("a temperature limit over 100 C needs --accept-high-limit: above 100 C the card is near its own throttle and critical "
                 "point, and SRS only stops a step at the value you set");
        if (o->limit_c > mx) {
            if (crit > 0) snprintf(why, sizeof why, "a temperature limit of %d C is too high for this card: its own critical temperature is %d C, so "
                                   "SRS allows at most %d C (the critical point minus %d C)", o->limit_c, crit, mx, GTR_CRIT_MARGIN);
            else snprintf(why, sizeof why, "a temperature limit of %d C is too high for this card: it reports no critical temperature, so SRS "
                          "allows at most 100 C", o->limit_c);
            BAIL(why);
        }
        /* (GPU Burnin watches the memory's own sensor only with its VRAM load: the VRAM speed search) */
        x->mem_limit = x->ax == BS_AX_VRAM ? gtr_mem_limit(g, o->limit_c) : o->limit_c;
    }
    if (!gtune_can_write(x->st, x->idx, why, sizeof why)) BAIL(why);
    if (x->ax == BS_AX_VOLTAGE && (g->od != 1 || g->r_vo[0] == GTN_NONE || g->vo_mv == GTN_NONE)) BAIL("this card's driver shows no voltage offset SRS can change");
    if (x->ax == BS_AX_CLOCK && (g->od != 1 || g->r_sclk[0] == GTN_NONE || g->r_sclk[1] == GTN_NONE || g->sclk_off_mhz == GTN_NONE))
        BAIL("this card's driver shows no core clock offset SRS can change (a card with a highest-clock value instead of an offset is not searched)");
    if (x->ax == BS_AX_POWER) {
        if (g->cap_w == GTN_NONE || g->cap_min_w == GTN_NONE || g->cap_max_w == GTN_NONE || g->cap_default_w == GTN_NONE)
            BAIL("this card's driver does not report its power limit, the limit's range and its factory value, so SRS cannot tell which power "
                 "limits are at or below both and does not search");
        if (g->power_w < 0)
            BAIL("this card reports no power draw, so the work it does per watt cannot be measured");
    }
    if (x->ax == BS_AX_VRAM) {   /* 3.0 phase 9 */
        if (g->od != 1 || g->r_mclk[0] == GTN_NONE || g->r_mclk[1] == GTN_NONE || g->mclk_max_mhz == GTN_NONE || g->mclk_min_mhz == GTN_NONE)
            BAIL("this card's driver shows no highest memory clock SRS can change (with its range and the card's lowest memory clock)");
        if (strcmp(o->backend, "vulkan"))   /* GPU Burnin's VRAM pattern load is built for its Vulkan back end only */
            BAIL("the VRAM pattern load of GPU Burnin runs on the Vulkan back end only (--backend vulkan)");
    }
    /* (the plan while a search runs: that search holds the card's session, and its automatic return is that search's) */
    if (!(o->plan_only && running) && (!strcmp(g->svc_session, "yours") || !strcmp(g->svc_session, "other") || !strcmp(g->svc_session, "returning")))
        BAIL(!strcmp(g->svc_session, "returning") ? "SRS's GPU service is putting this card back after an earlier session; wait for it" :
             "a tuning session holds this card (an SRS window's Try a setting, or another user). Close it first");
    if (x->st->lact.running && !(o->override_lact && g->svc_allow_lact))
        BAIL(o->override_lact ? "LACT is running and the administrator does not allow tests while it runs (allow_lact_override). "
                                "The administrator allows them with Limits and LACT... on the Try a setting page (Allow testing while LACT "
                                "runs), or: pkexec /usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 --i-accept-the-risk"
                              : "LACT is running and controls this card. A search while LACT runs needs --override-lact (test anyway), "
                                "which the administrator must allow (Limits and LACT... on the Try a setting page, or pkexec "
                                "/usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 --i-accept-the-risk)");
    if (!(o->plan_only && running) && strcmp(g->svc_auto_return, "yes") && !(o->override_lact && !strcmp(g->svc_auto_return, "test-anyway"))) {
        snprintf(why, sizeof why, "SRS's GPU service could not put this card back by itself if the search died (%s). A search needs that automatic "
                 "return, so it does not start. Go back to factory settings (or to values inside SRS's limits) first",
                 g->svc_auto_why[0] ? g->svc_auto_why : "no automatic return for this card now");
        BAIL(why);
    }
    card_values(g, x->start_v);
    /* the factory and the highest power limit, for every search (3.0 phase 8 triple check: "back on its start values"
       compares the power limit on every axis, and a start limit above factory may read one percent step lower) */
    x->factory_w = g->cap_default_w;
    x->max_w = g->cap_max_w;
    x->b.origin = BS_NONE;
    if (x->ax == BS_AX_CLOCK) {
        /* the far end is the service's clock ceiling; the suggested cap is where the search pauses and asks. The cap the
           runner uses is never above +500 MHz, whatever the service reports (as the -110 mV rule of the undervolt) */
        x->b.driver_lo = g->r_sclk[0];
        x->b.driver_hi = g->r_sclk[1];
        x->b.floor = g->svc_ceiling_mhz != GTN_NONE ? g->svc_ceiling_mhz : BP_DEFAULT_CEILING_MHZ;
        x->b.suggest_floor = g->svc_suggest_cap_mhz != GTN_NONE ? g->svc_suggest_cap_mhz : BP_SUGGESTED_CAP_MHZ;
        if (x->b.suggest_floor > BP_SUGGESTED_CAP_MHZ) x->b.suggest_floor = BP_SUGGESTED_CAP_MHZ;
        if (x->b.suggest_floor < 0) x->b.suggest_floor = 0;
        x->cap = x->b.suggest_floor;
    } else if (x->ax == BS_AX_POWER) {
        /* never above the limit the card has now, never above its factory limit: the lower of the two is where the table
           begins, and no value above it is planned, sent (set_value) or suggested */
        x->b.driver_lo = g->cap_min_w;
        x->b.driver_hi = g->cap_max_w;
        x->b.floor = g->cap_min_w;
        /* the default last row (3.0 phase 8 triple check): the higher of the card's lowest limit and half of its factory
           limit - a driver that reports 0 W as its lowest is not searched down to a few watts */
        x->b.suggest_floor = bs_eff_floor(g->cap_min_w, g->cap_default_w);
        x->b.origin = g->cap_w < g->cap_default_w ? g->cap_w : g->cap_default_w;
        x->factory_w = g->cap_default_w;
        x->max_w = g->cap_max_w;
        if (g->cap_w > g->cap_default_w)   /* the card is ABOVE factory: what that means, said plainly (plan, start, summary) */
            snprintf(x->above_note, sizeof x->above_note, "The card's limit now (%d W) is above its factory limit (%d W): the table starts at "
                     "%d W and the share of full speed is measured against %d W, not %d W. At the end SRS's GPU service puts %d W back - your "
                     "start value, above factory, not a suggestion (it may read up to one percent step lower).", g->cap_w, g->cap_default_w,
                     x->b.origin, x->b.origin, g->cap_w, g->cap_w);
    } else if (x->ax == BS_AX_VRAM) {
        /* 3.0 phase 9: the highest memory clock, from the value the card has now up to the driver's highest. Never below
           the card's lowest memory clock (OD_MCLK "0:": the driver refuses a highest one below it) */
        x->b.driver_lo = g->r_mclk[0] > g->mclk_min_mhz ? g->r_mclk[0] : g->mclk_min_mhz;
        x->b.driver_hi = g->r_mclk[1];
        x->b.floor = g->r_mclk[1];
        x->b.suggest_floor = g->r_mclk[1];
    } else {
    x->b.driver_lo = g->r_vo[0];
    x->b.driver_hi = g->r_vo[1];
    x->b.floor = g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : BP_DEFAULT_FLOOR_MV;
    /* (3.0, "follow the moved floor") the service's own suggested floor: -110 mV, or the floor the administrator moved
       deeper - never deeper than the floor it reports; without the service's word, -110 mV */
    x->b.suggest_floor = g->svc_suggest_floor_mv != GTN_NONE ? g->svc_suggest_floor_mv : BP_SUGGESTED_FLOOR_MV;
    if (x->b.suggest_floor < x->b.floor) x->b.suggest_floor = x->b.floor;
    if (x->b.suggest_floor < BP_LOWEST_FLOOR_MV) x->b.suggest_floor = BP_LOWEST_FLOOR_MV;
    }
    x->b.now = ax_value(x->ax, g);
    x->mem_c = -1;
    if (x->ax == BS_AX_VRAM) {   /* 3.0 phase 9 triple check: does the card report its memory's own temperature? (the plan says so) */
        gpu_hw *hw = gpu_hw_open(x->pci);
        gpu_sensors sn;
        gpu_hw_read(hw, &sn);
        if (hw && sn.mem_c >= 0) x->mem_c = (int)sn.mem_c;
        gpu_hw_close(hw);
    }
    if (!o->plan_only) {
        struct stat mst;
        char mp[500];
        marker_to_note(x->pci);   /* a marker no search holds (we hold the lock): a step that never finished */
        /* 3.0 phase 8 triple check: a marker that could not be turned into its note stays - and this search does not
           start, so its first marker can never overwrite that step unread */
        if (!lstat(marker_path(x->pci, mp, sizeof mp), &mst)) {
            snprintf(why, sizeof why, "an earlier search's step marker (%s) could not be turned into its note: that step never finished, and "
                     "SRS does not start a search that could overwrite it. Check that the folder can be written", mp);
            BAIL(why);
        }
    }
    x->b.crash = BS_NONE;
    {   /* the note, and a marker left there (we hold the lock, or the plan with no search running): the more careful value */
        int v;
        if (crash_merged(x->pci, o->c.axis, o->plan_only ? !running : 1, &v, when, sizeof when, NULL)) x->b.crash = v;
    }
    if (bs_check(&x->c, &x->b, o->deep_ok, why, sizeof why)) BAIL(why);
    if (x->ax == BS_AX_POWER && x->b.origin != BS_NONE && x->c.start > x->b.origin) {
        /* 3.1.0: the typed start above factory (bs_check allowed it: at most the card's present limit). What it means, said
           plainly (plan, start, summary) */
        x->above_start = 1;
        snprintf(x->above_note, sizeof x->above_note, "You typed %d W to start ABOVE the card's factory power limit (%d W); the card's limit now "
                 "is %d W. The rows above %d W run the card above factory: it draws more power and runs hotter (cables, connectors, power "
                 "supply - your responsibility). The share of full speed is measured against %d W. SRS still suggests only a power limit "
                 "below factory. At the end SRS's GPU service puts %d W back (it may read up to one percent step lower).", x->c.start,
                 x->factory_w, g->cap_w, x->factory_w, x->c.start, g->cap_w);
    }
    {   /* 3.1.0: the card is on a value that crashed it recently - said before the first step (an offset is never put back at
           the end; a memory clock is, as it was) */
        char cw[500];
        int cc = gtr_card_crashed(x->pci, g->vo_mv, g->sclk_off_mhz, g->mclk_max_mhz, cw, sizeof cw);
        if (cc)
            snprintf(x->crash_warn, sizeof x->crash_warn, "CAUTION: the card is on a value that crashed it: %s. Set a safe value first (Try a "
                     "setting, or Go back to factory settings)? %s", cw, cc == 1 ? "At the end SRS will NOT put that value back." :
                     "At the end SRS puts this memory clock back as it was (a search never lowers the memory clock by itself).");
    }
    x->nval = bs_plan(&x->c, x->vals, BS_MAX_STEPS);
    if (x->nval <= 0) BAIL("there is no value to test");
    {   /* the plan as a number (F6): the card, its values now, the values to test and the limits (FNV-1a) */
        unsigned long h = 2166136261ul;
        const char *pc;
        int k2, nums[24];
        for (pc = x->pci; *pc; pc++) h = (h ^ (unsigned char)*pc) * 16777619ul;
        nums[0] = x->ax; nums[1] = x->nval; nums[2] = x->b.now; nums[3] = x->b.origin; nums[4] = x->b.crash; nums[5] = x->b.floor;
        nums[6] = x->b.driver_lo; nums[7] = x->b.driver_hi; nums[8] = x->cap; nums[9] = x->b.suggest_floor;
        for (k2 = 0; k2 < 10; k2++) h = (h ^ (unsigned)nums[k2]) * 16777619ul;
        for (k2 = 0; k2 < GTV_N; k2++) h = (h ^ (unsigned)x->start_v[k2]) * 16777619ul;
        for (k2 = 0; k2 < x->nval; k2++) h = (h ^ (unsigned)x->vals[k2]) * 16777619ul;
        h = (h ^ (unsigned)o->limit_c) * 16777619ul;   /* 3.1: and the temperature limits */
        h = (h ^ (unsigned)x->mem_limit) * 16777619ul;
        h = (h ^ (unsigned)(x->c.pulse_on_s * 1000 + x->c.pulse_off_s)) * 16777619ul;   /* 4.2.1: and the pulsed load */
        if (!h) h = 1;
        if (o->plan_only) {
            if (o->plan_pci) snprintf(o->plan_pci, 16, "%s", x->pci);
            if (o->plan_sig) *o->plan_sig = h;
        } else if (o->bind_sig && h != o->bind_sig)
            BAIL("the card or its values changed since the plan above was shown (another card, or another program changed this one), so "
                 "the search does not start. Nothing was changed. Start it again to see the new plan");
    }
    if (o->plan_only) {
        char v1[16], v2[16];
        printf("%s on %s (PCI %s)\n", x->a->title, x->name, x->pci);
        if (running) printf("  a search is running now (%s, process %d): the card is on that search's values. This plan is for the next search\n", rrun, rpid);
        printf("  values (%d): ", x->nval);
        for (i = 0; i < x->nval; i++) printf("%s%s", i ? ", " : "", sval(v1, sizeof v1, x->vals[i]));
        if (x->ax == BS_AX_VRAM)
            printf(" %s\n  per step: %d s of SRS GPU Burnin's VRAM pattern load (%s; every value read back from video memory is compared), then\n"
                   "  its bandwidth probe (several short checked copies, the median); stop at the first wrong value or when the bandwidth\n"
                   "  stops rising\n", x->a->unit, x->c.seconds, o->backend);
        else
            printf(" %s\n  per step: %d s of SRS GPU Burnin (%s), %s\n", x->a->unit, x->c.seconds, o->backend,
                   x->ax == BS_AX_POWER ? "every row runs (a failure ends the search with no suggestion)" :
                   x->ax == BS_AX_CLOCK ? "stop at the first failure or when the speed drops" : "stop at the first failure");
        if (x->ax == BS_AX_CLOCK) {
            printf("  speed rule: a step more than %d %% slower than the step before (or %d %% slower than the fastest so far) ends the search\n",
                   x->c.drop_pct, 2 * x->c.drop_pct);
            if (x->vals[x->nval - 1] > x->cap)
                printf("  PAUSE at the suggested cap (%+d MHz): the search goes past it only when you then type %d (its last value); it waits\n"
                       "  %d minutes and ends at the cap without it. --yes does not answer this question\n", x->cap, x->vals[x->nval - 1], (x->pause_s + 59) / 60);
            printf("  only the core clock offset is changed: never the power limit, never the voltage\n");
        }
        if (x->ax == BS_AX_POWER && x->above_start)
            printf("  only the power limit is changed, and only DOWN: no value above %d W, the start you typed to confirm it (the\n"
                   "  limit now is %d W, the factory limit %d W); rows above %d W are sent with \"above factory\". Only a value\n"
                   "  below the factory limit is suggested\n", x->c.start, g->cap_w, g->cap_default_w, g->cap_default_w);
        else if (x->ax == BS_AX_POWER)
            printf("  only the power limit is changed, and only DOWN: no value above %d W (the lower of the limit now, %d W, and the factory\n"
                   "  limit, %d W) is tested or suggested\n", x->b.origin, g->cap_w, g->cap_default_w);
        if (x->ax == BS_AX_POWER && x->c.one_row)
            printf("  one power limit only (a Quick tune Test): it is measured, and nothing is suggested\n");
        if (x->ax == BS_AX_VRAM) {
            ras_find(x);
            printf("  bandwidth rule: a step with no wrong values whose bandwidth is not clearly higher than the best step before it\n"
                   "  ends the search (the memory re-sends data that arrived wrong instead of getting faster)\n");
            printf("  only the highest memory clock is changed, within the driver's range (%d .. %d MHz): never the power limit, the\n"
                   "  voltage or the core clock, and not the memory timings. It starts at the value the card has now (%d MHz): SRS cannot\n"
                   "  read the factory memory clock - if another program raised it, go back to factory settings first\n",
                   x->b.driver_lo, x->b.driver_hi, g->mclk_max_mhz);
            /* 3.1.0 (the owner's hands-on test): the start in plain numbers, and the risk of every change of the memory clock */
            printf("  from %d MHz up to %d MHz: only up, never below %d MHz. The first step measures the card as it is (nothing\n"
                   "  written); the first change is one step up, to %d MHz\n", x->c.start, x->vals[x->nval - 1], x->b.now,
                   x->nval > 1 ? x->vals[1] : x->c.start);
            printf("  CAUTION: changing the VRAM speed can freeze the whole PC on some cards, even at a value the memory handles (the\n"
                   "  card retrains its memory while the screen is on) - save your work first\n");
            printf("  memory error counters: %s\n", x->ras ? "read before and after every step (the driver's ras/umc_err_count); a rise ends the search"
                                                            : "this card's driver offers none (most desktop cards have none)");
            printf("  memory temperature: %s\n", x->mem_c >= 0 ? "the card reports one; GPU Burnin stops a step at the temperature limit on it too"
                                                           : "the card reports none, so only the hotspot (or edge) is watched");
            printf("  faster means: more than %.1f %% above the best step before (or a quarter of the memory clock's rise, if more)\n", BS_BW_MIN_GAIN_PCT);
        }
        if (x->above_note[0]) printf("  NOTE: %s\n", x->above_note);
        if (x->crash_warn[0]) printf("  %s\n", x->crash_warn);
        printf("  temperature limit: %s (a temperature stop ends the search without a verdict)\n", temp_limit(g, o->limit_c, why, sizeof why));
        {   /* 3.1: the card's own critical points, where it reports them */
            int crit;
            const char *sn;
            int mx = gtr_limit_max(g, &crit, &sn);
            if (crit > 0 && mx > 100)
                printf("  the card's own critical temperature: %s %d C, so the limit can be set up to %d C (above 100 C with --accept-high-limit)\n",
                       sn, crit, mx);
            else if (crit > 0)
                printf("  the card's own critical temperature: %s %d C, less than %d C above 100 C, so the limit stays at most 100 C\n", sn, crit, GTR_CRIT_MARGIN);
            if (x->ax == BS_AX_VRAM && g->mem_crit_c > 0 && x->mem_limit != o->limit_c) {
                if (x->mem_limit == g->mem_crit_c - GTR_CRIT_MARGIN)
                    printf("  memory temperature limit: %d C - the memory's own critical temperature is %d C, so its limit is %d C below that, lower "
                           "than the %d C set for the %s\n", x->mem_limit, g->mem_crit_c, GTR_CRIT_MARGIN, o->limit_c, sn);
                else
                    printf("  memory temperature limit: %d C - the memory's own critical temperature is %d C, less than %d C above 100 C, so its "
                           "limit stays at 100 C, lower than the %d C set for the %s\n", x->mem_limit, g->mem_crit_c, GTR_CRIT_MARGIN, o->limit_c, sn);
            } else if (x->ax == BS_AX_VRAM && g->mem_crit_c > 0 && o->limit_c > 100)
                printf("  memory temperature limit: %d C (the memory's own critical temperature: %d C)\n", x->mem_limit, g->mem_crit_c);
        }
        if (x->ax == BS_AX_CLOCK) printf("  the highest value SRS's GPU service writes: %+d MHz (its clock ceiling, or the driver's range)\n",
                                         x->b.floor > x->b.driver_hi ? x->b.driver_hi : x->b.floor);
        else if (x->ax == BS_AX_POWER) printf("  the card's lowest power limit: %d W\n", x->b.floor);
        else if (x->ax == BS_AX_VRAM) printf("  the highest value SRS's GPU service writes: %d MHz (the driver's highest memory clock)\n", x->b.driver_hi);
        else
        printf("  the deepest value SRS's GPU service writes: %s %s; suggestions never past %s %s\n",
               sval(v1, sizeof v1, x->b.floor < x->b.driver_lo ? x->b.driver_lo : x->b.floor), x->a->unit, sval(v2, sizeof v2, x->b.suggest_floor), x->a->unit);
        if (x->b.crash != BS_NONE) printf("  a step at %s %s never finished in an earlier search (%s): this one stops %s it\n", sval(v1, sizeof v1, x->b.crash), x->a->unit, when,
                                         x->a->dir < 0 ? "above" : "below");
        if (x->ax == BS_AX_POWER)
            printf("  suggestion: the row that does the most work per watt while keeping %d %% of the speed at %d W - never the first row itself\n",
                   x->c.share_pct, x->vals[0]);
        else if (x->ax == BS_AX_CLOCK)
            printf("  suggestion: the highest value that passed, %d MHz lower; above the suggested cap only when you typed the number at the pause\n", x->c.margin);
        else if (x->ax == BS_AX_VRAM)
            printf("  suggestion: one step (%d MHz) below the step with the best bandwidth - never the start itself\n", x->c.step);
        else
        printf("  suggestion: the deepest value that passed, %d %s back toward factory\n", x->c.margin, x->a->unit);
        if (x->c.final_s) printf("  final check: %d s of load at the suggestion, in %d s load / %d s pause cycles\n", x->c.final_s, x->c.final_on_s, x->c.final_off_s);
        else printf("  final check: none (the result will say \"not checked\")\n");
        if (x->ax == BS_AX_VOLTAGE) {   /* 4.2.1 */
            char lt[400];
            bs_load_text(&x->c, lt, sizeof lt);
            printf("  %s\n", lt);
        }
        printf("  at most %d s of GPU load (%d min); the card ends on the values it has %s\n", x->nval * x->c.seconds + x->c.final_s,
               (x->nval * x->c.seconds + x->c.final_s + 59) / 60, running ? "when that search begins" : "now");
        printf("Nothing was changed.\n");
        free(x->st);
        g_nomkdir = keep_nomkdir;
        return 0;
    }
#undef BAIL
    /* the files of this run. 3.0 triple check: the search starts only when every folder it writes to takes a file (the
       marker's, the records', the result's) and its event log is open - before the session opens, so nothing changed */
#define NOFILES(...) do { snprintf(msg, sizeof msg, __VA_ARGS__); if (x->ev) fclose(x->ev); if (x->txt_fd >= 0) close(x->txt_fd); \
                          lock_text_clear(lockfd); close(lockfd); free(x->st); return refuse(msg); } while (0)
    if (probe_dir(state_dir(d, sizeof d), why, sizeof why)) NOFILES("%s: the marker of each step could not be kept", why);
    gtr_runs_dir(d, sizeof d);
    if (probe_dir(d, why, sizeof why)) NOFILES("%s: the run record and the event log could not be kept", why);
    snprintf(x->evp, sizeof x->evp, "%s/%s.jsonl", d, x->run);
    snprintf(x->logp, sizeof x->logp, "%s/%s.log", d, x->run);
    snprintf(x->recp, sizeof x->recp, "%s/%s.json", d, x->run);
    snprintf(x->pausep, sizeof x->pausep, "%s/%s.pause", d, x->run);
    snprintf(x->ansp, sizeof x->ansp, "%s/%s.answer", d, x->run);
    snprintf(x->decp, sizeof x->decp, "%s/%s.decline", d, x->run);
    /* 3.0 phase 8 triple check: every pause and answer file left in the folder (a search killed while it waited) goes -
       this search holds the lock, so no other search waits; an answer from before the search never counts */
    {
        DIR *dd = opendir(d);
        struct dirent *de;
        while (dd && (de = readdir(dd))) {
            size_t l = strlen(de->d_name);
            char fp[700];
            struct stat fs;
            if (de->d_name[0] == '.' || !(strstr(de->d_name, ".pause") || strstr(de->d_name, ".answer") || strstr(de->d_name, ".decline"))) continue;
            if (!(l > 6 && !strcmp(de->d_name + l - 6, ".pause")) && !(l > 7 && !strcmp(de->d_name + l - 7, ".answer")) &&
                !(l > 8 && !strcmp(de->d_name + l - 8, ".decline")) && !strstr(de->d_name, ".answer.") && !strstr(de->d_name, ".decline."))
                continue;
            snprintf(fp, sizeof fp, "%s/%s", d, de->d_name);
            if (!lstat(fp, &fs) && S_ISREG(fs.st_mode) && fs.st_uid == getuid()) unlink(fp);
        }
        if (dd) closedir(dd);
    }
    unlink(x->pausep);
    unlink(x->ansp);
    unlink(x->decp);
    if (probe_dir(gtr_results_dir(d, sizeof d), why, sizeof why)) NOFILES("%s: a result could not be kept", why);
    snprintf(x->resp, sizeof x->resp, "%s/%s.json", d, x->run);
    {   /* 3.0 Codex review run 3 F23: a run's name is used once. A name used before (--run-id) would mix two searches in one
           event log, and an older checked result (burner-results/RUN.json) would stay beside the new run record, where
           "profile import-result RUN" takes it. Its files are not touched (this search holds the lock: no other one races) */
        struct stat rs;
        const char *const used[] = { x->recp, x->evp, x->logp, x->resp };
        size_t u;
        for (u = 0; u < sizeof used / sizeof used[0]; u++)
            if (!lstat(used[u], &rs)) NOFILES("a search named %s ran already (%s is there): give this one another name (--run-id), nothing was changed", x->run, used[u]);
    }
    {
        int fd = open(x->evp, O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0 && !(x->ev = fdopen(fd, "a"))) close(fd);
        if (!x->ev) NOFILES("the event log %s cannot be opened (%s)", x->evp, strerror(errno));
        x->txt_fd = open(x->logp, O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (x->txt_fd < 0) NOFILES("the log of GPU Burnin's messages %s cannot be opened (%s)", x->logp, strerror(errno));
    }
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_stop;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    x->t0 = mono_s();
    now_iso(started, sizeof started);
    /* the runner's own kernel-log reader (in a test only the made-up log) */
    if (testing() && !getenv("SRS_TEST_KMSG")) snprintf(x->kwhy, sizeof x->kwhy, "test mode without SRS_TEST_KMSG: the kernel log is not read");
    else if (!(x->k = kw_open(x->kwhy, sizeof x->kwhy))) { /* said in the start event and the record */ }
    kw_judged(x);   /* the search's kernel-log cursor, before the session and the first write (F7) */
    svc_poll(x);   /* the reset watch's baseline */
    {
        gtune_svc_count c;
        int wr = gtune_svc_watch(x->st, &c);
        x->svc_listen = !wr && c.listening;
        /* 3.0 triple check: without the service's reset watch, its quiet wait before writes and before the return cannot
           work and one of the two reset detectors is missing: no search, unless the user asks for it by name */
        if (!x->svc_listen && !o->without_watch) {
            kw_close(x->k);
            x->k = NULL;
            emit(x, "search_end", ",\"ending\":\"not-started\",\"failure\":\"\",\"checked\":false,\"text\":%s",
                 jq(q, sizeof q, "SRS's GPU service's reset watch does not listen (or could not be read): the search does not start"));
            NOFILES("%s, so its quiet wait after a GPU reset (before it writes, and before it puts the card back) cannot work, and one of "
                    "the search's two reset detectors is missing. Fix the service first (burner events shows its reset watch). To search "
                    "anyway, less safely, start it with --without-service-watch", wr ? "SRS's GPU service's reset watch could not be read"
                    : "SRS's GPU service's reset watch does not listen to the kernel's device events");
        }
    }
    x->one_gpu = gpu_count() == 1;   /* (3.0 phase 6 review 3) */
    {
        jbuf j;
        FILE *f = jb_open(&j);
        char *vl, oc[40], qt[40];
        if (f) { for (i = 0; i < x->nval; i++) fprintf(f, "%s%d", i ? "," : "", x->vals[i]); }
        vl = jb_close(&j);
        emit(x, "search_start", ",\"kind\":\"%s\",\"card\":\"%s\",\"name\":%s,\"values\":[%s],\"total\":%d,\"seconds\":%d,\"start\":%d,\"stop\":%d,\"step\":%d,"
             "\"margin\":%d,\"final_s\":%d,\"final_load_s\":%d,\"final_pause_s\":%d,\"pulse_on_s\":%d,\"pulse_off_s\":%d%s,\"kernel_watch\":%s,\"service_watch\":%s,\"now\":%d,\"limit_c\":%d,\"mem_limit_c\":%d,\"limit_temperature\":%s", x->a->id, x->pci,
             jq(q, sizeof q, x->name), vl ? vl : "", x->nval, x->c.seconds, x->c.start, x->c.stop, x->c.step, x->c.margin, x->c.final_s,
             x->c.final_on_s, x->c.final_off_s, x->c.pulse_on_s, x->c.pulse_off_s, oi(oc, sizeof oc, "crash", x->b.crash), x->k ? "\"on\"" : "\"off\"", x->svc_listen ? "true" : "false", x->b.now, o->limit_c,
             x->mem_limit, jq(qt, sizeof qt, temp_words(g)));
        free(vl);
    }
    {
        char b1[16], b2[16];
        say(x, "%s on %s (PCI %s): %d values from %s to %s %s, %d s each; temperature limit %s. Run: %s", x->a->title, x->name, x->pci, x->nval,
            sval(b1, sizeof b1, x->vals[0]), sval(b2, sizeof b2, x->vals[x->nval - 1]), x->a->unit, x->c.seconds,
            temp_limit(g, o->limit_c, why, sizeof why), x->run);
    }
    if (!x->svc_listen)   /* only with --without-service-watch */
        say(x, "Warning: SRS's GPU service's reset watch does not listen (--without-service-watch). This is LESS SAFE: the service "
               "cannot wait for quiet after a GPU reset before it writes or puts the card back, and the search sees resets only in the "
               "kernel log%s and through the test's own checks.", x->k ? "" : " - which cannot be read here either");
    if (!x->k) say(x, "The kernel log cannot be read here (%s). GPU resets are seen through SRS's GPU service's reset watch%s and the test's own checks.",
                   x->kwhy, x->svc_listen ? "" : " (which does not listen either!)");
    if (x->above_note[0]) say(x, "Note: %s", x->above_note);   /* (3.0 phase 8 triple check: a start limit above factory) */
    if (x->crash_warn[0]) say(x, "%s", x->crash_warn);   /* (3.1.0) */
    if (x->ax == BS_AX_VRAM) {   /* 3.0 phase 9: what the search changes, where it starts, and the third signal */
        long long rs = 0;
        int rok;
        ras_find(x);
        rok = ras_read(x, &rs);
        bs_ras_start(&x->rast, rok, rs);   /* (triple check: the baseline for the whole search) */
        say(x, "Only the highest memory clock is changed (never the power limit, the voltage or the core clock; not the memory timings). It "
               "starts at the value the card has now, %d MHz: SRS cannot read the factory memory clock. Memory error counters: %s. Memory "
               "temperature: %s.", x->b.now, x->ras ? "read before and after every step (a rise ends the search)" : "this card's driver offers none",
            x->mem_c >= 0 ? "the card reports one, and GPU Burnin stops a step at the temperature limit on it too" :
                            "the card reports none, so only the hotspot (or edge) is watched");
    }
    /* the session: SRS's GPU service notes the start values and returns to them if this runner dies */
    /* 3.1.0: Find best VRAM speed's session is "memory clock up only" - srs-burnerd itself refuses any highest memory clock
       below the session's start (and going back to factory settings) for its whole life: the second line behind set_value */
    if ((rc = gtune_session_begin_up(x->st, x->idx, &x->S, o->override_lact, 0, x->ax == BS_AX_VRAM))) {
        snprintf(why, sizeof why, "SRS's GPU service did not open a tuning session: %s%s%s", x->S.msg, x->S.code[0] ? " (" : "", x->S.code);
        if (x->S.code[0]) strncat(why, ")", sizeof why - strlen(why) - 1);
        if (x->ax == BS_AX_VRAM && strstr(x->S.msg, "memory_clock_up_only"))   /* 3.1.0: an older service still runs after the upgrade */
            strncat(why, ". The GPU service that runs now is older than this SRS (it does not know the VRAM search's \"memory clock up only\" "
                    "session yet): restart it once - sudo systemctl restart srs-burnerd.service - or restart the PC", sizeof why - strlen(why) - 1);
        emit(x, "search_end", ",\"ending\":\"not-started\",\"failure\":\"\",\"checked\":false,\"text\":%s", jq(q, sizeof q, why));
        kw_close(x->k);
        NOFILES("%s", why);
    }
    if (!x->S.kept) {   /* 3.0 triple check: a restart of the service would forget the session, and nothing would put the card back */
        snprintf(why, sizeof why, "SRS's GPU service could not note the search's tuning session in its state folder (a full or read-only disk?): if "
                 "the service restarted during the search, it would forget the session, and nothing would put the card back");
        gtune_session_end(x->st, &x->S, 0);   /* nothing was changed: the session simply ends */
        emit(x, "search_end", ",\"ending\":\"not-started\",\"failure\":\"\",\"checked\":false,\"text\":%s", jq(q, sizeof q, why));
        kw_close(x->k);
        NOFILES("%s", why);
    }
#undef NOFILES
    x->last_hb = mono_s();
    record_unfinished(x, started, 0, BS_NONE);
    /* ---- the steps */
    for (i = 0; i < x->nval && !g_stop && !x->sess_lost && !x->svc_gone && !x->io_failed; i++) {
        st_rec *s = &x->rec[x->nrec];
        int v = x->vals[i], sr, cs;
        if (testing() && getenv("SRS_TEST_GONE_BEFORE") && atoi(getenv("SRS_TEST_GONE_BEFORE")) == v) g_test_gone = 1;
        if (testing() && getenv("SRS_TEST_CARD_UNREADABLE") && atoi(getenv("SRS_TEST_CARD_UNREADABLE")) == v) g_test_unread = 1;
        if ((cs = card_state(x->pci)) < 0) {   /* SRS cannot tell whether the card is there (3.0 triple check): no verdict */
            ending = "no-verdict"; failure = "card-unreadable";
            say(x, "  SRS could not read the card's folder under /sys before the step at %s, so it cannot tell whether the card is "
                   "still there: the search ends without a verdict", vu(x, v));
            break;
        }
        if (!cs) {   /* gone before the step: the last step's doing (test switch SRS_TEST_GONE_BEFORE=V: as if
                        the card were gone from the step at V on) */
            if (i) mark(x, x->vals[i - 1]);   /* the card was last set to that value and is not confirmed off it (review 3) */
            ending = "failure"; failure = "card-gone";
            first_fail = i ? x->vals[i - 1] : v;
            if (i && have_good && last_good == x->vals[i - 1]) { have_good = i >= 2; last_good = i >= 2 ? x->vals[i - 2] : BS_NONE; vram_best_back(x, last_good); }
            break;
        }
        /* 3.0 phase 8: the pause before the first value above the suggested cap. Nothing above it is sent before the
           user typed the search's last value NOW (set_value refuses it otherwise, and so does the service) */
        if (x->a->pause && x->cap != BS_NONE && v > x->cap && !x->past_ok) {
            bs_step_out po;
            int held = x->cur, pr = cap_pause(x, v, held, &po);
            if (pr == -1) {   /* a finding of the watches while the card waited on held: judged as a step's */
                memset(s, 0, sizeof *s);
                s->value = held != BS_NONE ? held : x->b.now;
                s->verdict = po.verdict;
                snprintf(s->failure, sizeof s->failure, "%s", po.failure);
                snprintf(s->detail, sizeof s->detail, "while the search waited at the suggested cap: %s", po.detail);
                s->gflops = s->watts = -1; s->errors = -1; s->hot_c = s->power_w = s->clock_mhz = BS_NONE;
                x->nrec++;
                emit(x, "step_result", ",\"value\":%d,\"index\":%d,\"total\":%d,\"verdict\":\"%s\",\"failure\":\"%s\",\"detail\":%s", s->value, i, x->nval,
                     po.verdict == BSV_FAIL ? "fail" : "none", s->failure, jq(q, sizeof q, s->detail));
                say(x, "  %s: %s - %s", po.verdict == BSV_FAIL ? "FAILED" : "no verdict", bs_failure_words(s->failure), s->detail);
                if (po.verdict == BSV_FAIL) {
                    ending = "failure"; failure = s->failure;
                    /* the value the card waited on is not a good one any more (as a card gone before a step) */
                    if (held != BS_NONE) { first_fail = held; if (have_good && last_good == held) { have_good = i >= 2; last_good = i >= 2 ? x->vals[i - 2] : BS_NONE; vram_best_back(x, last_good); } }
                } else { ending = "no-verdict"; failure = s->failure; }
                break;
            }
            if (pr == GTR_ANS_NO) { ending = "cap"; failure = ""; break; }
            if (pr != GTR_ANS_YES) break;   /* Stop, the session or the service gone: the endings below say which */
        }
        if (mark(x, v)) break;   /* no marker on disk: v is not set (said; the search ends without a verdict) */
        sr = set_value(x, v, code, sizeof code, msg, sizeof msg, 30);
        if (sr) {
            int stopped = !strcmp(code, "stopped"), ended = !strcmp(code, "session-ended") || x->sess_lost;
            memset(s, 0, sizeof *s);
            s->value = v;
            s->verdict = sr == 1 ? BSV_LIMIT : BSV_NOVERDICT;
            snprintf(s->failure, sizeof s->failure, "%s", sr == 1 ? "refused" : stopped ? "stopped" : ended && sr == -1 ? "session-ended" : "apply-failed");
            snprintf(s->detail, sizeof s->detail, "%s: %s", code, msg);
            s->gflops = -1; s->errors = -1; s->hot_c = s->power_w = s->clock_mhz = BS_NONE;
            x->nrec++;
            if (sr != -2) unmark(x);   /* refused before any write: the card did not take v */
            else say(x, "  The marker for %s stays: %s, so the card may not be on the value before (it is removed once the card is "
                        "confirmed back on its start values)", vu(x, v), !strcmp(code, "timeout") ? "SRS's GPU service did not answer" :
                     "SRS's GPU service had begun to write");
            emit(x, "step_result", ",\"value\":%d,\"index\":%d,\"total\":%d,\"verdict\":\"%s\",\"failure\":\"%s\",\"detail\":%s", v, i + 1, x->nval,
                 sr == 1 ? "limit" : "none", s->failure, jq(q, sizeof q, s->detail));
            say(x, "  %s: %s - %s", vu(x, v), sr == 1 ? "refused by SRS's GPU service (a limit, not a failure)" :
                stopped ? "stopped before it was set (no verdict)" : !strcmp(s->failure, "session-ended") ? "not sent: the search's tuning session has ended (no verdict)" :
                "could not be set (no verdict)", s->detail);
            ending = sr == 1 ? "limit" : "no-verdict";
            failure = s->failure;
            break;
        }
        run_step(x, v, x->c.seconds, i + 1, x->nval, 0, s);
        x->nrec++;
        if (s->verdict == BSV_PASS && x->ax == BS_AX_VOLTAGE) vf_check(x, v, i);   /* 4.2.1: informational, never the verdict */
        if (s->verdict == BSV_PASS) { unmark(x); have_good = 1; last_good = v; record_unfinished(x, started, have_good, last_good); continue; }
        /* not passed: the card is still on v, so the marker stays until the card is confirmed off it (the step back, or
           the session's return) - a lock-up in the wait after the failure is remembered too */
        record_unfinished(x, started, have_good, last_good);
        if (s->verdict == BSV_FAIL) { ending = "failure"; failure = s->failure; first_fail = v; break; }
        ending = "no-verdict";
        failure = s->failure;
        break;
    }
    if (g_stop && !strcmp(ending, "completed")) { ending = "no-verdict"; failure = "stopped"; }
    if (x->io_failed && strcmp(ending, "failure")) { ending = "no-verdict"; failure = "files-unwritable"; }
    if (x->sess_lost && strcmp(ending, "failure")) { ending = "no-verdict"; failure = "session-ended"; }
    if (x->svc_gone && strcmp(ending, "failure")) { ending = "no-verdict"; failure = "service-gone"; }
    if (g_stop) say(x, "Stopped. SRS's GPU service puts the start values back now (if it saw a GPU reset a moment ago, it waits for quiet first).");
    /* ---- after a failure: quiet, then back to the last good value (not after Stop: the session's return below puts the
       start values back, and SRS's GPU service writes nothing during its own quiet wait after a reset) */
    if (!strcmp(ending, "failure") && !g_stop && !x->svc_gone &&
        !quiet_wait(x, "after a failure nothing is written until the reset watches have been quiet", x->quiet_max_s) && !g_stop && !x->svc_gone) {
        /* 3.0 Codex review run 3 F2: still not quiet after the longest wait - SRS writes nothing more (no step back, no final
           check); the session's return puts the start values back (SRS's GPU service waits for its own quiet first) */
        x->not_quiet = 1;
        emit(x, "note", ",\"text\":%s", jq(q, sizeof q, "the reset watches were not quiet after the failure: no step back and no final check"));
        say(x, "The reset watches were still not quiet %d s after the failure (a GPU reset or ring timeout came again and again), so SRS writes "
               "nothing more: no step back and no final check. The session's return puts the start values back.", x->quiet_max_s);
    }
    if (x->other_changed && x->S.open && !x->sess_lost && !x->svc_gone && !g_stop && x->cur != BS_NONE && have_good && x->cur != last_good) {
        /* RTM review L85: another program changed or staged one of the card's other values; a step back is a commit, and every
           commit sends the whole table - that value too. So no step back: the session's return below writes every start value */
        emit(x, "step_back", ",\"value\":%d,\"ok\":false,\"skipped\":true,\"detail\":%s", last_good,
             jq(q, sizeof q, "another program changed or staged another of the card's values; a step back would commit it too"));
        say(x, "No step back to %s: another program changed or staged another of the card's values, and a step back would commit it too. "
               "The session's return puts every start value back at the end", vu(x, last_good));
    } else if (x->S.open && !x->not_quiet && !x->sess_lost && !x->svc_gone && !g_stop && x->cur != BS_NONE && have_good && x->cur != last_good && card_present(x)) {
        int sr = set_value(x, last_good, code, sizeof code, msg, sizeof msg, 120);
        if (!sr) unmark(x);   /* confirmed off the failing value: on one that passed */
        emit(x, "step_back", ",\"value\":%d,\"ok\":%s,\"detail\":%s", last_good, sr ? "false" : "true", jq(q, sizeof q, sr ? msg : ""));
        if (sr) say(x, "Could not step back to %s (%s); the session's return puts the start values back at the end", vu(x, last_good), msg);
        else say(x, "Stepped back to %s, the last value that passed", vu(x, last_good));
    }
    /* ---- the suggestion and its final check */
    if (x->io_failed) snprintf(why, sizeof why, "%s, so the search suggests nothing", x->io_why);   /* (3.0 triple check) */
    else if (x->a->judge == BSJ_TABLE) {
        /* "Find best efficiency": a table, not a failure search. Only a table whose rows all ran gives a suggestion -
           the row with the most work per watt that keeps the asked share of the first row's speed. A failure in a row
           is not the power limit's doing (lowering it does not make a card unstable): nothing is suggested then */
        /* (3.0 phase 8 triple check: only a WHOLE table - ending "completed"; a search that ended at a limit of SRS's GPU
           service did not run every row, and suggests nothing) */
        if (!strcmp(ending, "completed")) {
            static bs_row rows[BS_MAX_STEPS];
            int nr = 0, k, idx = -1;
            /* (3.1.0: a table that starts above factory keeps its first row as the reference - the speed and the work per
               watt are measured against it - but only rows below the factory limit can be suggested: SRS never suggests
               more power than factory) */
            for (k = 0; k < x->nrec && nr < BS_MAX_STEPS; k++)
                if (!x->rec[k].final && x->rec[k].verdict == BSV_PASS && (!nr || x->rec[k].value < x->b.origin)) {
                    rows[nr].value = x->rec[k].value; rows[nr].gflops = x->rec[k].gflops; rows[nr].watts = x->rec[k].watts; nr++;
                }
            have_sug = bs_table_suggest(rows, nr, x->c.share_pct, &idx, why, sizeof why);
            if (x->c.one_row) {   /* (3.1.0: a Quick tune Test of one power limit: a measurement, never a suggestion) */
                have_sug = 0;
                snprintf(why, sizeof why, "a Test of one power limit: it was measured, and a Test suggests nothing");
            } else if (!have_sug && x->above_start) {
                size_t l = strlen(why);
                snprintf(why + l, sizeof why - l, " (only rows below the factory limit, %d W, can be suggested; the rows above it are in the table)", x->factory_w);
            }
            if (have_sug && (rows[idx].value >= x->b.origin || rows[idx].value >= x->b.now)) { have_sug = 0; snprintf(why, sizeof why, "the best row is not below the card's power limit"); }
            if (have_sug) {
                sug = rows[idx].value;
                snprintf(x->eff_note, sizeof x->eff_note, "%.3f GFLOPS per watt at %d W (%.1f GFLOPS, %.0f W drawn) against %.3f at %d W (%.1f GFLOPS, %.0f W "
                         "drawn): %.0f %% of the speed", rows[idx].gflops / rows[idx].watts, sug, rows[idx].gflops, rows[idx].watts,
                         rows[0].gflops / rows[0].watts, rows[0].value, rows[0].gflops, rows[0].watts, 100.0 * rows[idx].gflops / rows[0].gflops);
            }
        } else if (!strcmp(ending, "limit"))
            snprintf(why, sizeof why, "SRS's GPU service refused a row (a limit), so not every row ran, and a table that is not whole gives no suggestion");
        else if (!strcmp(ending, "failure"))
            snprintf(why, sizeof why, "a row failed (%s). Lowering the power limit does not make a card unstable, so the card is not stable as it "
                     "is set now (its voltage offset or clock offset?); the search suggests nothing", bs_failure_words(failure));
        else snprintf(why, sizeof why, "the search %s, and a table that is not whole gives no suggestion",
                      !strcmp(failure, "stopped") ? "was stopped before it finished" : "ended without a verdict");
    }
    else if (!strcmp(ending, "failure") || !strcmp(ending, "limit") || !strcmp(ending, "completed") || !strcmp(ending, "cap"))
        have_sug = bs_suggest(&x->c, &x->b, have_good, last_good, &sug, why, sizeof why);
    else {
        /* 7.s (d): after Stop or the temperature limit, a partial suggestion from the values that passed - labelled
           partial and not checked; never after the other endings without a verdict */
        if (have_good && (!strcmp(failure, "stopped") || !strcmp(failure, "temperature-limit"))) {
            char w2[300];
            have_part = bs_suggest(&x->c, &x->b, 1, last_good, &part, w2, sizeof w2);
        }
        if (!strcmp(failure, "stopped"))
            snprintf(why, sizeof why, "the search was stopped before it finished, so it has no full suggestion");
        else if (have_part)
            snprintf(why, sizeof why, "the search ended without a verdict (%s), so it has no full suggestion", bs_failure_words(failure));
        else snprintf(why, sizeof why, "the search ended without a verdict (%s), so it suggests nothing", bs_failure_words(failure));
    }
    if (have_sug && x->not_quiet) {
        /* 3.0 RTM final fixes (Codex run 3 F2, the assistant's call queued for the owner): resets or ring timeouts again and
           again for 5 minutes after the failure WITHDRAW the suggestion (as a reset SRS cannot rule out in the final check
           does, design 7.r): no result record, exit 1 - also when no final check was asked for */
        have_sug = 0;
        snprintf(final_result, sizeof final_result, "not run (the reset watches were not quiet after the failure) - the suggestion is withdrawn");
        snprintf(why, sizeof why, "the reset watches were still not quiet %d s after the failure (a GPU reset or ring timeout came again and again), so SRS "
                 "cannot tell whether %s is stable and the search suggests nothing", x->quiet_max_s, vu(x, sug));
        say(x, "The suggestion %s is withdrawn: the reset watches were still not quiet %d s after the failure, so SRS cannot tell whether it is stable.",
            vu(x, sug), x->quiet_max_s);
    } else if (have_sug && x->c.final_s > 0 && !g_stop && !x->sess_lost && !x->svc_gone && !x->other_changed && x->S.open && card_present(x)) {
        int done = 0, cyc = 0, total = (x->c.final_s + x->c.final_on_s - 1) / x->c.final_on_s, fresh = x->mark_v == BS_NONE, sr;
        snprintf(final_result, sizeof final_result, "not finished");
        x->fc_total = total;
        if (mark(x, sug)) snprintf(final_result, sizeof final_result, "not run (the step marker could not be written)");
        else if ((sr = set_value(x, sug, code, sizeof code, msg, sizeof msg, 120))) {
            snprintf(final_result, sizeof final_result, "could not set the suggestion (%s)", code);
            if (fresh && sr != -2) unmark(x);
        } else {
            const st_rec *lf;
            remark(x, sug);   /* the card is confirmed on the suggestion: off a failing value whose step back did not work */
            while (done < x->c.final_s && !g_stop && !x->sess_lost && !x->svc_gone && !x->io_failed && x->nrec < (int)(sizeof x->rec / sizeof x->rec[0]) - 2) {
                st_rec *s = &x->rec[x->nrec];
                int on = x->c.final_s - done < x->c.final_on_s ? x->c.final_s - done : x->c.final_on_s;
                run_step(x, sug, on, ++cyc, total, 1, s);
                x->nrec++;
                if (s->verdict != BSV_PASS) break;
                x->fc_pass++;
                done += on;
                if (done < x->c.final_s && x->c.final_off_s > 0) {   /* the pause: the clocks change, a known moment for hangs */
                    bs_step_out out;
                    idle_watch(x, x->c.final_off_s, NULL, &out);   /* (judged as a step: 3.0 phase 6 review 3) */
                    {
                        if (out.verdict != BSV_PASS) {
                            s = &x->rec[x->nrec++];
                            memset(s, 0, sizeof *s);
                            s->value = sug; s->final = 1; s->verdict = out.verdict;
                            snprintf(s->failure, sizeof s->failure, "%s", out.failure);
                            snprintf(s->detail, sizeof s->detail, "during the pause between two loads of the final check: %s", out.detail);
                            if (x->svc_pinned_by_one && !strcmp(s->failure, "service-reset")) {
                                size_t l = strlen(s->detail);
                                snprintf(s->detail + l, sizeof s->detail - l, " (SRS could not tell which card it was about, and this PC has only this graphics card)");
                            }
                            s->gflops = -1; s->errors = -1; s->hot_c = s->power_w = s->clock_mhz = BS_NONE;
                            emit(x, "final_result", ",\"value\":%d,\"verdict\":\"%s\",\"failure\":\"%s\",\"detail\":%s", sug,
                                 out.verdict == BSV_FAIL ? "fail" : "none", s->failure, jq(q, sizeof q, s->detail));
                            break;
                        }
                    }
                }
            }
            lf = x->nrec && x->rec[x->nrec - 1].final ? &x->rec[x->nrec - 1] : NULL;
            if (done >= x->c.final_s) { unmark(x); checked = 1; snprintf(final_result, sizeof final_result, "passed (%d s of load in %d cycles)", done, cyc); }
            else if (lf && lf->verdict == BSV_FAIL) {
                snprintf(final_result, sizeof final_result, "FAILED after %d s: %s", done, bs_failure_words(lf->failure));
                have_sug = 0;   /* the suggestion itself failed: it is withdrawn */
                snprintf(why, sizeof why, "the final check of %s failed (%s), so the search suggests nothing", vu(x, sug), bs_failure_words(lf->failure));
                quiet_wait(x, "after a failure nothing is written until the reset watches have been quiet", x->quiet_max_s);   /* (nothing is written after it) */
            } else if (lf && (!strcmp(lf->failure, "unknown-card-reset") || !strcmp(lf->failure, "service-restarted"))) {
                /* the owner's decision (design 7.r, 2026-11-25): a reset SRS cannot rule out as this card's, or a restart of
                   the service that may have hidden one, during the final check WITHDRAWS the suggestion */
                int reset = !strcmp(lf->failure, "unknown-card-reset");
                snprintf(final_result, sizeof final_result, "ended without a verdict after %d s: %s - the suggestion is withdrawn", done, bs_failure_words(lf->failure));
                have_sug = 0;
                snprintf(why, sizeof why, "the final check of %s ended without a verdict (%s): %s, so the search suggests nothing", vu(x, sug),
                         bs_failure_words(lf->failure), reset ? "SRS cannot rule out that the reset was this card's" :
                         "SRS's GPU service restarted, so a reset of this card could have been missed");
                say(x, "The final check of %s ended without a verdict (%s). The suggestion is withdrawn: %s.", vu(x, sug),
                    bs_failure_words(lf->failure), reset ? "SRS cannot rule out that the reset was this card's" :
                    "SRS's GPU service restarted, so a reset of this card could have been missed");
                if (reset) quiet_wait(x, "after a GPU reset nothing is written until the reset watches have been quiet", x->quiet_max_s);
            } else {
                /* (3.1.0 review of 0031b1d: ended between two loads - Stop in the pause - the last load PASSED, so its
                   word was "passed"; the reason is why the loop ended) */
                const char *fw = lf && lf->verdict != BSV_PASS ? lf->failure : g_stop ? "stopped" : x->svc_gone ? "service-gone" :
                                 x->sess_lost ? "session-ended" : x->io_failed ? "files-unwritable" : "stopped";
                if (lf && lf->verdict == BSV_PASS) unmark(x);   /* stopped between two loads */
                snprintf(final_result, sizeof final_result, "not finished after %d s: %d of %d loads passed (%s)", done, x->fc_pass, x->fc_total,
                         bs_failure_words(fw));
            }
        }
    } else if (have_sug && x->c.final_s <= 0) snprintf(final_result, sizeof final_result, "none (not asked for)");
    else if (have_sug && g_stop) snprintf(final_result, sizeof final_result, "not run (stopped before it began)");
    /* 3.0 triple check: a file that could not be written (the marker, the event log, the run record) ends the search
       without a verdict, and nothing is suggested - not even a partial suggestion */
    if (x->io_failed && (have_sug || have_part)) {
        have_sug = have_part = checked = 0;
        snprintf(why, sizeof why, "%s, so the search suggests nothing", x->io_why);
        if (strcmp(ending, "failure")) { ending = "no-verdict"; failure = "files-unwritable"; }
    }
    /* 7.s (d), also after the steps (3.0 phase 6 review 3): a search that was stopped (or reached the temperature limit)
       before the final check it was asked for passed gives only a PARTIAL suggestion - labelled, not checked, no result
       record, exit 1 - whether Stop came in the quiet wait after a failure, the step back or the final check itself */
    if (have_sug && !checked && x->c.final_s > 0) {
        const st_rec *lf = x->nrec && x->rec[x->nrec - 1].final ? &x->rec[x->nrec - 1] : NULL;
        int temp = lf && !strcmp(lf->failure, "temperature-limit"), stop = g_stop || (lf && !strcmp(lf->failure, "stopped"));
        /* 3.0 triple check (the safer choice): the session lost (or the service gone) before the final check that was
           asked for passed gives no more than Stop does - a partial suggestion at most (none when the service is gone) */
        if (stop || temp || x->sess_lost || x->svc_gone) {
            have_part = 1;
            part = sug;
            have_sug = 0;
            char fp[80] = "";   /* 3.1.0 (owner: stopped twice after passing loads, thinking it ran forever): how far it got */
            if (x->fc_total > 0) snprintf(fp, sizeof fp, " (%d of its %d loads passed)", x->fc_pass, x->fc_total);
            snprintf(why, sizeof why, "the search %s before the final check of %s passed%s, so it suggests nothing",
                     temp ? "reached the temperature limit" : stop ? "was stopped" : x->svc_gone ? "lost SRS's GPU service" :
                     "lost its tuning session", vu(x, sug), fp);
            /* the steps' own ending stays when they found a failure; otherwise the search ended without a verdict. Why
               the final check ended is said by itself either way (search_end final_check_end, the run record) */
            x->fc_end = temp ? "temperature-limit" : stop ? "stopped" : x->svc_gone ? "service-gone" : "session-ended";
            if (strcmp(ending, "failure")) { ending = "no-verdict"; failure = x->fc_end; }
        }
    }
    /* ---- the end: the session's start values back. A service found gone gets one last try (3.0 phase 6 review 3): when
       it runs again (restarted, or started by its socket), it can still put the card back */
    if (x->svc_gone && x->S.open && !x->sess_lost) { svc_last_try = 1; x->svc_gone = 0; }
    /* 3.1.0 (the owner's hands-on test, 2026-12-01): never put back start values that crashed the card - in this run or
       in a recent one (gtr_value_crashed). Then, in this order: this search's suggestion that passed its final check, the
       last value SRS checked on this card, or factory settings - sent in the search's own session, which then ends
       keeping them, and said plainly */
    if (x->S.open && !x->sess_lost && !x->svc_gone && safe_return(x, have_sug && checked ? sug : BS_NONE)) {
        int er = gtune_session_end(x->st, &x->S, 0);
        end_ok = !er && x->safe_ok;
        emit(x, "session_end", ",\"ok\":%s,\"pending\":false,\"safe_return\":true,\"text\":%s", end_ok ? "true" : "false", jq(q, sizeof q, x->safe_text));
        say(x, "%s", x->safe_text);
        if (er && strcmp(x->S.code, "no-session")) say(x, "SRS's GPU service did not end the session cleanly (%s: %s)", x->S.code, x->S.msg);
    } else if (x->S.open && !x->sess_lost && !x->svc_gone) {
        int er, oc = 1;
        if (x->safe_text[0]) say(x, "%s", x->safe_text);   /* (3.1.0: nothing safer was taken - said loudly) */
        er = gtune_session_end(x->st, &x->S, 1);
        char om[1600] = "";
        if (er && !strcmp(x->S.code, "no-service")) x->svc_gone = 1;   /* nobody there to put the card back: said below */
        if (!er && x->S.pending) {   /* a reset a moment ago, or the service has just started: it returns by itself after its quiet wait */
            say(x, "SRS's GPU service puts the start values back by itself after its quiet wait (about %d s); waiting for it",
                x->S.pending_s > 0 ? x->S.pending_s : BS_QUIET_S);
            oc = gtune_session_outcome(x->st, x->pci, x->S.sid, (x->S.pending_s > 0 ? x->S.pending_s : BS_QUIET_S) + 60, om, sizeof om);
        }
        end_ok = !er && oc == 1;
        emit(x, "session_end", ",\"ok\":%s,\"pending\":%s,\"text\":%s", end_ok ? "true" : "false", x->S.pending ? "true" : "false",
             jq(q, sizeof q, er ? x->S.msg : om));
        if (x->svc_gone) { /* said below */ }
        else if (svc_last_try) say(x, "SRS's GPU service answers again: it %s", end_ok ? "put the start values back" : er ? "did not confirm the return to the start values" :
                                   oc == 0 ? "could NOT put the start values back - check the card (burner status)" : "has not finished putting the start values back yet");
        /* Fable release check L1: an error answer is told apart from no answer, as cli.c until_end does. After the
           service's own attempt failed (its text says "were NOT put back"; finish() in burnerd_session.c has dropped the
           session) nothing tries again; "puts them back by itself" is said only when that can still be true */
        else if (er && (strstr(x->S.msg, "were NOT put back") || !strcmp(x->S.code, "return-failed") || !strcmp(x->S.code, "no-card") ||
                        !strcmp(x->S.code, "wrong-card") || !strcmp(x->S.code, "foreign-value") || !strcmp(x->S.code, "lact-running")))
            say(x, "SRS's GPU service could NOT put the start values back (%s): %s. It does not try again, and nothing else will put them "
                   "back by itself: check the card (burner status) and put them back yourself (Try a setting, Go back to how it was..., or "
                   "sysreport-search burner restore start)", x->S.code[0] ? x->S.code : "no code", x->S.msg);
        else if (er && (!strcmp(x->S.code, "no-session") || !strcmp(x->S.code, "session-returning")))
            say(x, "SRS's GPU service had already ended the search's tuning session itself (%s); burner status shows whether the start "
                   "values were put back", x->S.msg);
        else if (er && !strcmp(x->S.code, "timeout"))
            say(x, "SRS's GPU service did not answer in time when asked to put the start values back (%s). If it got the request, it is putting "
                   "them back now; if not, it puts them back by itself once this search has ended (about 20 s, then its quiet wait). "
                   "Check the card (burner status)", x->S.msg);
        else if (er) say(x, "SRS's GPU service did not accept the request to put the start values back (%s: %s). If it still holds the search's session, it "
                            "puts them back by itself once this search has ended (about 20 s, then its quiet wait); if not, nothing will. "
                            "Check the card (burner status)", x->S.code[0] ? x->S.code : "no code", x->S.msg);
        else if (oc == 0) say(x, "SRS's GPU service could NOT put the start values back: %s. Check the card (burner status)", om);
        else if (oc < 0) say(x, "%s; burner status shows the outcome", om);
    } else if (x->sess_lost && !x->svc_gone) {   /* the service ended the session itself: it returns by itself; its outcome is waited for */
        char om[1600] = "";
        int oc = gtune_session_outcome(x->st, x->pci, x->S.sid, BS_QUIET_S + 60, om, sizeof om);
        end_ok = oc == 1;
        emit(x, "session_end", ",\"ok\":%s,\"pending\":true,\"text\":%s", end_ok ? "true" : "false", jq(q, sizeof q, om));
        /* 3.0 triple check: from the moment the session was lost, the search sent no change (every change names the
           session, and the service refuses one for a session that has ended); what put the card back is the service's
           own return - said plainly when it is not confirmed */
        say(x, "SRS's GPU service ended the search's tuning session (%s); the search sent no change after that.", x->S.msg[0] ? x->S.msg : "it gave the session up");
        if (oc == 0) say(x, "SRS's GPU service could NOT put the start values back: %s. Nothing else will put them back: check the card (burner status)", om);
        else if (oc < 0) say(x, "%s. If the card is not on its start values now, nothing will put it back by itself: check it (burner status)", om);
    }
    if (x->svc_gone) {   /* (also when it was learned only after the steps: in the wait, the step back or the session's end) */
        if (!strcmp(ending, "no-verdict")) failure = "service-gone";
        have_part = 0;   /* 7.s (d): no partial suggestion when nothing can put the card back */
        emit(x, "session_end", ",\"ok\":false,\"pending\":false,\"service_gone\":true,\"text\":%s",
             jq(q, sizeof q, "SRS's GPU service is not running: nothing can put the card back until it runs again"));
        say(x, "SRS's GPU service stopped running during the search. NOTHING can put the card back until it runs again: the card stays on "
               "the values it has now. Start the service again, then put the card back (Try a setting, Go back to how it was..., or "
               "sysreport-search burner restore start). Or restart the PC: the card then starts on its factory values (or LACT's, if LACT "
               "applies its own at start-up).");
    }
    {   /* what the card reads now, and whether the service still holds a session for it (it is still putting it back) */
        gtune_status *now = calloc(1, sizeof *now);
        int j2;
        for (j2 = 0; j2 < GTV_N; j2++) end_v[j2] = GTN_NONE;
        if (now) {
            gtune_read(now, 0);
            if ((j2 = gtune_find_pci(now, x->pci)) >= 0) {
                card_values(&now->gpu[j2], end_v);
                snprintf(end_sess, sizeof end_sess, "%s", now->gpu[j2].svc_session);
            }
            free(now);
        }
    }
    /* the card's session at the end, in three words: held (this search's: returning, or still open - "yours"), none (no
       session, or another user's), unknown (the card or the service could not be read) */
    sess_word = !strcmp(end_sess, "returning") || !strcmp(end_sess, "yours") ? "held" : !strcmp(end_sess, "none") || !strcmp(end_sess, "other") ? "none" : "unknown";
    /* is the card back on its start values? The session's return said so, and the card reads them. 3.0 phase 8 triple
       check: each value is compared when it was readable at the start (a card without a voltage-offset line could never
       be confirmed back before), and the search's OWN value must be readable and back. The power limit: a start limit
       above factory reads up to one percent step lower once written again (burner_plan.c bp_power_ok) - that counts as
       back; only the efficiency search writes it */
    {   /* (3.1.0: after a safe return - the start values had crashed the card - the values SRS put back instead) */
        const int *tv = x->safe_done ? x->safe_v : x->start_v;
        int k, ok = end_ok, own = ax_gtv(x->ax);
        for (k = 0; k < GTV_N && ok; k++) {
            if (k == own && !x->safe_factory && (tv[k] == GTN_NONE || end_v[k] == GTN_NONE)) ok = 0;
            else if (tv[k] == GTN_NONE) continue;
            else if (k == GTV_POWER) ok = end_v[k] != GTN_NONE && (end_v[k] == tv[k] || bp_power_ok(tv[k], end_v[k], x->factory_w, x->max_w));
            else ok = end_v[k] == tv[k];
        }
        returned = ok;
    }
    if (returned) unmark(x);   /* confirmed back: no step is left unfinished */
    /* not confirmed back, but the search did end: the marker says how, so its note does not claim a lock-up (review 3) */
    else if (x->mark_v != BS_NONE && marker_write(x->pci, (int)(x->a - bs_axes), x->mark_v, x->mark_when, g_stop ? GTR_ENDED_STOPPED : GTR_ENDED_UNCONFIRMED))
        say(x, "Warning: the step marker could not be updated (%s): it still says that the step at %s never finished", strerror(errno), vu(x, x->mark_v));
    if (!have_sug) snprintf(summary, sizeof summary, "no suggestion: %s", why);
    if (have_sug) {
        char b2[sizeof x->eff_note + 80] = "";   /* (3.0 phase 8 triple check: was 100 - the efficiency numbers were cut) */
        if (x->a->judge == BSJ_TABLE) snprintf(b2, sizeof b2, "%s", x->eff_note);
        else if (x->ax == BS_AX_VRAM && x->best_bw_v != BS_NONE)
            snprintf(b2, sizeof b2, "one step below the best bandwidth, %.1f GB/s at %d MHz", x->best_bw, x->best_bw_v);
        else if (have_good) { char b3[16]; snprintf(b2, sizeof b2, "%s value that passed %s %s", x->a->far_word, sval(b3, sizeof b3, last_good), x->a->unit); }
        snprintf(summary, sizeof summary, "suggested %s (%s); %s; %s", vu(x, sug), checked ? "checked" : "not checked", b2,
                 !strcmp(ending, "failure") ? "ended at the first failure" : !strcmp(ending, "limit") ? "ended at a limit of SRS's GPU service" :
                 !strcmp(ending, "cap") ? "ended at the suggested cap (going past it was not confirmed)" :
                 x->a->judge == BSJ_TABLE ? "every row ran" : x->ax == BS_AX_VRAM ? "the bandwidth rose at every step up to the last value" : "every value passed");
    }
    if (have_part) {
        size_t l = strlen(summary);
        char b3[16];
        snprintf(summary + l, sizeof summary - l, "; partial suggestion %s (partial - not checked by the final check: the search did not finish; "
                 "%s value that passed %s %s)", vu(x, part), x->a->far_word, sval(b3, sizeof b3, last_good), x->a->unit);
    }
    /* owner F2 (a search from -90 mV that stopped at -110 mV looked broken): a search that reached SRS's own floor (the
       undervolt) or ceiling (the clock) says so plainly, with the value and how an administrator moves it - whether that
       step was refused as below-floor / above-ceiling or was the last value the search was allowed to test */
    if ((x->ax == BS_AX_VOLTAGE || x->ax == BS_AX_CLOCK) && x->nrec && x->b.floor != BS_NONE) {
        const st_rec *ls = NULL;
        int k3, volt = x->ax == BS_AX_VOLTAGE, edge;
        for (k3 = x->nrec; k3-- > 0 && !ls; ) if (!x->rec[k3].final) ls = &x->rec[k3];
        /* the service's own edge only, not the driver's range (that is the card's, and no limit moves it) */
        edge = volt ? x->b.floor >= x->b.driver_lo : x->b.floor <= x->b.driver_hi;
        if (ls && edge && ((ls->verdict == BSV_LIMIT && !strncmp(ls->detail, volt ? "below-floor" : "above-ceiling", volt ? 11 : 13)) ||
                           (ls->verdict == BSV_PASS && ls->value == x->b.floor))) {
            size_t l = strlen(summary);
            char b3[16];
            int at = x->b.floor;
            const char *fl = ls->verdict == BSV_LIMIT ? strstr(ls->detail, volt ? "undervolt floor (" : "clock ceiling (") : NULL;
            if (fl) sscanf(strchr(fl, '(') + 1, "%d", &at);   /* the service's own value at that step (it may have moved meanwhile) */
            snprintf(summary + l, sizeof summary - l, "; it reached SRS's %s of %s %s (the %s SRS's GPU service writes), so it went no %s. An "
                     "administrator can move it with Limits and LACT... on the Try a setting page, or: pkexec /usr/lib/srs/srs-burnerd "
                     "--set-limit %s (with its strong warning)", volt ? "floor" : "ceiling", sval(b3, sizeof b3, at), x->a->unit,
                     volt ? "deepest undervolt" : "highest core clock offset", volt ? "deeper" : "higher",
                     volt ? "voltage-floor=MV" : "sclk-ceiling=MHZ");
        }
    }
    if (x->safe_text[0]) {   /* 3.1.0: the start values had crashed the card: what was put back instead - FIRST, so no reader cuts it */
        char tmp[sizeof summary];
        snprintf(tmp, sizeof tmp, "%s %s", x->safe_text, summary);
        snprintf(summary, sizeof summary, "%s", tmp);
    }
    if (x->above_note[0] && (have_sug || x->nrec)) {   /* the card above factory: what the table's numbers are measured against */
        size_t l = strlen(summary);
        snprintf(summary + l, sizeof summary - l, "; %s", x->above_note);
    }
    if (have_sug && x->cap != BS_NONE && sug > x->cap) {   /* only ever after the typed number at this search's pause */
        size_t l = strlen(summary);
        snprintf(summary + l, sizeof summary - l, "; ABOVE the suggested cap (%s) - you confirmed going past it at the pause; applying it "
                 "asks for the typed number again, and it cannot be a start-up profile or be saved for LACT", vu(x, x->cap));
    }
    x->returned = returned;
    if (!returned) {
        size_t l = strlen(summary);
        /* 3.0 triple check: "puts them back by itself" only while the service still holds this search's session for the
           card (given up or returning, or still open after an end that got no answer); "nothing will" only when it
           holds none (or another one); and "cannot tell" when the card or the service could not be read */
        snprintf(summary + l, sizeof summary - l, "; the card is NOT confirmed back on its start values: check it (burner status)%s",
                 x->svc_gone ? " - SRS's GPU service is not running, so nothing can put them back until it runs again (a restart of the PC gives "
                               "factory values, or LACT's)" :
                 !strcmp(sess_word, "held") ? " - SRS's GPU service still holds the search's session for this card, so it puts them back by "
                                              "itself (after the session's timeout and its quiet wait)" :
                 !strcmp(sess_word, "none") ? " - SRS's GPU service holds no session for this card any more, so nothing will put them back by "
                                              "itself: put them back yourself (Try a setting, Go back to how it was..., or sysreport-search "
                                              "burner restore start)" :
                 " - SRS could not read whether SRS's GPU service still holds a session for this card, so it cannot say whether anything "
                 "puts them back by itself");
    }
    if (x->stuck_pid && !reap_stuck(x, 5))
        say(x, "The step test (process %d) does not end even after SIGKILL: it is stuck in the graphics driver. Only a restart of the PC ends it.", x->stuck_pid);
    wr = write_records(x, started, ending, failure, have_good, last_good, first_fail, have_sug, sug, have_part, part, checked, final_result, summary, end_v);
    if (wr & GTR_REC_FAILED) say(x, "Warning: the run record %s could not be written, so burner history does not show this search", x->recp);
    if (have_sug && (wr & GTR_RES_FAILED)) say(x, "Warning: the result record %s could not be written: the suggestion is not kept for SRS's profiles", x->resp);
    {
        char o1[40], o2[40], o3[40], o4[40], o5[48], sq[4400] = "", fq[64] = "", fe[64] = "";
        if (x->fc_total > 0) snprintf(fq, sizeof fq, ",\"final_passed\":%d,\"final_total\":%d", x->fc_pass, x->fc_total);   /* (3.1.0) */
        if (x->fc_end && *x->fc_end) snprintf(fe, sizeof fe, ",\"final_check_end\":\"%s\"", x->fc_end);   /* (3.1.0: its own buffer) */
        if (x->safe_text[0]) {   /* (3.1.0: its own field, so a reader never has to find it in the summary) */
            char q2[4200];
            snprintf(sq, sizeof sq, ",\"safe_return\":%s,\"safe_text\":%s", x->safe_done ? "true" : "false", jq(q2, sizeof q2, x->safe_text));
        }
        emit(x, "search_end", ",\"ending\":\"%s\",\"failure\":\"%s\"%s%s%s,\"checked\":%s,\"returned\":%s,\"service_gone\":%s,\"card_session\":\"%s\",\"text\":%s%s%s%s%s%s%s",
             ending, failure,
             oi(o1, sizeof o1, "last_good", have_good ? last_good : BS_NONE), oi(o2, sizeof o2, "suggestion", have_sug ? sug : BS_NONE),
             oi(o5, sizeof o5, "partial_suggestion", have_part ? part : BS_NONE), checked ? "true" : "false", returned ? "true" : "false",
             x->svc_gone ? "true" : "false", x->svc_gone ? "none" : sess_word,
             jq(q, sizeof q, summary), oi(o3, sizeof o3, "start_value", x->start_v[ax_gtv(x->ax)] == GTN_NONE ? BS_NONE : x->start_v[ax_gtv(x->ax)]),
             oi(o4, sizeof o4, "end_value", end_v[ax_gtv(x->ax)] == GTN_NONE ? BS_NONE : end_v[ax_gtv(x->ax)]),
             x->past_ok ? ",\"past_cap\":true" : "", sq, fq, fe);
    }
    if (!o->events) {
        printf("\nResult: %s\n", summary);
        printf("Final check: %s\n", final_result);
        if (have_part) printf("Partial suggestion: %s - PARTIAL, not checked by the final check (the search did not finish).\n", vu(x, part));
        if (x->a->judge == BSJ_TABLE) {   /* the table itself: what was measured at each power limit */
            int k, first = 1;
            double g0 = 0;
            for (k = 0; k < x->nrec; k++) {
                const st_rec *s = &x->rec[k];
                if (s->final || s->verdict != BSV_PASS || !(s->gflops > 0) || !(s->watts > 0)) continue;
                if (first) { printf("\n  Power limit    Speed (GFLOPS)   Drawn (W)   GFLOPS per watt   Share of full speed\n"); g0 = s->gflops; first = 0; }
                printf("  %7d W   %14.1f   %9.0f   %15.3f   %15.0f %%%s\n", s->value, s->gflops, s->watts, s->gflops / s->watts, 100.0 * s->gflops / g0,
                       have_sug && s->value == sug ? "   <- suggested" : have_part && s->value == part ? "   <- partial suggestion" : "");
            }
        }
        if (x->ax == BS_AX_VRAM) {   /* 3.0 phase 9: the bandwidth "hill" - what was measured at each memory clock */
            int k, first = 1;
            for (k = 0; k < x->nrec; k++) {
                const st_rec *s = &x->rec[k];
                if (s->final || !(s->bw > 0)) continue;
                if (first) { printf("\n  Memory clock   Bandwidth (GB/s)   Result\n"); first = 0; }
                printf("  %8d MHz   %16.1f   %s%s\n", s->value, s->bw, s->verdict == BSV_PASS ? "passed" : bs_failure_words(s->failure),
                       have_sug && s->value == sug ? "   <- suggested" : have_part && s->value == part ? "   <- partial suggestion" :
                       s->value == x->best_bw_v ? "   <- best bandwidth" : "");
            }
        }
        if (end_v[ax_gtv(x->ax)] != GTN_NONE) { char b1[16], b2[16]; printf("The card reads %s %s now (%s %s when the search began).\n", sval(b1, sizeof b1, end_v[ax_gtv(x->ax)]), x->a->unit,
                                                                     sval(b2, sizeof b2, x->start_v[ax_gtv(x->ax)]), x->a->unit); }
        /* 3.0 triple check: a record path only when the record was written */
        if (!(wr & GTR_REC_FAILED)) printf("Run record: %s\n", x->recp);
        if (have_sug && !(wr & GTR_RES_FAILED)) {
            const char *b = strrchr(x->resp, '/');
            char run[200];
            snprintf(run, sizeof run, "%s", b ? b + 1 : x->resp);
            if (strlen(run) > 5 && !strcmp(run + strlen(run) - 5, ".json")) run[strlen(run) - 5] = 0;
            printf("Result kept: %s\n(Save it as a profile: sysreport-search burner profile import-result %s - or Import a search result... on the\n"
                   "Profiles page. A profile can then be applied, used at start-up when checked, or saved for LACT.)\n", x->resp, run);
        }
        { const char *ln = srs_live_note(); if (ln[0]) printf("%s\n", ln); }   /* 4.0 chain D (IR-10): live CPU settings, one line at the end */
    }
    if (x->ev) fclose(x->ev);
    if (x->txt_fd >= 0) close(x->txt_fd);
    kw_close(x->k);
    free(x->st);
    lock_text_clear(lockfd);
    close(lockfd);
    return have_sug && returned ? 0 : 1;
}

/* ------------------------------------------------------------------ history */
static int rec_cmp(const void *a, const void *b) { return strcmp(((const bs_record *)b)->started, ((const bs_record *)a)->started); }

int gtr_history_list(bs_record *out, int max)
{
    char d[400], p[700];
    DIR *dd;
    struct dirent *de;
    int n = 0;
    g_nomkdir = 1;
    gtr_runs_dir(d, sizeof d);
    g_nomkdir = 0;
    if (!(dd = opendir(d))) return 0;
    while (n < max && (de = readdir(dd))) {
        size_t l = strlen(de->d_name);
        char *t;
        if (l < 6 || strcmp(de->d_name + l - 5, ".json") || de->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", d, de->d_name);
        if ((t = slurp(p, 1 << 20))) { if (bs_record_parse(t, &out[n])) n++; free(t); }
    }
    closedir(dd);
    qsort(out, (size_t)n, sizeof *out, rec_cmp);
    return n;
}

/* ---- 3.1.0 (the owner's hands-on test, 2026-12-01): values that crashed the card recently. At 12:17 a stress test at
   -150 mV ended in a GPU reset and the search put its start values, -150 mV, back; the next search began from -150 mV,
   found -140 mV, and at its end put -150 mV back again - the card crashed a third time. A value is known to have
   crashed the card when a run record of the last GTR_UNSAFE_RECENT_S on this card failed with a failure that shows
   instability (bs_failure_unstable: a GPU reset, a hang, wrong results ...) at a value as deep / as high (bs_value_unsafe),
   or when a step that never finished is noted for it (the crash note). The power limit: never */
#define GTR_UNSAFE_RECENT_S (24 * 3600)
static const char *axis_gtv_key(int ax) { return ax == BS_AX_CLOCK ? "sclk_offset_mhz" : ax == BS_AX_VRAM ? "mclk_max_mhz" : ax == BS_AX_POWER ? "power_limit_w" : "voltage_offset_mv"; }
int gtr_value_crashed(const char *pci, int axis, int v, const char *skip_run, char *why, size_t n)
{
    char d[400], p[700], when[40], vb[16], vb2[16];
    DIR *dd;
    struct dirent *de;
    int cv, best = 0;
    time_t best_t = 0, now = time(NULL);
    if (n) why[0] = 0;
    if (!pci || !*pci || axis < 0 || axis >= BS_AX_N || axis == BS_AX_POWER || v == BS_NONE) return 0;
    /* (the note of a step that never finished; a marker no running search holds too - but never the running search's own
       marker: called from inside a search (skip_run), its marker is the step it is on) */
    /* (3.1.1, review F3 of 3.1.0: a crash at an offset of 0 - factory - blames no offset: a step at +0 MHz that crashed the
       card made every positive core clock offset "as high as" it for 24 h. The VRAM search's memory clock is no offset) */
    if (crash_merged(pci, axis, skip_run ? 0 : !gtr_running(NULL, NULL, 0), &cv, when, sizeof when, NULL) && (cv == BS_UNKNOWN || bs_value_unsafe(axis, v, cv)) &&
        !(cv == 0 && axis != BS_AX_VRAM)) {
        if (cv == BS_UNKNOWN) snprintf(why, n, "a step of an earlier %s never finished at a value SRS cannot read", bs_axes[axis].title);
        else snprintf(why, n, "%s %s is as %s as %s %s, where a step of an earlier search never finished (began %s)", bs_val(axis, v, vb, sizeof vb),
                      bs_axes[axis].unit, axis == BS_AX_VOLTAGE ? "deep" : "high", bs_val(axis, cv, vb2, sizeof vb2), bs_axes[axis].unit, when);
        return 1;
    }
    g_nomkdir = 1;
    gtr_runs_dir(d, sizeof d);
    g_nomkdir = 0;
    if (!(dd = opendir(d))) return 0;
    while ((de = readdir(dd))) {
        size_t l = strlen(de->d_name);
        struct stat st;
        char *t;
        bs_record r;
        if (l < 6 || strcmp(de->d_name + l - 5, ".json") || de->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", d, de->d_name);
        if (stat(p, &st) || !S_ISREG(st.st_mode) || now - st.st_mtime > GTR_UNSAFE_RECENT_S || st.st_mtime - now > 300) continue;
        if (!(t = slurp(p, 1 << 20))) continue;
        if (bs_record_parse(t, &r) && strcmp(r.card, pci) == 0 && bs_axis_find(r.kind) == axis && (!skip_run || strcmp(r.run, skip_run)) &&
            r.first_fail != BS_NONE && !(r.first_fail == 0 && axis != BS_AX_VRAM) && bs_failure_unstable(r.failure) && bs_value_unsafe(axis, v, r.first_fail) &&
            st.st_mtime >= best_t) {
            struct tm tm;
            char hm[16] = "?";
            if (localtime_r(&st.st_mtime, &tm)) strftime(hm, sizeof hm, "%H:%M", &tm);
            best = 1;
            best_t = st.st_mtime;
            if (bs_value_unsafe(axis, r.first_fail, v) && bs_value_unsafe(axis, v, r.first_fail))   /* the same value */
                snprintf(why, n, "%s %s crashed the card at %s (%s; run %s)", bs_val(axis, v, vb, sizeof vb), bs_axes[axis].unit, hm,
                         bs_failure_words(r.failure), r.run);
            else snprintf(why, n, "%s %s is as %s as %s %s, which crashed the card at %s (%s; run %s)", bs_val(axis, v, vb, sizeof vb),
                          bs_axes[axis].unit, axis == BS_AX_VOLTAGE ? "deep" : "high", bs_val(axis, r.first_fail, vb2, sizeof vb2),
                          bs_axes[axis].unit, hm, bs_failure_words(r.failure), r.run);
        }
        free(t);
    }
    closedir(dd);
    return best;
}

int gtr_card_crashed(const char *pci, int vo_mv, int sclk_mhz, int mclk_mhz, char *why, size_t n)
{
    static const int ax[3] = { BS_AX_VOLTAGE, BS_AX_CLOCK, BS_AX_VRAM };
    const int v[3] = { vo_mv, sclk_mhz, mclk_mhz };
    int i;
    if (n) why[0] = 0;
    for (i = 0; i < 3; i++) {   /* (the offsets first: they are the ones never put back) */
        /* (an offset of 0 is factory: nothing safer to set first, and it is put back as it is - 3.1.0 gate run 4) */
        if (v[i] == GTN_NONE || (ax[i] != BS_AX_VRAM && v[i] == 0)) continue;
        if (gtr_value_crashed(pci, ax[i], v[i], NULL, why, n)) return ax[i] == BS_AX_VRAM ? 2 : 1;
    }
    return 0;
}

/* the newest CHECKED search result on this card for axis (not a Quick tune test) whose value did not crash the card, and
   that was checked WITH the other values now (sv: the voltage offset, core clock offset and memory clock it would be
   put back with must be those of its "other_values_during_search", as a checked profile holds only for them):
   1 = *v, from (the run, as words) */
static int other_values_match(const char *t, int axis, const int sv[GTV_N])
{
    static const int gv[3] = { GTV_VO, GTV_SCLK, GTV_MCLK }, ax[3] = { BS_AX_VOLTAGE, BS_AX_CLOCK, BS_AX_VRAM };
    const char *ov = tj_key(t, "other_values_during_search");
    int k, x;
    if (!ov) return 0;
    for (k = 0; k < 3; k++) {
        if (ax[k] == axis || sv[gv[k]] == GTN_NONE) continue;
        if (!tj_num(tj_key(ov, axis_gtv_key(ax[k])), &x) || x != sv[gv[k]]) return 0;
    }
    return 1;
}
static int last_checked(const char *pci, int axis, const char *skip_run, const int sv[GTV_N], int *v, char *from, size_t fn)
{
    char d[400], p[700];
    DIR *dd;
    struct dirent *de;
    time_t best_t = 0;
    int got = 0;
    g_nomkdir = 1;
    gtr_results_dir(d, sizeof d);
    g_nomkdir = 0;
    if (!(dd = opendir(d))) return 0;
    while ((de = readdir(dd))) {
        size_t l = strlen(de->d_name);
        struct stat st;
        char *t, kind[24] = "", run[64] = "", cp[16] = "", w2[300];
        int x;
        if (l < 6 || strcmp(de->d_name + l - 5, ".json") || de->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", d, de->d_name);
        if (stat(p, &st) || !S_ISREG(st.st_mode) || st.st_mtime < best_t) continue;
        if (!(t = slurp(p, 1 << 20))) continue;
        tj_text(tj_key(t, "kind"), kind, sizeof kind);
        tj_text(tj_key(t, "run"), run, sizeof run);
        tj_text(tj_key(tj_key(t, "card"), "pci"), cp, sizeof cp);
        if (bs_axis_find(kind) == axis && !strcmp(cp, pci) && run[0] && !gtr_run_is_test(run) && (!skip_run || strcmp(run, skip_run)) &&
            tj_true(tj_key(t, "checked")) && tj_num(tj_key(tj_key(t, "values"), axis_gtv_key(axis)), &x) && other_values_match(t, axis, sv) &&
            !gtr_value_crashed(pci, axis, x, NULL, w2, sizeof w2)) {
            struct tm tm;
            char hm[32] = "?";
            if (localtime_r(&st.st_mtime, &tm)) strftime(hm, sizeof hm, "%Y-%m-%d %H:%M", &tm);
            *v = x;
            got = 1;
            best_t = st.st_mtime;
            snprintf(from, fn, "the last value SRS checked on this card (run %s, %s)", run, hm);
        }
        free(t);
    }
    closedir(dd);
    return got;
}

/* did a step of THIS search at a value as deep / as high as v fail in a way that shows instability? (why: which) */
static int own_crash(const gtr_ctx *x, int axis, int v, char *why, size_t n)
{
    int i;
    char vb[16], vb2[16];
    if (axis != x->ax || v == BS_NONE) return 0;
    for (i = 0; i < x->nrec; i++)
        if (x->rec[i].verdict == BSV_FAIL && bs_failure_unstable(x->rec[i].failure) && bs_value_unsafe(axis, v, x->rec[i].value) &&
            !(x->rec[i].value == 0 && axis != BS_AX_VRAM)) {   /* (3.1.1: a crash at an offset of 0 blames no offset) */
            if (x->rec[i].value == v) snprintf(why, n, "%s %s crashed the card in this run (%s)", bs_val(axis, v, vb, sizeof vb), x->a->unit, bs_failure_words(x->rec[i].failure));
            else snprintf(why, n, "%s %s is as %s as %s %s, which crashed the card in this run (%s)", bs_val(axis, v, vb, sizeof vb), x->a->unit,
                          axis == BS_AX_VOLTAGE ? "deep" : "high", bs_val(axis, x->rec[i].value, vb2, sizeof vb2), x->a->unit, bs_failure_words(x->rec[i].failure));
            return 1;
        }
    return 0;
}
static int any_crash(const gtr_ctx *x, int axis, int v, char *why, size_t n)
{
    return own_crash(x, axis, v, why, n) || gtr_value_crashed(x->pci, axis, v, x->run, why, n);
}

/* 3.1.0: the search's end. 0 = the start values are not known to have crashed the card, or every safer write was refused
   (x->safe_text then says so): the session's own return puts the start values back, as before. 1 = they had crashed it,
   and SRS put safer values on the card in the search's session (sug: this search's suggestion that passed its final
   check, or BS_NONE): the chosen values, else factory settings. x->safe_* say what and why */
static int safe_send(gtr_ctx *x, const bp_want *w0, char *code, size_t cn, char *msg, size_t mn)
{
    bp_want w = *w0;
    gtune_result r;
    double t0 = mono_s();
    int rc = -1;
    /* sent in the search's session, after the service's quiet wait following a GPU reset (reset-wait: tried again for up
       to 2 minutes) - also after Stop: this is the return, not a step */
    for (;;) {
        int pc;
        if (!x->S.open || x->sess_lost) { snprintf(code, cn, "session-ended"); snprintf(msg, mn, "the search's tuning session has ended"); return -1; }
        pc = gtune_plan_check(x->st, x->idx, &w, code, cn, msg, mn);
        if (pc == 1 && strcmp(code, "lact-running")) return -1;
        code[0] = msg[0] = 0;
        rc = gtune_send(x->st, x->idx, &w, x->S.token, &r);
        if (!rc) return 0;
        snprintf(code, cn, "%s", r.code);
        snprintf(msg, mn, "%s", r.error);
        if ((strcmp(r.code, "reset-wait") && strcmp(r.code, "busy")) || mono_s() - t0 > 120 || x->svc_gone) return -1;
        heartbeat(x);
        nap_ms(1000);
    }
}
/* the card's highest memory clock as it reads now (GTN_NONE = it cannot be read) */
static int mclk_now(const gtr_ctx *x)
{
    gtune_status *now = calloc(1, sizeof *now);
    int j, m = GTN_NONE;
    if (!now) return GTN_NONE;
    gtune_read(now, 0);
    if ((j = gtune_find_pci(now, x->pci)) >= 0) m = now->gpu[j].mclk_max_mhz;
    free(now);
    return m;
}
static int safe_return(gtr_ctx *x, int sug)
{
    static const int gv[3] = { GTV_VO, GTV_SCLK, GTV_MCLK }, ax[3] = { BS_AX_VOLTAGE, BS_AX_CLOCK, BS_AX_VRAM };
    static const char *const un[GTV_N] = { "mV", "MHz", "MHz", "W" };
    char why[3][500], from[3][300], t[2000], w2[500], vb[16], code[32] = "", msg[GTUNE_ERR_MAX] = "", code2[32] = "", msg2[GTUNE_ERR_MAX] = "";
    _Static_assert(sizeof msg >= sizeof ((gtune_result *)0)->error && sizeof msg2 >= sizeof ((gtune_result *)0)->error, "msg and msg2 must hold the service's longest sentence whole (4.2.2, R4 minor)");
    int bad[3] = { 0, 0, 0 }, k, any = 0, tv[GTV_N], factory = 0, sent = -1, f;
    size_t o = 0;
    bp_want w;
    /* (the voltage offset and the core clock offset. Not the memory clock: a VRAM search starts at the card's own memory
       clock and never writes a lower one - lowering it is the change that froze the owner's PC - so its start value is
       put back as before; the warning before the first step names a memory clock that crashed the card too) */
    for (k = 0; k < 3; k++) {
        int v = x->start_v[gv[k]];
        why[k][0] = from[k][0] = 0;
        /* (nor an offset of 0: that is factory - there is nothing safer to put back, and "factory settings instead" would
           be the same value; gate run 4 of 3.1.0 caught "+0 mV crashed the card ... put the card to its factory settings") */
        if (v == GTN_NONE || ax[k] == BS_AX_VRAM || v == 0) continue;
        if (any_crash(x, ax[k], v, why[k], sizeof why[k])) bad[k] = any = 1;
    }
    if (!any) return 0;
    memcpy(tv, x->start_v, sizeof tv);
    for (k = 0; k < 3; k++) {
        int v2;
        if (!bad[k]) continue;
        /* (the search's own suggestion has just passed its final check WITH the other start values on the card: it counts
           over older records - but never one as deep / as high as a value that crashed the card in this run) */
        if (ax[k] == x->ax && sug != BS_NONE && !own_crash(x, ax[k], sug, w2, sizeof w2)) {
            tv[gv[k]] = sug;
            snprintf(from[k], sizeof from[k], "the value this search just checked");
        } else if (last_checked(x->pci, ax[k], x->run, x->start_v, &v2, from[k], sizeof from[k]) && !any_crash(x, ax[k], v2, w2, sizeof w2)) tv[gv[k]] = v2;
        else if (x->ax == BS_AX_VRAM) {   /* (a VRAM search's session only raises the memory clock: SRS's GPU service refuses
                                              "back to factory settings" there (below-start), as it could lower the memory
                                              clock. So the crashed offset alone goes to 0 (factory), the rest as it was) */
            tv[gv[k]] = 0;
            snprintf(from[k], sizeof from[k], "factory (SRS knows no checked value to use instead; the memory clock and the power limit as they were)");
        } else factory = 1;
    }
    /* (3.1.0 gate run 4: the value chosen instead can be the start value itself - an overclock search from +450 MHz
       that ends at the cap suggests +450 MHz, checked just now with the other start values, while an older run crashed
       the card at +50 MHz. Then nothing is replaced: the session's own return, as before, with nothing to say) */
    if (!factory) {
        int same = 1;
        for (k = 0; k < 3; k++) if (bad[k] && tv[gv[k]] != x->start_v[gv[k]]) same = 0;
        if (same) return 0;
    }
    memset(&w, 0, sizeof w);
    w.override_lact = x->o->override_lact;
    if (!factory) {
        if (tv[GTV_VO] != GTN_NONE) { w.has_vo = 1; w.vo_mv = tv[GTV_VO]; }
        if (tv[GTV_SCLK] != GTN_NONE) { w.has_sclk = 1; w.sclk_off_mhz = tv[GTV_SCLK]; }
        /* 3.1.1 (review F2 of 3.1.0): the memory clock only when the card reads another one now - a VRAM search raised
           it - as the service's own return does (burnerd_session.c do_return). Before, every safe return wrote the start
           memory clock again ("m 1 1375" after an undervolt search that never touched it): every memory clock write is a
           risk of its own (set_value), and a staged memory clock the search never changed has no business in the commit.
           A memory clock SRS cannot read now is written back only after a VRAM search (it may still be on a step) */
        if (tv[GTV_MCLK] != GTN_NONE) {
            int m = mclk_now(x);
            if (m == GTN_NONE ? x->ax == BS_AX_VRAM : m != tv[GTV_MCLK]) { w.has_mclk = 1; w.mclk_max_mhz = tv[GTV_MCLK]; }
        }
        if (tv[GTV_POWER] != GTN_NONE) { w.has_power = 1; w.power_w = tv[GTV_POWER]; }
        /* the card's own start values (as the service's own return: design 7.z item 5); only the crashed one is replaced */
        w.past_suggested_cap = w.above_factory_power = 1;
        sent = safe_send(x, &w, code, sizeof code, msg, sizeof msg);
    }
    if (sent) {   /* no checked value, or SRS's GPU service did not take it: factory settings (Go back to factory settings) */
        bp_want fw;
        memset(&fw, 0, sizeof fw);
        fw.reset = 1;
        fw.override_lact = x->o->override_lact;
        if (!factory) { snprintf(code2, sizeof code2, "%s", code); snprintf(msg2, sizeof msg2, "%s", msg); }
        sent = safe_send(x, &fw, code, sizeof code, msg, sizeof msg);
        factory = 1;
    }
    o += (size_t)snprintf(t + o, sizeof t - o, "The start values were NOT put back: ");
    for (k = 0, any = 0; k < 3; k++) if (bad[k] && o < sizeof t) o += (size_t)snprintf(t + o, sizeof t - o, "%s%s", any++ ? "; " : "", why[k]);
    if (o < sizeof t && code2[0])
        o += (size_t)snprintf(t + o, sizeof t - o, ". SRS's GPU service did not take the values chosen instead (%s: %s)", code2, msg2);
    if (o < sizeof t) {
        if (factory && !code2[0])
            o += (size_t)snprintf(t + o, sizeof t - o, ". SRS knows no checked value to use instead, so it %s the card to its factory settings (Go back to factory settings)",
                                  !sent ? "put" : "tried to put");
        else if (factory)
            o += (size_t)snprintf(t + o, sizeof t - o, ", so SRS %s the card to its factory settings (Go back to factory settings)", !sent ? "put" : "tried to put");
        else {
            o += (size_t)snprintf(t + o, sizeof t - o, ". So SRS put back ");
            for (k = 0; k < 3 && o < sizeof t; k++)
                if (bad[k]) o += (size_t)snprintf(t + o, sizeof t - o, "%s %s, %s, ", bs_val(ax[k], tv[gv[k]], vb, sizeof vb), un[gv[k]], from[k]);
            if (o < sizeof t) o += (size_t)snprintf(t + o, sizeof t - o, "and the other start values as they were");
        }
    }
    if (sent) {   /* nothing safer was taken: the session's own return (the start values), said loudly - as before 3.1.0 */
        if (o < sizeof t)
            o += (size_t)snprintf(t + o, sizeof t - o, " - but SRS's GPU service did not take that either (%s: %s). So the search's tuning session "
                                  "puts the START VALUES back after all, the values that crashed the card: set a safe value yourself NOW (Try a "
                                  "setting, Go back to factory settings)", code[0] ? code : "no answer", msg);
        if (o < sizeof t) snprintf(t + o, sizeof t - o, ".");
        snprintf(x->safe_text, sizeof x->safe_text, "%s", t);
        return 0;
    }
    if (o < sizeof t) snprintf(t + o, sizeof t - o, ".");
    snprintf(x->safe_text, sizeof x->safe_text, "%s", t);
    x->safe_done = 1;
    x->safe_ok = 1;
    x->safe_factory = factory;
    memcpy(x->safe_v, tv, sizeof tv);
    if (factory) {   /* (the factory values SRS knows: offsets 0, the factory power limit; the memory clock as the driver sets it) */
        for (f = 0; f < GTV_N; f++) x->safe_v[f] = GTN_NONE;
        x->safe_v[GTV_VO] = x->start_v[GTV_VO] == GTN_NONE ? GTN_NONE : 0;
        x->safe_v[GTV_SCLK] = x->start_v[GTV_SCLK] == GTN_NONE ? GTN_NONE : 0;
        x->safe_v[GTV_POWER] = x->factory_w == BS_NONE ? GTN_NONE : x->factory_w;
    }
    return 1;
}

int gtr_history(FILE *f, int json)
{
    bs_record *r = calloc(200, sizeof *r);
    int n, i;
    if (!r) return 1;
    n = gtr_history_list(r, 200);
    if (json) {
        fputc('[', f);
        for (i = 0; i < n; i++) {
            fprintf(f, "%s{\"run\":", i ? "," : "");
            srs_json_str(f, r[i].run);
            fputs(",\"kind\":", f); srs_json_str(f, r[i].kind);
            fputs(",\"started\":", f); srs_json_str(f, r[i].started);
            fputs(",\"card\":", f); srs_json_str(f, r[i].card);
            fprintf(f, ",\"start\":%d,\"stop\":%d,\"step\":%d,\"seconds\":%d,\"steps_done\":%d", r[i].start, r[i].stop, r[i].step, r[i].seconds, r[i].steps_done);
            if (r[i].pulse_on_s > 0) fprintf(f, ",\"pulse\":\"%d:%d\"", r[i].pulse_on_s, r[i].pulse_off_s); else fputs(",\"pulse\":null", f);   /* (4.2.1) */
            if (r[i].have_good) fprintf(f, ",\"last_good\":%d", r[i].last_good); else fputs(",\"last_good\":null", f);
            if (r[i].have_suggestion && !gtr_run_is_test(r[i].run)) fprintf(f, ",\"suggestion\":%d", r[i].suggestion); else fputs(",\"suggestion\":null", f);
            fprintf(f, ",\"quick_tune\":%s", gtr_run_is_test(r[i].run) == 1 ? "\"test\"" : gtr_run_is_test(r[i].run) == 2 ? "\"plan-stress-test\"" : "null");
            if (r[i].have_partial) fprintf(f, ",\"partial_suggestion\":%d", r[i].partial); else fputs(",\"partial_suggestion\":null", f);
            fprintf(f, ",\"checked\":%s,\"ending\":", r[i].checked ? "true" : "false");
            srs_json_str(f, r[i].ending);
            fputs(",\"failure\":", f); srs_json_str(f, r[i].failure);
            fputs(",\"summary\":", f); srs_json_str(f, r[i].summary);
            fputc('}', f);
        }
        fputs("]\n", f);
    } else if (!n) fprintf(f, "No search has run yet.\n");
    else {
        char d[400], (*range)[40] = calloc((size_t)n, sizeof *range);
        int w = 5;
        if (!range) { free(r); return 1; }
        for (i = 0; i < n; i++) {   /* each search in its own unit: "-30 .. -80 mV", "+0 .. +600 MHz", "290 .. 215 W" - from the
                                       first to the LAST PLANNED value (3.0 phase 8 triple check: not the plan's stop) */
            int rax = bs_axis_find(r[i].kind) >= 0 ? bs_axis_find(r[i].kind) : BS_AX_VOLTAGE, l;
            char v1[16], v2[16];
            snprintf(range[i], sizeof range[i], "%s .. %s %s", bs_val(rax, r[i].start, v1, sizeof v1),
                     bs_val(rax, r[i].last_value != BS_NONE ? r[i].last_value : r[i].stop, v2, sizeof v2), bs_axes[rax].unit);
            if ((l = (int)strlen(range[i])) > w) w = l;   /* the column as wide as its longest range */
        }
        fprintf(f, "%-19s  %-10s  %-12s  %-*s  %s\n", "Started", "Search", "Card", w, "Range", "Result");
        for (i = 0; i < n; i++) {
            int qt = gtr_run_is_test(r[i].run);
            if (qt) {   /* (owner) a Quick tune test: its one value passed or not - never a search's suggestion */
                char v[16];
                int rax = bs_axis_find(r[i].kind) >= 0 ? bs_axis_find(r[i].kind) : BS_AX_VOLTAGE;
                char res[200];
                snprintf(res, sizeof res, "Quick tune %s at %s %s: %s (not a search: no suggestion)", qt == 1 ? "test" : "stress test of the plan",
                         bs_val(rax, r[i].start, v, sizeof v), bs_axes[rax].unit,
                         r[i].have_good && r[i].last_good == r[i].start ? "passed" : r[i].failure[0] ? "FAILED" : "no verdict");
                fprintf(f, "%-19.19s  %-10s  %-12s  %-*s  %s\n", r[i].started, qt == 1 ? "test" : "plan test", r[i].card, w, range[i], res);
            } else fprintf(f, "%-19.19s  %-10s  %-12s  %-*s  %s%s\n", r[i].started, r[i].kind, r[i].card, w, range[i], r[i].summary,
                           r[i].pulse_on_s > 0 ? " (pulsed load)" : "");
        }
        free(range);
        fprintf(f, "\nRun records and logs: %s\n", gtr_runs_dir(d, sizeof d));
    }
    free(r);
    return 0;
}
