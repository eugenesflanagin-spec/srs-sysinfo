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
#include "runenv.h"
#include "burner_agree.h"
#include "gpu_tune.h"
#include "kmsg_watch.h"
#include "srs.h"
#include "tjson.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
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
   sees half a file, and the marker is on the disk before the step begins */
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
    if ((sl = strrchr(dir, '/'))) { *sl = 0; if ((fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) { fsync(fd); close(fd); } }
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
static const char *sval(char *b, size_t n, int v) { if (v == 0) snprintf(b, n, "0"); else snprintf(b, n, "%+d", v); return b; }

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
    if ((t = slurp(p, 400))) {   /* "pid run" */
        char *sp = strchr(t, ' ');
        if (pid) *pid = atoi(t);
        if (sp && rn) { sp[strcspn(sp, "\n")] = 0; snprintf(run, rn, "%s", sp + 1); }
        free(t);
    }
    return 1;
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

static int lock_take(const char *run, char *why, size_t n)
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
    snprintf(body, sizeof body, "%d %s\n", (int)getpid(), run);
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

#define GTR_NOTE_MAX 2000          /* a note's value further from 0 than this is not one SRS wrote: "unknown value" */

/* how a step that never finished ended (the note's "ended" word): "" = it simply never finished (the PC locked up or
   restarted, or the search was killed); "stopped" = the search was stopped and the card was not confirmed back;
   "unconfirmed" = the search ended without the card confirmed back (3.0 phase 6 review 3) */
static int ended_code(const char *w) { return !strcmp(w, "stopped") ? GTR_ENDED_STOPPED : !strcmp(w, "unconfirmed") ? GTR_ENDED_UNCONFIRMED : GTR_ENDED_LOCKUP; }
static const char *ended_word(int c) { return c == GTR_ENDED_STOPPED ? "stopped" : c == GTR_ENDED_UNCONFIRMED ? "unconfirmed" : ""; }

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
    if (ax[0] && axis >= 0 && strcmp(ax, bs_axes[axis].id)) rc = 0;          /* another axis's */
    else if (ax[0] && tj_num(tj_key(t, "value"), &v) && v >= -GTR_NOTE_MAX && v <= GTR_NOTE_MAX) { *value = v; rc = 1; }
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
    if (!ra || (rm && (m == BS_UNKNOWN || (a != BS_UNKNOWN && ((long long)a - m) * bs_axes[axis].dir < 0)))) {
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
    if (ended == GTR_ENDED_UNCONFIRMED)
        return "The search ended while the card was on that value, but SRS's GPU service did not confirm that the card went back to its start values.";
    return "The PC locked up or restarted, or the search was killed.";
}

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
    if (unlink(marker_path(pci, p, sizeof p)) && errno != ENOENT) rc = -1;
    close(fd);   /* drops the lock */
    g_nomkdir = keep;
    return rc;
}

/* at the start of a search (holding the lock): a marker left behind becomes the card's note. The shallower of the two
   values is kept - the more careful one; a marker or note SRS cannot read makes the note "unknown value" */
static void marker_to_note(const char *pci, int axis)
{
    char mp[500], cp[500], when[40], ow[40], body[400], vb[40], ew[40] = "";
    int v, old, rm, rc, em, eo;
    const bs_axis *a = &bs_axes[axis];
    if (!(rm = note_read(marker_path(pci, mp, sizeof mp), axis, &v, when, sizeof when, &em))) return;
    rc = note_read(crash_path(pci, axis, cp, sizeof cp), axis, &old, ow, sizeof ow, &eo);
    if (rm == 2 || rc == 2) { v = BS_UNKNOWN; em = GTR_ENDED_LOCKUP; }
    else if (rc == 1 && ((long long)old - v) * a->dir < 0) { v = old; em = eo; snprintf(when, sizeof when, "%s", ow); }
    if (v == BS_UNKNOWN) snprintf(vb, sizeof vb, "null,\"unknown\":true"); else snprintf(vb, sizeof vb, "%d", v);
    if (em != GTR_ENDED_LOCKUP) snprintf(ew, sizeof ew, ",\"ended\":\"%s\"", ended_word(em));   /* how it ended, carried over */
    snprintf(body, sizeof body, "{\"format\":\"srs-burner-crash\",\"axis\":\"%s\",\"card\":\"%s\",\"value\":%s,\"started\":\"%s\"%s}\n", a->id, pci, vb,
             when, ew);
    if (!write_synced(cp, body)) unlink(mp);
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
} gtr_ctx;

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
    if (ended == GTR_ENDED_LOCKUP) now_iso(x->mark_when, sizeof x->mark_when);
    if (marker_write(x->pci, (int)(x->a - bs_axes), v, x->mark_when, ended)) {
        int e = errno;
        if (!x->io_failed) {
            x->io_failed = 1;
            snprintf(x->io_why, sizeof x->io_why, "the step marker %s could not be written (%s), so a lock-up at %+d %s would not be remembered",
                     marker_path(x->pci, p, sizeof p), strerror(e), v, x->a->unit);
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

/* the kernel log's events of this card (or of no card) so far: an uncapped count (kmsg_watch.c), so another card's
   flood of lines cannot hide this card's */
static long kw_count(gtr_ctx *x)
{
    if (!x->k) return 0;
    kw_poll(x->k);
    return kw_count_card(x->k, x->pci);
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
   once: SRS's GPU service itself writes nothing during its own quiet wait after a reset (the return then waits there) */
static void quiet_wait(gtr_ctx *x, const char *why, int max_s)
{
    double t0 = mono_s(), last = t0, last_svc = t0;
    long k0 = kw_count(x), k;
    char q[400];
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
        if ((mono_s() - last) * 1000 >= x->quiet_ms) return;
        nap_ms(200);
    }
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
                                      "not-allowed", "session-ended" };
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
    w.has_vo = 1;   /* the only axis of phase 6: the voltage offset. Power is never sent: a search never raises it */
    w.vo_mv = v;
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
    s->gflops = -1; s->errors = -1; s->hot_c = s->power_w = s->clock_mhz = BS_NONE;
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
        emit(x, "sample", ",\"value\":%d,\"step_t_s\":%.1f,\"gflops\":%.1f,\"errors\":%d%s%s%s", v, t, gf, e == TJ_NONE ? 0 : e,
             oi(o1, sizeof o1, "hot_c", hc), oi(o2, sizeof o2, "power_w", pw), oi(o3, sizeof o3, "clock_mhz", ck));
    } else if (tj_key(line, "tool")) { free(*last); *last = strdup(line); }
}

/* 3.0 triple check: a pass counts only when, after the step test ended, (1) a heartbeat of the search's session is
   answered "open" (the service gives a session up after 20 s without one and then puts the start values back - perhaps
   during the step, while the runner was stalled), (2) the service's reset watch was read after the step, and (3) the
   card reads the tested value (the driver's table, as sysfs shows it). 1 = confirmed; 0 = not (why says what failed) */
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
    if ((j = gtune_find_pci(now, x->pci)) >= 0) vo = now->gpu[j].vo_mv;
    free(now);
    if (vo == GTN_NONE) { snprintf(why, n, "the card's voltage offset could not be read after the step"); return 0; }
    if (vo != v) { snprintf(why, n, "the card read %+d %s after the step, not the tested %+d %s", vo, x->a->unit, v, x->a->unit); return 0; }
    return 1;
}

#define GTR_LINE_MAX (1 << 20)       /* a line of the step test longer than this is dropped (its result is about 1 KB) */

/* one load run of the step test at value v (already set); fills in and judges *s */
static void run_step(gtr_ctx *x, int v, int seconds, int index, int total, int final, st_rec *s)
{
    char buf[24][64], *av[26], q2[700], *last = NULL, *lb, cwhy[300];
    size_t ll = 0, lcap = 8192;
    int pfd[2], pid, status = 0, reaped = 0, sig = 0, ex = -1, gone = 0, termed = 0, mine = 0, others = 0, unclear = 0, skipping = 0;
    long k0, svc_seen;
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
        snprintf(d2, sizeof d2, "the step test of an earlier step (process %d) does not end (stuck in the graphics driver): no second GPU Burnin beside it", x->stuck_pid);
        step_not_started(x, v, index, total, final, s, d2);
        return;
    }
    /* the reset watches of this step: the service's from its last good read (a reset since then counts for this step:
       the careful side), the kernel log's from now */
    x->svc_unread = 0;
    x->svc_restarted = 0;
    x->card_unread = 0;
    since = x->svc_last >= 0 ? x->svc_last_boot : boot_s();
    svc_seen = svc_poll(x);
    k0 = kw_count(x);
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
    in.stopped = termed == 3;
    in.session_lost = x->sess_lost;
    in.json = last;
    if (ex == 127 && !last) { in.exit_code = 12; }   /* the step test's program could not be started */
    bs_judge(&in, &out);
    if (out.verdict == BSV_PASS && !confirm_step(x, v, cwhy, sizeof cwhy)) {   /* a pass needs the session and the value confirmed */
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
    s->gflops = out.gflops;
    s->errors = out.errors;
    s->hot_c = out.hot_c;
    s->power_w = out.power_w;
    s->clock_mhz = out.clock_mhz;
    {
        char o1[40], o2[40];
        emit(x, final ? "final_result" : "step_result",
             ",\"value\":%d,\"index\":%d,\"total\":%d,\"verdict\":\"%s\",\"failure\":\"%s\",\"detail\":%s,\"seconds\":%.0f,\"gflops\":%.1f,\"errors\":%ld%s%s",
             v, index, total, s->verdict == BSV_PASS ? "pass" : s->verdict == BSV_FAIL ? "fail" : "none", s->failure, jq(q2, sizeof q2, s->detail),
             s->seconds, s->gflops, s->errors < 0 ? 0 : s->errors, oi(o1, sizeof o1, "hot_c", s->hot_c), oi(o2, sizeof o2, "power_w", s->power_w));
    }
    if (!x->o->events) {   /* "passed (65 s)", "FAILED: wrong results - 7 wrong results (12 s)" (3.0 triple check: no "passed: passed") */
        if (s->verdict == BSV_PASS) printf("  passed%s%s (%.0f s)\n", s->detail[0] ? " - " : "", s->detail, s->seconds);
        else printf("  %s: %s%s%s (%.0f s)\n", s->verdict == BSV_FAIL ? "FAILED" : "no verdict", bs_failure_words(s->failure), s->detail[0] ? " - " : "",
                    s->detail, s->seconds);
        fflush(stdout);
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
    int i, rc = 0, res_ok = 0, res_errno = 0, rec_errno = 0;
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
        fputs(",\"other_values_during_search\":{\"sclk_offset_mhz\":", f);
        if (x->start_v[GTV_SCLK] == GTN_NONE) fputs("null", f); else fprintf(f, "%d", x->start_v[GTV_SCLK]);
        j_i(f, "mclk_max_mhz", x->start_v[GTV_MCLK]); j_i(f, "power_limit_w", x->start_v[GTV_POWER]);
        fputc('}', f);
        fputs(",\"tier\":null", f);
        fprintf(f, ",\"checked\":%s,\"checked_by\":{", checked ? "true" : "false");
        fprintf(f, "\"test\":\"SRS GPU Burnin (%s)\",\"seconds_per_step\":%d,\"step\":%d,\"margin\":%d,\"final_check_s\":%d", x->o->backend, x->c.seconds,
                x->c.step, x->c.margin, checked ? x->c.final_s : 0);
        j_s(f, "final_check", final_result);
        fputc('}', f);
        j_i(f, "last_good", have_good ? last_good : BS_NONE);
        j_i(f, "first_fail", first_fail);
        j_s(f, "run_record", x->recp);
        fputs("}\n", f);
        if ((t = jb_close(&j))) { gtr_results_dir(d, sizeof d); if (!write_synced(x->resp, t)) res_ok = 1; else res_errno = errno; free(t); }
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
            fputc('}', f);
        }
        fputc(']', f);
        { int done = 0; for (i = 0; i < x->nrec; i++) done += !x->rec[i].final; fprintf(f, ",\"steps_done\":%d", done); }
        j_i(f, "last_good", have_good ? last_good : BS_NONE);
        j_i(f, "first_fail", first_fail);
        j_s(f, "ending", ending); j_s(f, "failure", failure);
        j_i(f, "suggestion", have_sug ? sug : BS_NONE);
        j_i(f, "partial_suggestion", have_part ? part : BS_NONE);   /* 7.s (d): after Stop or the temperature limit, NOT checked */
        fprintf(f, ",\"checked\":%s,\"card_returned\":%s", checked ? "true" : "false", x->returned ? "true" : "false");
        j_s(f, "final_check", final_result);
        j_s(f, "summary", summary);
        j_s(f, "kernel_watch", x->k ? "on (/dev/kmsg)" : x->kwhy);
        fprintf(f, ",\"service_watch\":%s", x->svc_listen ? "true" : "false");
        j_s(f, "events_log", x->evp); j_s(f, "text_log", x->logp);
        j_s(f, "result_file", res_ok ? x->resp : "");
        fputs("}\n", f);
        if ((t = jb_close(&j))) { if (write_synced(x->recp, t)) rc |= GTR_REC_FAILED, rec_errno = errno; free(t); }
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

static void card_values(const gtune_gpu *g, int v[GTV_N])
{
    v[GTV_VO] = g->vo_mv; v[GTV_SCLK] = g->sclk_off_mhz; v[GTV_MCLK] = g->mclk_max_mhz; v[GTV_POWER] = g->cap_w;
}

static int refuse(const char *why) { fprintf(stderr, "burner search: not started - %s\nNothing was changed.\n", why); return 2; }

/* which temperature GPU Burnin's limit compares: the hotspot (junction) when the card has that sensor, else the edge;
   with neither, the limit cannot stop a step (said plainly) */
static const char *temp_words(const gtune_gpu *g) { return g->junction_c >= 0 ? "hotspot (junction)" : g->edge_c >= 0 ? "edge" : "none"; }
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

int gtr_search(const gtr_opts *o)
{
    static gtr_ctx X;
    gtr_ctx *x = &X;
    const gtune_gpu *g;
    char why[1200], code[32], msg[1600], started[40], d[400], when[40] = "", q[1400], rrun[64] = "";
    int end_ok = 0, returned = 0, lockfd = -1, i, have_good = 0, last_good = BS_NONE, first_fail = BS_NONE, have_sug = 0, sug = BS_NONE, checked = 0,
        end_v[GTV_N], rc, have_part = 0, part = BS_NONE, running = 0, rpid = 0, keep_nomkdir = g_nomkdir, svc_last_try = 0;
    const char *ending = "completed", *failure = "";
    char final_result[200] = "none", summary[1200], end_sess[16] = "";
    const char *sess_word;
    int wr;
    struct sigaction sa;
    std_fds();
    memset(x, 0, sizeof *x);
    x->o = o;
    x->c = o->c;
    x->a = &bs_axes[o->c.axis];
    x->cur = BS_NONE;
    x->mark_v = BS_NONE;
    x->svc_last = -1;
    x->txt_fd = -1;
    x->grace_s = 30;
    x->quiet_ms = BS_QUIET_S * 1000;
    if (testing()) {
        const char *gs = getenv("SRS_TEST_SEARCH_GRACE_S"), *qm = getenv("SRS_TEST_SEARCH_QUIET_MS"), *ss = getenv("SRS_TEST_STEP_STUCK_S");
        if (gs && *gs) x->grace_s = atoi(gs);
        if (qm && *qm) x->quiet_ms = atoi(qm);
        if (ss && *ss) x->stuck_seam_s = atof(ss);
        /* a test runs the real step test only on a software renderer with a made-up kernel log */
        if (!(getenv("SRS_TEST_STEP_CMD") && *getenv("SRS_TEST_STEP_CMD")) &&
            !(getenv("SRS_GPU_SOFTWARE_ONLY") && !strcmp(getenv("SRS_GPU_SOFTWARE_ONLY"), "1") && getenv("SRS_TEST_KMSG")))
            return refuse("test mode: the real step test runs only with SRS_GPU_SOFTWARE_ONLY=1 and SRS_TEST_KMSG");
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
    } else if ((lockfd = lock_take(x->run, why, sizeof why)) < 0) return refuse(why);
#define BAIL(w) do { if (lockfd >= 0) { lock_text_clear(lockfd); close(lockfd); } free(x->st); g_nomkdir = keep_nomkdir; return refuse(w); } while (0)
    if (!(x->st = calloc(1, sizeof *x->st))) BAIL("out of memory");
    gtune_read(x->st, 0);
    x->idx = o->pci[0] ? gtune_find_pci(x->st, o->pci) : gtune_pick(x->st);
    if (x->idx < 0) BAIL(o->pci[0] ? "no graphics card at that PCI address" : "no graphics card found");
    g = &x->st->gpu[x->idx];
    snprintf(x->pci, sizeof x->pci, "%s", g->pci);
    snprintf(x->name, sizeof x->name, "%s", g->name);
    if (!gtune_can_write(x->st, x->idx, why, sizeof why)) BAIL(why);
    if (g->od != 1 || g->r_vo[0] == GTN_NONE || g->vo_mv == GTN_NONE) BAIL("this card's driver shows no voltage offset SRS can change");
    /* (the plan while a search runs: that search holds the card's session, and its automatic return is that search's) */
    if (!(o->plan_only && running) && (!strcmp(g->svc_session, "yours") || !strcmp(g->svc_session, "other") || !strcmp(g->svc_session, "returning")))
        BAIL(!strcmp(g->svc_session, "returning") ? "SRS's GPU service is putting this card back after an earlier session; wait for it" :
             "a tuning session holds this card (an SRS window's Try a setting, or another user). Close it first");
    if (x->st->lact.running && !(o->override_lact && g->svc_allow_lact))
        BAIL(o->override_lact ? "LACT is running and the administrator does not allow tests while it runs (allow_lact_override)"
                              : "LACT is running and controls this card. A search while LACT runs needs --override-lact (test anyway), "
                                "which the administrator must allow");
    if (!(o->plan_only && running) && strcmp(g->svc_auto_return, "yes") && !(o->override_lact && !strcmp(g->svc_auto_return, "test-anyway"))) {
        snprintf(why, sizeof why, "SRS's GPU service could not put this card back by itself if the search died (%s). A search needs that automatic "
                 "return, so it does not start. Go back to factory settings (or to values inside SRS's limits) first",
                 g->svc_auto_why[0] ? g->svc_auto_why : "no automatic return for this card now");
        BAIL(why);
    }
    card_values(g, x->start_v);
    x->b.driver_lo = g->r_vo[0];
    x->b.driver_hi = g->r_vo[1];
    x->b.floor = g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : BP_DEFAULT_FLOOR_MV;
    x->b.suggest_floor = g->svc_suggest_floor_mv != GTN_NONE ? g->svc_suggest_floor_mv : BP_SUGGESTED_FLOOR_MV;
    if (x->b.suggest_floor < BP_SUGGESTED_FLOOR_MV) x->b.suggest_floor = BP_SUGGESTED_FLOOR_MV;   /* a suggestion is never deeper than -110 mV */
    x->b.now = g->vo_mv;
    if (!o->plan_only) marker_to_note(x->pci, o->c.axis);   /* a marker no search holds (we hold the lock): a step that never finished */
    x->b.crash = BS_NONE;
    {   /* the note, and a marker left there (we hold the lock, or the plan with no search running): the more careful value */
        int v;
        if (crash_merged(x->pci, o->c.axis, o->plan_only ? !running : 1, &v, when, sizeof when, NULL)) x->b.crash = v;
    }
    if (bs_check(&x->c, &x->b, o->deep_ok, why, sizeof why)) BAIL(why);
    x->nval = bs_plan(&x->c, x->vals, BS_MAX_STEPS);
    if (x->nval <= 0) BAIL("there is no value to test");
    if (o->plan_only) {
        char v1[16], v2[16];
        printf("%s on %s (PCI %s)\n", x->a->title, x->name, x->pci);
        if (running) printf("  a search is running now (%s, process %d): the card is on that search's values. This plan is for the next search\n", rrun, rpid);
        printf("  values (%d): ", x->nval);
        for (i = 0; i < x->nval; i++) printf("%s%s", i ? ", " : "", sval(v1, sizeof v1, x->vals[i]));
        printf(" %s\n  per step: %d s of SRS GPU Burnin (%s), stop at the first failure\n", x->a->unit, x->c.seconds, o->backend);
        printf("  temperature limit: %s (a temperature stop ends the search without a verdict)\n", temp_limit(g, o->limit_c, why, sizeof why));
        printf("  the deepest value SRS's GPU service writes: %s %s; suggestions never past %s %s\n",
               sval(v1, sizeof v1, x->b.floor < x->b.driver_lo ? x->b.driver_lo : x->b.floor), x->a->unit, sval(v2, sizeof v2, x->b.suggest_floor), x->a->unit);
        if (x->b.crash != BS_NONE) printf("  a step at %s %s never finished in an earlier search (%s): this one stops above it\n", sval(v1, sizeof v1, x->b.crash), x->a->unit, when);
        printf("  suggestion: the deepest value that passed, %d %s back toward factory\n", x->c.margin, x->a->unit);
        if (x->c.final_s) printf("  final check: %d s of load at the suggestion, in %d s load / %d s pause cycles\n", x->c.final_s, x->c.final_on_s, x->c.final_off_s);
        else printf("  final check: none (the result will say \"not checked\")\n");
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
    if (probe_dir(gtr_results_dir(d, sizeof d), why, sizeof why)) NOFILES("%s: a result could not be kept", why);
    snprintf(x->resp, sizeof x->resp, "%s/%s.json", d, x->run);
    {
        int fd = open(x->evp, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0 && !(x->ev = fdopen(fd, "a"))) close(fd);
        if (!x->ev) NOFILES("the event log %s cannot be opened (%s)", x->evp, strerror(errno));
        x->txt_fd = open(x->logp, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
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
             "\"margin\":%d,\"final_s\":%d%s,\"kernel_watch\":%s,\"service_watch\":%s,\"now\":%d,\"limit_c\":%d,\"limit_temperature\":%s", x->a->id, x->pci,
             jq(q, sizeof q, x->name), vl ? vl : "", x->nval, x->c.seconds, x->c.start, x->c.stop, x->c.step, x->c.margin, x->c.final_s,
             oi(oc, sizeof oc, "crash", x->b.crash), x->k ? "\"on\"" : "\"off\"", x->svc_listen ? "true" : "false", x->b.now, o->limit_c,
             jq(qt, sizeof qt, temp_words(g)));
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
    /* the session: SRS's GPU service notes the start values and returns to them if this runner dies */
    if ((rc = gtune_session_begin(x->st, x->idx, &x->S, o->override_lact, 0))) {
        snprintf(why, sizeof why, "SRS's GPU service did not open a tuning session: %s%s%s", x->S.msg, x->S.code[0] ? " (" : "", x->S.code);
        if (x->S.code[0]) strncat(why, ")", sizeof why - strlen(why) - 1);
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
            say(x, "  SRS could not read the card's folder under /sys before the step at %+d %s, so it cannot tell whether the card is "
                   "still there: the search ends without a verdict", v, x->a->unit);
            break;
        }
        if (!cs) {   /* gone before the step: the last step's doing (test switch SRS_TEST_GONE_BEFORE=V: as if
                        the card were gone from the step at V on) */
            if (i) mark(x, x->vals[i - 1]);   /* the card was last set to that value and is not confirmed off it (review 3) */
            ending = "failure"; failure = "card-gone";
            first_fail = i ? x->vals[i - 1] : v;
            if (i && have_good && last_good == x->vals[i - 1]) { have_good = i >= 2; last_good = i >= 2 ? x->vals[i - 2] : BS_NONE; }
            break;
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
            else say(x, "  The marker for %+d %s stays: %s, so the card may not be on the value before (it is removed once the card is "
                        "confirmed back on its start values)", v, x->a->unit, !strcmp(code, "timeout") ? "SRS's GPU service did not answer" :
                     "SRS's GPU service had begun to write");
            emit(x, "step_result", ",\"value\":%d,\"index\":%d,\"total\":%d,\"verdict\":\"%s\",\"failure\":\"%s\",\"detail\":%s", v, i + 1, x->nval,
                 sr == 1 ? "limit" : "none", s->failure, jq(q, sizeof q, s->detail));
            say(x, "  %+d %s: %s - %s", v, x->a->unit, sr == 1 ? "refused by SRS's GPU service (a limit, not a failure)" :
                stopped ? "stopped before it was set (no verdict)" : !strcmp(s->failure, "session-ended") ? "not sent: the search's tuning session has ended (no verdict)" :
                "could not be set (no verdict)", s->detail);
            ending = sr == 1 ? "limit" : "no-verdict";
            failure = s->failure;
            break;
        }
        run_step(x, v, x->c.seconds, i + 1, x->nval, 0, s);
        x->nrec++;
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
    if (!strcmp(ending, "failure") && !g_stop && !x->svc_gone) quiet_wait(x, "after a failure nothing is written until the reset watches were quiet", 300);
    if (x->S.open && !x->sess_lost && !x->svc_gone && !g_stop && x->cur != BS_NONE && have_good && x->cur != last_good && card_present(x)) {
        int sr = set_value(x, last_good, code, sizeof code, msg, sizeof msg, 120);
        if (!sr) unmark(x);   /* confirmed off the failing value: on one that passed */
        emit(x, "step_back", ",\"value\":%d,\"ok\":%s,\"detail\":%s", last_good, sr ? "false" : "true", jq(q, sizeof q, sr ? msg : ""));
        if (sr) say(x, "Could not step back to %+d %s (%s); the session's return puts the start values back at the end", last_good, x->a->unit, msg);
        else say(x, "Stepped back to %+d %s, the last value that passed", last_good, x->a->unit);
    }
    /* ---- the suggestion and its final check */
    if (x->io_failed) snprintf(why, sizeof why, "%s, so the search suggests nothing", x->io_why);   /* (3.0 triple check) */
    else if (!strcmp(ending, "failure") || !strcmp(ending, "limit") || !strcmp(ending, "completed"))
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
    if (have_sug && x->c.final_s > 0 && !g_stop && !x->sess_lost && !x->svc_gone && x->S.open && card_present(x)) {
        int done = 0, cyc = 0, total = (x->c.final_s + x->c.final_on_s - 1) / x->c.final_on_s, fresh = x->mark_v == BS_NONE, sr;
        snprintf(final_result, sizeof final_result, "not finished");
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
                done += on;
                if (done < x->c.final_s && x->c.final_off_s > 0) {   /* the pause: the clocks change, a known moment for hangs */
                    double t0 = mono_s(), last_svc = t0, since = x->svc_last >= 0 ? x->svc_last_boot : boot_s();
                    long k0 = kw_count(x), seen = 0;
                    int bad = 0;
                    x->svc_restarted = 0;
                    x->svc_unread = 0;
                    while (mono_s() - t0 < x->c.final_off_s && !g_stop && !x->svc_gone) {
                        heartbeat(x);
                        if (mono_s() - last_svc >= 2) { last_svc = mono_s(); seen += svc_poll(x); }   /* every 2 s, as during a step */
                        if (kw_count(x) > k0 || seen > 0 || x->svc_restarted || !card_present(x)) { bad = 1; break; }
                        nap_ms(250);
                    }
                    seen += svc_poll(x);
                    if (!bad && (seen > 0 || x->svc_restarted || x->svc_gone)) bad = 1;
                    if (bad) {   /* judged by the same rules, in the same order, as a step (3.0 phase 6 review 3) */
                        bs_step_in in;
                        bs_step_out out;
                        int mine = 0, others = 0, unclear = 0;
                        memset(&in, 0, sizeof in);
                        svc_attribute(x, seen, since, &mine, &others, &unclear);
                        in.pause = 1;
                        in.card_gone = !card_state(x->pci);
                        in.card_unknown = card_state(x->pci) < 0;
                        in.kmsg_events = (int)(kw_count(x) - k0);
                        in.svc_resets = mine;
                        in.svc_other = others;
                        in.svc_unclear = unclear;
                        in.svc_restarted = x->svc_restarted;
                        in.svc_gone = x->svc_gone;
                        bs_judge(&in, &out);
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
                snprintf(why, sizeof why, "the final check of %+d %s failed (%s), so the search suggests nothing", sug, x->a->unit, bs_failure_words(lf->failure));
                quiet_wait(x, "after a failure nothing is written until the reset watches were quiet", 300);
            } else if (lf && (!strcmp(lf->failure, "unknown-card-reset") || !strcmp(lf->failure, "service-restarted"))) {
                /* the owner's decision (design 7.r, 2026-11-25): a reset SRS cannot rule out as this card's, or a restart of
                   the service that may have hidden one, during the final check WITHDRAWS the suggestion */
                int reset = !strcmp(lf->failure, "unknown-card-reset");
                snprintf(final_result, sizeof final_result, "ended without a verdict after %d s: %s - the suggestion is withdrawn", done, bs_failure_words(lf->failure));
                have_sug = 0;
                snprintf(why, sizeof why, "the final check of %+d %s ended without a verdict (%s): %s, so the search suggests nothing", sug, x->a->unit,
                         bs_failure_words(lf->failure), reset ? "SRS cannot rule out that the reset was this card's" :
                         "SRS's GPU service restarted, so a reset of this card could have been missed");
                say(x, "The final check of %+d %s ended without a verdict (%s). The suggestion is withdrawn: %s.", sug, x->a->unit,
                    bs_failure_words(lf->failure), reset ? "SRS cannot rule out that the reset was this card's" :
                    "SRS's GPU service restarted, so a reset of this card could have been missed");
                if (reset) quiet_wait(x, "after a GPU reset nothing is written until the reset watches were quiet", 300);
            } else {
                if (lf && lf->verdict == BSV_PASS) unmark(x);   /* stopped between two loads */
                snprintf(final_result, sizeof final_result, "not finished after %d s (%s)", done, lf ? bs_failure_words(lf->failure) : "stopped");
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
            snprintf(why, sizeof why, "the search %s before the final check of %+d %s passed, so it suggests nothing",
                     temp ? "reached the temperature limit" : stop ? "was stopped" : x->svc_gone ? "lost SRS's GPU service" :
                     "lost its tuning session", sug, x->a->unit);
            /* the steps' own ending stays when they found a failure; otherwise the search ended without a verdict */
            if (strcmp(ending, "failure")) { ending = "no-verdict"; failure = temp ? "temperature-limit" : stop ? "stopped" : x->svc_gone ? "service-gone" : "session-ended"; }
        }
    }
    /* ---- the end: the session's start values back. A service found gone gets one last try (3.0 phase 6 review 3): when
       it runs again (restarted, or started by its socket), it can still put the card back */
    if (x->svc_gone && x->S.open && !x->sess_lost) { svc_last_try = 1; x->svc_gone = 0; }
    if (x->S.open && !x->sess_lost && !x->svc_gone) {
        int er = gtune_session_end(x->st, &x->S, 1), oc = 1;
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
        else if (er) say(x, "SRS's GPU service did not confirm the return to the start values (%s). While it runs, it puts them back by itself "
                            "once this search has ended (about 20 s, then its quiet wait)", x->S.msg);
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
    /* is the card back on its start values? The session's return said so, and the card reads them (each value known) */
    returned = end_ok && end_v[GTV_VO] != GTN_NONE && end_v[GTV_VO] == x->start_v[GTV_VO] &&
               (x->start_v[GTV_SCLK] == GTN_NONE || end_v[GTV_SCLK] == x->start_v[GTV_SCLK]) &&
               (x->start_v[GTV_MCLK] == GTN_NONE || end_v[GTV_MCLK] == x->start_v[GTV_MCLK]);
    if (returned) unmark(x);   /* confirmed back: no step is left unfinished */
    /* not confirmed back, but the search did end: the marker says how, so its note does not claim a lock-up (review 3) */
    else if (x->mark_v != BS_NONE && marker_write(x->pci, (int)(x->a - bs_axes), x->mark_v, x->mark_when, g_stop ? GTR_ENDED_STOPPED : GTR_ENDED_UNCONFIRMED))
        say(x, "Warning: the step marker could not be updated (%s): it still says that the step at %+d %s never finished", strerror(errno), x->mark_v, x->a->unit);
    if (!have_sug) snprintf(summary, sizeof summary, "no suggestion: %s", why);
    if (have_sug) {
        char b2[100] = "";
        if (have_good) { char b3[16]; snprintf(b2, sizeof b2, "deepest value that passed %s %s", sval(b3, sizeof b3, last_good), x->a->unit); }
        snprintf(summary, sizeof summary, "suggested %+d %s (%s); %s; %s", sug, x->a->unit, checked ? "checked" : "not checked", b2,
                 !strcmp(ending, "failure") ? "ended at the first failure" : !strcmp(ending, "limit") ? "ended at a limit of SRS's GPU service" : "every value passed");
    }
    if (have_part) {
        size_t l = strlen(summary);
        char b3[16];
        snprintf(summary + l, sizeof summary - l, "; partial suggestion %+d %s (partial - not checked by the final check: the search did not finish; "
                 "deepest value that passed %s %s)", part, x->a->unit, sval(b3, sizeof b3, last_good), x->a->unit);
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
        char o1[40], o2[40], o3[40], o4[40], o5[48];
        emit(x, "search_end", ",\"ending\":\"%s\",\"failure\":\"%s\"%s%s%s,\"checked\":%s,\"returned\":%s,\"service_gone\":%s,\"card_session\":\"%s\",\"text\":%s%s%s",
             ending, failure,
             oi(o1, sizeof o1, "last_good", have_good ? last_good : BS_NONE), oi(o2, sizeof o2, "suggestion", have_sug ? sug : BS_NONE),
             oi(o5, sizeof o5, "partial_suggestion", have_part ? part : BS_NONE), checked ? "true" : "false", returned ? "true" : "false",
             x->svc_gone ? "true" : "false", x->svc_gone ? "none" : sess_word,
             jq(q, sizeof q, summary), oi(o3, sizeof o3, "start_value", x->start_v[GTV_VO] == GTN_NONE ? BS_NONE : x->start_v[GTV_VO]),
             oi(o4, sizeof o4, "end_value", end_v[GTV_VO] == GTN_NONE ? BS_NONE : end_v[GTV_VO]));
    }
    if (!o->events) {
        printf("\nResult: %s\n", summary);
        printf("Final check: %s\n", final_result);
        if (have_part) printf("Partial suggestion: %+d %s - PARTIAL, not checked by the final check (the search did not finish).\n", part, x->a->unit);
        if (end_v[GTV_VO] != GTN_NONE) { char b1[16], b2[16]; printf("The card reads %s %s now (%s %s when the search began).\n", sval(b1, sizeof b1, end_v[GTV_VO]), x->a->unit,
                                                                     sval(b2, sizeof b2, x->start_v[GTV_VO]), x->a->unit); }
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
            if (r[i].have_good) fprintf(f, ",\"last_good\":%d", r[i].last_good); else fputs(",\"last_good\":null", f);
            if (r[i].have_suggestion) fprintf(f, ",\"suggestion\":%d", r[i].suggestion); else fputs(",\"suggestion\":null", f);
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
        char d[400];
        fprintf(f, "%-19s  %-10s  %-12s  %-15s  %s\n", "Started", "Search", "Card", "Range", "Result");
        for (i = 0; i < n; i++) {
            char range[40];
            snprintf(range, sizeof range, "%+d .. %+d mV", r[i].start, r[i].stop);
            fprintf(f, "%-19.19s  %-10s  %-12s  %-15s  %s\n", r[i].started, r[i].kind, r[i].card, range, r[i].summary);
        }
        fprintf(f, "\nRun records and logs: %s\n", gtr_runs_dir(d, sizeof d));
    }
    free(r);
    return 0;
}
