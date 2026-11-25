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
#include <stdlib.h>
#include <string.h>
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
    int fd, rc = 0;
    size_t l = strlen(body), o = 0;
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if ((fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600)) < 0) return -1;
    while (o < l) { ssize_t w = write(fd, body + o, l - o); if (w <= 0) { if (errno == EINTR) continue; rc = -1; break; } o += (size_t)w; }
    if (!rc && fsync(fd)) rc = -1;
    close(fd);
    if (rc || rename(tmp, path)) { unlink(tmp); return -1; }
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

int gtr_stop(void)
{
    int pid;
    char run[64];
    if (!gtr_running(&pid, run, sizeof run) || pid <= 1) return -1;
    return kill(pid, SIGTERM) ? -1 : 0;
}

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

static int note_read(const char *path, int axis, int *value, char *when, size_t wn)
{
    char *t = slurp(path, 4096), ax[24] = "";
    int ok = 0, v;
    if (wn) when[0] = 0;
    if (!t) return 0;
    if (tj_text(tj_key(t, "axis"), ax, sizeof ax) && (axis < 0 || !strcmp(ax, bs_axes[axis].id)) && tj_num(tj_key(t, "value"), &v)) {
        *value = v;
        if (wn) tj_text(tj_key(t, "started"), when, wn);
        ok = 1;
    }
    free(t);
    return ok;
}

int gtr_crash_get(const char *pci, int axis, int *value, char *when, size_t wn)
{
    char p[500];
    int rc = 0, keep = g_nomkdir;
    if (!pci || !*pci || axis < 0 || axis >= BS_AX_N) return 0;
    g_nomkdir = 1;   /* only reads */
    if (note_read(crash_path(pci, axis, p, sizeof p), axis, value, when, wn)) rc = 1;
    /* a marker that no running search holds is a step that never finished, too */
    else if (!gtr_running(NULL, NULL, 0) && note_read(marker_path(pci, p, sizeof p), axis, value, when, wn)) rc = 1;
    g_nomkdir = keep;
    return rc;
}

int gtr_crash_forget(const char *pci, int axis)
{
    char p[500];
    int rc = 0;
    if (!pci || !*pci || axis < 0 || axis >= BS_AX_N) return -1;
    if (unlink(crash_path(pci, axis, p, sizeof p)) && errno != ENOENT) rc = -1;
    if (!gtr_running(NULL, NULL, 0) && unlink(marker_path(pci, p, sizeof p)) && errno != ENOENT) rc = -1;
    return rc;
}

/* at the start of a search (holding the lock): a marker left behind becomes the card's note. The shallower of the two
   values is kept - the more careful one */
static void marker_to_note(const char *pci, int axis)
{
    char mp[500], cp[500], when[40], body[400];
    int v, old;
    const bs_axis *a = &bs_axes[axis];
    if (!note_read(marker_path(pci, mp, sizeof mp), axis, &v, when, sizeof when)) { unlink(mp); return; }
    if (note_read(crash_path(pci, axis, cp, sizeof cp), axis, &old, NULL, 0) && (long long)(old - v) * a->dir < 0) v = old;
    snprintf(body, sizeof body, "{\"format\":\"srs-burner-crash\",\"axis\":\"%s\",\"card\":\"%s\",\"value\":%d,\"started\":\"%s\"}\n", a->id, pci, v, when);
    if (!write_synced(cp, body)) unlink(mp);
}

static int marker_write(const char *pci, int axis, int value)
{
    char p[500], when[40], body[400];
    now_iso(when, sizeof when);
    snprintf(body, sizeof body, "{\"format\":\"srs-burner-step\",\"axis\":\"%s\",\"card\":\"%s\",\"value\":%d,\"started\":\"%s\",\"pid\":%d}\n",
             bs_axes[axis].id, pci, value, when, (int)getpid());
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
} gtr_ctx;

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
    if (x->ev) { fputs(line, x->ev); fflush(x->ev); }
    if (x->o->events) { fputs(line, stdout); fflush(stdout); }
    free(line);
}
/* a string field for emit's format: built with srs_json_str (always valid JSON) */
static const char *jq(char *b, size_t n, const char *s)
{
    jbuf j;
    FILE *f = jb_open(&j);
    char *t;
    b[0] = 0;
    if (!f) return "\"\"";
    srs_json_str(f, s);
    if ((t = jb_close(&j))) { snprintf(b, n, "%s", t); free(t); }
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

static void heartbeat(gtr_ctx *x)
{
    if (!x->S.open || mono_s() - x->last_hb < 5) return;
    x->last_hb = mono_s();
    if (gtune_session_heartbeat(x->st, &x->S) == 1) x->sess_lost = 1;   /* the service ended it: it returns by itself */
}

/* is the card still in the system (its folder under /sys/class/drm names this PCI address) */
static int card_present(const char *pci)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    char d[400], p[600], *t;
    DIR *dd;
    struct dirent *de;
    int hit = 0;
    snprintf(d, sizeof d, "%s/sys/class/drm", r && *r == '/' ? r : "");
    if (!(dd = opendir(d))) return 0;
    while (!hit && (de = readdir(dd))) {
        if (strncmp(de->d_name, "card", 4) || strchr(de->d_name, '-')) continue;
        snprintf(p, sizeof p, "%s/%s/device/uevent", d, de->d_name);
        if ((t = slurp(p, 4096))) {
            char *s = strstr(t, "PCI_SLOT_NAME=");
            if (s && !strncasecmp(s + 14, pci, strlen(pci))) hit = 1;
            free(t);
        }
    }
    closedir(dd);
    return hit;
}

static int kw_count(gtr_ctx *x)
{
    const kw_event *ev;
    int i, n, c = 0;
    if (!x->k) return 0;
    kw_poll(x->k);
    n = kw_events(x->k, &ev);
    for (i = 0; i < n; i++) c += kw_event_for(&ev[i], x->pci);
    return c;
}

static long svc_resets(gtr_ctx *x)
{
    long r = -1;
    gtune_svc_watch(x->st, &r, NULL);
    return r;
}

/* wait until both reset watches were quiet for the quiet time (at most max_s); the heartbeat goes on */
static void quiet_wait(gtr_ctx *x, const char *why, int max_s)
{
    double t0 = mono_s(), last = mono_s();
    long r0 = svc_resets(x), r;
    int k0 = kw_count(x), k, shown = 0;
    char q[400];
    while (mono_s() - t0 < max_s) {
        if (!shown) { emit(x, "quiet_wait", ",\"seconds\":%d,\"text\":%s", x->quiet_ms / 1000, jq(q, sizeof q, why)); shown = 1; }
        heartbeat(x);
        r = svc_resets(x);
        k = kw_count(x);
        if ((r >= 0 && r != r0) || k != k0) { r0 = r; k0 = k; last = mono_s(); }
        if ((mono_s() - last) * 1000 >= x->quiet_ms) return;
        nap_ms(200);
    }
}

/* a refusal because of a limit (the floor, the driver's range, the ceiling): the search reached its end, not a failure */
static int limit_code(const char *c) { return !strcmp(c, "below-floor") || !strcmp(c, "out-of-range") || !strcmp(c, "above-ceiling"); }

/* set the axis to v through SRS's GPU service (its planner and all its checks), in the search's session. 0 = set; 1 =
   refused because of a limit (code); -1 = failed or refused for another reason (code, msg) */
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
        int rc = gtune_plan_check(x->st, x->idx, &w, c2, sizeof c2, m2, sizeof m2);
        if (rc == 1 && strcmp(c2, "lact-running")) {   /* SRS checks first: a value the service would refuse is not sent */
            snprintf(code, cn, "%s", c2);
            snprintf(msg, mn, "%s", m2);
            return limit_code(c2) ? 1 : -1;
        }
        rc = gtune_send(x->st, x->idx, &w, x->S.open ? x->S.token : NULL, &r);
        if (!rc) { x->cur = v; code[0] = 0; msg[0] = 0; return 0; }
        snprintf(code, cn, "%s", r.code);
        snprintf(msg, mn, "%s", r.error);
        if ((!strcmp(r.code, "reset-wait") || !strcmp(r.code, "busy")) && mono_s() - t0 < retry_s) { heartbeat(x); nap_ms(2000); continue; }
        if (r.unknown) x->cur = BS_NONE;   /* sent, no answer: SRS cannot say what the card has now */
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

/* one load run of the step test at value v (already set); fills in and judges *s */
static void run_step(gtr_ctx *x, int v, int seconds, int index, int total, int final, st_rec *s)
{
    char buf[24][64], *av[26], line[8192], q[400], q2[700], *last = NULL;
    size_t ll = 0;
    int pfd[2], pid, status = 0, reaped = 0, sig = 0, ex = -1, k0 = kw_count(x), gone = 0, termed = 0;
    long r0 = svc_resets(x), r;
    double t0 = mono_s(), deadline = t0 + seconds + 5 + x->grace_s, last_card = 0, last_svc = 0, killed_at = 0;
    bs_step_in in;
    bs_step_out out;
    memset(s, 0, sizeof *s);
    s->value = v;
    s->seconds_planned = seconds;
    s->final = final;
    emit(x, final ? "final_check" : "step_start", ",\"value\":%d,\"index\":%d,\"total\":%d,\"seconds\":%d", v, index, total, seconds);
    if (!x->o->events) { char b1[16]; printf("%s %d of %d: %s %s, %d s of GPU Burnin ...\n", final ? "Final check, load" : "Step", index, total, sval(b1, sizeof b1, v), x->a->unit, seconds); fflush(stdout); }
    step_argv(x, seconds, av, buf);
    if (pipe2(pfd, O_CLOEXEC)) { s->verdict = BSV_NOVERDICT; snprintf(s->failure, sizeof s->failure, "not-started"); snprintf(s->detail, sizeof s->detail, "no pipe: %s", strerror(errno)); return; }
    if ((pid = fork()) < 0) { close(pfd[0]); close(pfd[1]); s->verdict = BSV_NOVERDICT; snprintf(s->failure, sizeof s->failure, "not-started"); return; }
    if (pid == 0) {
        char sv[24];
        int nul = open("/dev/null", O_RDONLY);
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
        if (!reaped && waitpid(pid, &status, WNOHANG) == pid) reaped = 1;
        if (poll(&p, 1, 200) > 0) {
            ssize_t got;
            while ((got = read(pfd[0], line + ll, sizeof line - 1 - ll)) > 0) {
                char *nl;
                ll += (size_t)got;
                line[ll] = 0;
                while ((nl = memchr(line, '\n', ll))) {
                    *nl = 0;
                    if (strstr(line, "\"event\":\"sample\"")) {
                        double t = -1, gf = -1;
                        int e = 0, hc = BS_NONE, pw = BS_NONE, ck = BS_NONE, xx;
                        const char *tv = tj_key(line, "t_s"), *gv = tj_key(line, "gflops");
                        if (tv) tj_decimal(tj_ws(tv), &t);
                        if (gv) tj_decimal(tj_ws(gv), &gf);
                        tj_num(tj_key(line, "errors"), &e);
                        if (tj_num(tj_key(line, "junction_c"), &xx)) hc = xx;
                        if (tj_num(tj_key(line, "edge_c"), &xx) && (hc == BS_NONE || xx > hc)) hc = xx;
                        if (tj_num(tj_key(line, "power_w"), &xx)) pw = xx;
                        if (tj_num(tj_key(line, "clock_mhz"), &xx)) ck = xx;
                        char o1[40], o2[40], o3[40];
                        emit(x, "sample", ",\"value\":%d,\"step_t_s\":%.1f,\"gflops\":%.1f,\"errors\":%d%s%s%s", v, t, gf, e == TJ_NONE ? 0 : e,
                             oi(o1, sizeof o1, "hot_c", hc), oi(o2, sizeof o2, "power_w", pw), oi(o3, sizeof o3, "clock_mhz", ck));
                    } else if (strstr(line, "\"tool\"")) { free(last); last = strdup(line); }
                    memmove(line, nl + 1, ll - (size_t)(nl + 1 - line));
                    ll -= (size_t)(nl + 1 - line);
                    line[ll] = 0;
                }
                if (ll >= sizeof line - 1) ll = 0;   /* one line far too long: dropped */
            }
            if (got == 0 && reaped) break;
            if (got == 0) nap_ms(100);   /* the pipe is closed but the child still runs: do not spin */
        } else if (reaped) {
            /* the child is gone and the pipe has nothing more for now: read once more, then stop */
            ssize_t got = read(pfd[0], line + ll, sizeof line - 1 - ll);
            if (got <= 0) break;
            ll += (size_t)got;
            line[ll] = 0;
            continue;
        }
        now = mono_s();
        heartbeat(x);
        if (x->sess_lost && !termed) { kill(-pid, SIGTERM); termed = 1; killed_at = now; }
        if (now - last_card >= 1) {
            last_card = now;
            if (!card_present(x->pci) && !gone) { gone = 1; if (!termed) { kill(-pid, SIGTERM); termed = 1; killed_at = now; } }
        }
        if (now - last_svc >= 2) {
            last_svc = now;
            r = svc_resets(x);
            if (r >= 0 && r0 >= 0 && r > r0 && !termed) { kill(-pid, SIGTERM); termed = 1; killed_at = now; }   /* the step failed already */
        }
        if (kw_count(x) > k0 && !termed) { kill(-pid, SIGTERM); termed = 1; killed_at = now; }
        if (g_stop && !termed) { kill(-pid, SIGTERM); termed = 3; killed_at = now; }
        if (now > deadline && !termed) { kill(-pid, SIGTERM); termed = 2; killed_at = now; }
        if (termed && !reaped && now - killed_at > 5) kill(-pid, SIGKILL);
        if (termed && !reaped && now - killed_at > 15) break;   /* it does not end (stuck in the driver): judged without it */
    }
    close(pfd[0]);
    if (!reaped && waitpid(pid, &status, WNOHANG) == pid) reaped = 1;
    if (reaped) {
        if (WIFEXITED(status)) ex = WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) sig = WTERMSIG(status);
    }
    memset(&in, 0, sizeof in);
    in.timed_out = termed == 2 || !reaped;
    in.exit_code = ex;
    in.signal = sig;
    in.card_gone = gone || !card_present(x->pci);
    r = svc_resets(x);
    in.svc_resets = r >= 0 && r0 >= 0 && r > r0 ? (int)(r - r0) : 0;
    in.kmsg_events = kw_count(x) - k0;
    in.stopped = termed == 3;
    in.session_lost = x->sess_lost;
    in.json = last;
    if (ex == 127 && !last) { in.exit_code = 12; }   /* the step test's program could not be started */
    bs_judge(&in, &out);
    free(last);
    s->verdict = out.verdict;
    snprintf(s->failure, sizeof s->failure, "%s", out.failure);
    snprintf(s->detail, sizeof s->detail, "%s", ex == 127 && !in.json ? "the step test's program could not be started" : out.detail);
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
    if (!x->o->events) {
        printf("  %s: %s%s%s (%.0f s)\n", s->verdict == BSV_PASS ? "passed" : s->verdict == BSV_FAIL ? "FAILED" : "no verdict",
               bs_failure_words(s->failure), s->detail[0] ? " - " : "", s->detail, s->seconds);
        fflush(stdout);
    }
    (void)q;
}

/* "key":{"voltage_offset_mv":..,"sclk_offset_mhz":..,"mclk_max_mhz":..,"power_limit_w":..}, null for a value not known */
static void vals_json(FILE *f, const char *key, const int v[GTV_N])
{
    fprintf(f, ",\"%s\":{\"voltage_offset_mv\":", key);
    if (v[GTV_VO] == GTN_NONE) fputs("null", f); else fprintf(f, "%d", v[GTV_VO]);
    j_i(f, "sclk_offset_mhz", v[GTV_SCLK]); j_i(f, "mclk_max_mhz", v[GTV_MCLK]); j_i(f, "power_limit_w", v[GTV_POWER]);
    fputc('}', f);
}

/* the run record (history) and, with a suggestion, the result record that phase 7's profiles import */
static void write_records(gtr_ctx *x, const char *started, const char *ending, const char *failure, int have_good, int last_good,
                          int first_fail, int have_sug, int sug, int checked, const char *final_result, const char *summary,
                          const int end_v[GTV_N])
{
    jbuf j;
    FILE *f;
    char *t, fin[40], d[400];
    int i;
    const gtune_gpu *g = &x->st->gpu[x->idx];
    now_iso(fin, sizeof fin);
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
        fprintf(f, ",\"checked\":%s,\"card_returned\":%s", checked ? "true" : "false", x->returned ? "true" : "false");
        j_s(f, "final_check", final_result);
        j_s(f, "summary", summary);
        j_s(f, "kernel_watch", x->k ? "on (/dev/kmsg)" : x->kwhy);
        fprintf(f, ",\"service_watch\":%s", x->svc_listen ? "true" : "false");
        j_s(f, "events_log", x->evp); j_s(f, "text_log", x->logp);
        j_s(f, "result_file", have_sug ? x->resp : "");
        fputs("}\n", f);
        if ((t = jb_close(&j))) { write_synced(x->recp, t); free(t); }
    }
    if (!have_sug || !(f = jb_open(&j))) return;
    /* the result record: what phase 7's profile store imports (format srs-burner-result 1) */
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
    if ((t = jb_close(&j))) { gtr_results_dir(d, sizeof d); write_synced(x->resp, t); free(t); }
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

int gtr_search(const gtr_opts *o)
{
    static gtr_ctx X;
    gtr_ctx *x = &X;
    const gtune_gpu *g;
    char why[1200], code[32], msg[1600], started[40], d[400], when[40] = "", when2[40], q[1400];
    int v2;
    int end_ok = 0, returned = 0, lockfd, i, have_good = 0, last_good = BS_NONE, first_fail = BS_NONE, have_sug = 0, sug = BS_NONE, checked = 0, end_v[GTV_N], rc;
    const char *ending = "completed", *failure = "";
    char final_result[200] = "none", summary[600];
    struct sigaction sa;
    memset(x, 0, sizeof *x);
    x->o = o;
    x->c = o->c;
    x->a = &bs_axes[o->c.axis];
    x->cur = BS_NONE;
    x->txt_fd = -1;
    x->grace_s = 30;
    x->quiet_ms = BS_QUIET_S * 1000;
    if (testing()) {
        const char *gs = getenv("SRS_TEST_SEARCH_GRACE_S"), *qm = getenv("SRS_TEST_SEARCH_QUIET_MS");
        if (gs && *gs) x->grace_s = atoi(gs);
        if (qm && *qm) x->quiet_ms = atoi(qm);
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
    if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) return refuse("you have not accepted the GPU tuning agreement yet (sysreport-search burner agree)");
    if ((lockfd = lock_take(x->run, why, sizeof why)) < 0) return refuse(why);
    if (!(x->st = calloc(1, sizeof *x->st))) { close(lockfd); return refuse("out of memory"); }
    gtune_read(x->st, 0);
    x->idx = o->pci[0] ? gtune_find_pci(x->st, o->pci) : gtune_pick(x->st);
    if (x->idx < 0) { close(lockfd); free(x->st); return refuse(o->pci[0] ? "no graphics card at that PCI address" : "no graphics card found"); }
    g = &x->st->gpu[x->idx];
    snprintf(x->pci, sizeof x->pci, "%s", g->pci);
    snprintf(x->name, sizeof x->name, "%s", g->name);
    if (!gtune_can_write(x->st, x->idx, why, sizeof why)) { close(lockfd); free(x->st); return refuse(why); }
    if (g->od != 1 || g->r_vo[0] == GTN_NONE || g->vo_mv == GTN_NONE) { close(lockfd); free(x->st); return refuse("this card's driver shows no voltage offset SRS can change"); }
    if (!strcmp(g->svc_session, "yours") || !strcmp(g->svc_session, "other") || !strcmp(g->svc_session, "returning")) {
        close(lockfd);
        free(x->st);
        return refuse(!strcmp(g->svc_session, "returning") ? "SRS's GPU service is putting this card back after an earlier session; wait for it" :
                      "a tuning session holds this card (an SRS window's Try a setting, or another user). Close it first");
    }
    if (x->st->lact.running && !(o->override_lact && g->svc_allow_lact)) {
        close(lockfd);
        free(x->st);
        return refuse(o->override_lact ? "LACT is running and the administrator does not allow tests while it runs (allow_lact_override)"
                                       : "LACT is running and controls this card. A search while LACT runs needs --override-lact (test anyway), "
                                         "which the administrator must allow");
    }
    if (strcmp(g->svc_auto_return, "yes") && !(o->override_lact && !strcmp(g->svc_auto_return, "test-anyway"))) {
        snprintf(why, sizeof why, "SRS's GPU service could not put this card back by itself if the search died (%s). A search needs that automatic "
                 "return, so it does not start. Go back to factory settings (or to values inside SRS's limits) first",
                 g->svc_auto_why[0] ? g->svc_auto_why : "no automatic return for this card now");
        close(lockfd);
        free(x->st);
        return refuse(why);
    }
    card_values(g, x->start_v);
    x->b.driver_lo = g->r_vo[0];
    x->b.driver_hi = g->r_vo[1];
    x->b.floor = g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : BP_DEFAULT_FLOOR_MV;
    x->b.suggest_floor = g->svc_suggest_floor_mv != GTN_NONE ? g->svc_suggest_floor_mv : BP_SUGGESTED_FLOOR_MV;
    x->b.now = g->vo_mv;
    if (!o->plan_only) marker_to_note(x->pci, o->c.axis);   /* a marker no search holds (we hold the lock): a step that never finished
                                                              (the plan only reads it, through gtr_crash_get) */
    x->b.crash = BS_NONE;
    {   /* we hold the lock, so a marker left there is a step that never finished (gtr_crash_get would skip it: "a search runs") */
        char cp[500], mp[500];
        int keep = g_nomkdir;
        g_nomkdir = 1;
        crash_path(x->pci, o->c.axis, cp, sizeof cp);
        marker_path(x->pci, mp, sizeof mp);
        g_nomkdir = keep;
        if (note_read(cp, o->c.axis, &i, when, sizeof when)) x->b.crash = i;
        if (note_read(mp, o->c.axis, &v2, when2, sizeof when2) && (x->b.crash == BS_NONE || (long long)(x->b.crash - v2) * x->a->dir < 0)) {
            x->b.crash = v2;   /* the shallower of the two: the more careful */
            snprintf(when, sizeof when, "%s", when2);
        }
    }
    if (bs_check(&x->c, &x->b, o->deep_ok, why, sizeof why)) { close(lockfd); free(x->st); return refuse(why); }
    x->nval = bs_plan(&x->c, x->vals, BS_MAX_STEPS);
    if (x->nval <= 0) { close(lockfd); free(x->st); return refuse("there is no value to test"); }
    if (o->plan_only) {
        char v1[16], v2[16];
        printf("%s on %s (PCI %s)\n", x->a->title, x->name, x->pci);
        printf("  values (%d): ", x->nval);
        for (i = 0; i < x->nval; i++) printf("%s%s", i ? ", " : "", sval(v1, sizeof v1, x->vals[i]));
        printf(" %s\n  per step: %d s of SRS GPU Burnin (%s), stop at the first failure\n", x->a->unit, x->c.seconds, o->backend);
        printf("  the deepest value SRS's GPU service writes: %s %s; suggestions never past %s %s\n",
               sval(v1, sizeof v1, x->b.floor < x->b.driver_lo ? x->b.driver_lo : x->b.floor), x->a->unit, sval(v2, sizeof v2, x->b.suggest_floor), x->a->unit);
        if (x->b.crash != BS_NONE) printf("  a step at %s %s never finished in an earlier search (%s): this one stops above it\n", sval(v1, sizeof v1, x->b.crash), x->a->unit, when);
        printf("  suggestion: the deepest value that passed, %d %s back toward factory\n", x->c.margin, x->a->unit);
        if (x->c.final_s) printf("  final check: %d s of load at the suggestion, in %d s load / %d s pause cycles\n", x->c.final_s, x->c.final_on_s, x->c.final_off_s);
        else printf("  final check: none (the result will say \"not checked\")\n");
        printf("  at most %d s of GPU load (%d min); the card ends on the values it has now\n", x->nval * x->c.seconds + x->c.final_s,
               (x->nval * x->c.seconds + x->c.final_s + 59) / 60);
        printf("Nothing was changed.\n");
        close(lockfd);
        free(x->st);
        return 0;
    }
    /* the files of this run */
    gtr_runs_dir(d, sizeof d);
    snprintf(x->evp, sizeof x->evp, "%s/%s.jsonl", d, x->run);
    snprintf(x->logp, sizeof x->logp, "%s/%s.log", d, x->run);
    snprintf(x->recp, sizeof x->recp, "%s/%s.json", d, x->run);
    snprintf(x->resp, sizeof x->resp, "%s/%s.json", gtr_results_dir(d, sizeof d), x->run);
    {
        int fd = open(x->evp, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0) x->ev = fdopen(fd, "a");
        x->txt_fd = open(x->logp, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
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
    svc_resets(x);
    gtune_svc_watch(x->st, &(long){ 0 }, &x->svc_listen);
    {
        jbuf j;
        FILE *f = jb_open(&j);
        char *vl, oc[40];
        if (f) { for (i = 0; i < x->nval; i++) fprintf(f, "%s%d", i ? "," : "", x->vals[i]); }
        vl = jb_close(&j);
        emit(x, "search_start", ",\"kind\":\"%s\",\"card\":\"%s\",\"name\":%s,\"values\":[%s],\"total\":%d,\"seconds\":%d,\"start\":%d,\"stop\":%d,\"step\":%d,"
             "\"margin\":%d,\"final_s\":%d%s,\"kernel_watch\":%s,\"service_watch\":%s,\"now\":%d", x->a->id, x->pci, jq(q, sizeof q, x->name),
             vl ? vl : "", x->nval, x->c.seconds, x->c.start, x->c.stop, x->c.step, x->c.margin, x->c.final_s, oi(oc, sizeof oc, "crash", x->b.crash),
             x->k ? "\"on\"" : "\"off\"", x->svc_listen ? "true" : "false", x->b.now);
        free(vl);
    }
    {
        char b1[16], b2[16];
        say(x, "%s on %s (PCI %s): %d values from %s to %s %s, %d s each. Run: %s", x->a->title, x->name, x->pci, x->nval, sval(b1, sizeof b1, x->vals[0]),
            sval(b2, sizeof b2, x->vals[x->nval - 1]), x->a->unit, x->c.seconds, x->run);
    }
    if (!x->k) say(x, "The kernel log cannot be read here (%s). GPU resets are seen through SRS's GPU service's reset watch%s and the test's own checks.",
                   x->kwhy, x->svc_listen ? "" : " (which does not listen either!)");
    /* the session: SRS's GPU service notes the start values and returns to them if this runner dies */
    if ((rc = gtune_session_begin(x->st, x->idx, &x->S, o->override_lact, 0))) {
        snprintf(why, sizeof why, "SRS's GPU service did not open a tuning session: %s%s%s", x->S.msg, x->S.code[0] ? " (" : "", x->S.code);
        if (x->S.code[0]) strncat(why, ")", sizeof why - strlen(why) - 1);
        emit(x, "search_end", ",\"ending\":\"not-started\",\"text\":%s", jq(q, sizeof q, why));
        if (x->ev) fclose(x->ev);
        if (x->txt_fd >= 0) close(x->txt_fd);
        close(lockfd);
        free(x->st);
        return refuse(why);
    }
    x->last_hb = mono_s();
    /* ---- the steps */
    for (i = 0; i < x->nval && !g_stop && !x->sess_lost; i++) {
        st_rec *s = &x->rec[x->nrec];
        int v = x->vals[i], sr;
        if (!card_present(x->pci)) {   /* gone before the step: the last step's doing */
            ending = "failure"; failure = "card-gone";
            first_fail = i ? x->vals[i - 1] : v;
            if (i && have_good && last_good == x->vals[i - 1]) { have_good = i >= 2; last_good = i >= 2 ? x->vals[i - 2] : BS_NONE; }
            break;
        }
        if (marker_write(x->pci, o->c.axis, v)) say(x, "Warning: the step marker could not be written (%s); a lock-up during this step would not be remembered", strerror(errno));
        sr = set_value(x, v, code, sizeof code, msg, sizeof msg, 30);
        if (sr) {
            memset(s, 0, sizeof *s);
            s->value = v;
            s->verdict = sr == 1 ? BSV_LIMIT : BSV_NOVERDICT;
            snprintf(s->failure, sizeof s->failure, "%s", sr == 1 ? "refused" : "apply-failed");
            snprintf(s->detail, sizeof s->detail, "%s: %s", code, msg);
            s->gflops = -1; s->errors = -1; s->hot_c = s->power_w = s->clock_mhz = BS_NONE;
            x->nrec++;
            marker_clear(x->pci);
            emit(x, "step_result", ",\"value\":%d,\"index\":%d,\"total\":%d,\"verdict\":\"%s\",\"failure\":\"%s\",\"detail\":%s", v, i + 1, x->nval,
                 sr == 1 ? "limit" : "none", s->failure, jq(q, sizeof q, s->detail));
            say(x, "  %+d %s: %s - %s", v, x->a->unit, sr == 1 ? "refused by SRS's GPU service (a limit, not a failure)" : "could not be set (no verdict)", s->detail);
            ending = sr == 1 ? "limit" : "no-verdict";
            failure = s->failure;
            break;
        }
        run_step(x, v, x->c.seconds, i + 1, x->nval, 0, s);
        x->nrec++;
        marker_clear(x->pci);   /* the step finished (whatever its verdict): the runner lived through it */
        if (s->verdict == BSV_PASS) { have_good = 1; last_good = v; continue; }
        if (s->verdict == BSV_FAIL) { ending = "failure"; failure = s->failure; first_fail = v; break; }
        ending = "no-verdict";
        failure = s->failure;
        break;
    }
    if (g_stop && !strcmp(ending, "completed")) { ending = "no-verdict"; failure = "stopped"; }
    if (x->sess_lost && strcmp(ending, "failure")) { ending = "no-verdict"; failure = "session-ended"; }
    /* ---- after a failure: quiet, then back to the last good value */
    if (!strcmp(ending, "failure") || !strcmp(failure, "timeout")) quiet_wait(x, "after a failure nothing is written until the reset watches were quiet", 300);
    if (x->S.open && !x->sess_lost && x->cur != BS_NONE && have_good && x->cur != last_good && card_present(x->pci)) {
        int sr = set_value(x, last_good, code, sizeof code, msg, sizeof msg, 120);
        emit(x, "step_back", ",\"value\":%d,\"ok\":%s,\"detail\":%s", last_good, sr ? "false" : "true", jq(q, sizeof q, sr ? msg : ""));
        say(x, sr ? "Could not step back to %+d %s (%s); SRS's GPU service puts the start values back at the end" : "Stepped back to %+d %s, the last value that passed%s",
            last_good, x->a->unit, sr ? msg : "");
    }
    /* ---- the suggestion and its final check */
    if (!strcmp(ending, "failure") || !strcmp(ending, "limit") || !strcmp(ending, "completed"))
        have_sug = bs_suggest(&x->c, &x->b, have_good, last_good, &sug, why, sizeof why);
    else snprintf(why, sizeof why, "the search ended without a verdict (%s), so it suggests nothing", bs_failure_words(failure));
    if (have_sug && x->c.final_s > 0 && !g_stop && !x->sess_lost && x->S.open && card_present(x->pci)) {
        int done = 0, cyc = 0, total = (x->c.final_s + x->c.final_on_s - 1) / x->c.final_on_s;
        snprintf(final_result, sizeof final_result, "not finished");
        if (marker_write(x->pci, o->c.axis, sug)) { /* said as for a step */ }
        if (set_value(x, sug, code, sizeof code, msg, sizeof msg, 120)) {
            snprintf(final_result, sizeof final_result, "could not set the suggestion (%s)", code);
            marker_clear(x->pci);
        } else {
            while (done < x->c.final_s && !g_stop && !x->sess_lost && x->nrec < (int)(sizeof x->rec / sizeof x->rec[0]) - 2) {
                st_rec *s = &x->rec[x->nrec];
                int on = x->c.final_s - done < x->c.final_on_s ? x->c.final_s - done : x->c.final_on_s;
                run_step(x, sug, on, ++cyc, total, 1, s);
                x->nrec++;
                if (s->verdict != BSV_PASS) break;
                done += on;
                if (done < x->c.final_s && x->c.final_off_s > 0) {   /* the pause: the clocks change, a known moment for hangs */
                    double t0 = mono_s();
                    long r0 = svc_resets(x);
                    int k0 = kw_count(x), bad = 0;
                    while (mono_s() - t0 < x->c.final_off_s && !g_stop) {
                        heartbeat(x);
                        if (kw_count(x) > k0 || (r0 >= 0 && svc_resets(x) > r0) || !card_present(x->pci)) { bad = 1; break; }
                        nap_ms(250);
                    }
                    if (bad) {
                        s = &x->rec[x->nrec++];
                        memset(s, 0, sizeof *s);
                        s->value = sug; s->final = 1; s->verdict = BSV_FAIL;
                        snprintf(s->failure, sizeof s->failure, card_present(x->pci) ? "kernel-reset" : "card-gone");
                        snprintf(s->detail, sizeof s->detail, "during the pause between two loads of the final check");
                        s->gflops = -1; s->errors = -1; s->hot_c = s->power_w = s->clock_mhz = BS_NONE;
                        emit(x, "final_result", ",\"value\":%d,\"verdict\":\"fail\",\"failure\":\"%s\",\"detail\":%s", sug, s->failure, jq(q, sizeof q, s->detail));
                        break;
                    }
                }
            }
            marker_clear(x->pci);
            if (done >= x->c.final_s) { checked = 1; snprintf(final_result, sizeof final_result, "passed (%d s of load in %d cycles)", done, cyc); }
            else if (x->nrec && x->rec[x->nrec - 1].verdict == BSV_FAIL) {
                const st_rec *s = &x->rec[x->nrec - 1];
                snprintf(final_result, sizeof final_result, "FAILED after %d s: %s", done, bs_failure_words(s->failure));
                have_sug = 0;   /* the suggestion itself failed: it is withdrawn */
                snprintf(why, sizeof why, "the final check of %+d %s failed (%s), so the search suggests nothing", sug, x->a->unit, bs_failure_words(s->failure));
                quiet_wait(x, "after a failure nothing is written until the reset watches were quiet", 300);
            } else snprintf(final_result, sizeof final_result, "not finished after %d s (%s)", done, x->nrec ? bs_failure_words(x->rec[x->nrec - 1].failure) : "stopped");
        }
    } else if (have_sug && x->c.final_s <= 0) snprintf(final_result, sizeof final_result, "none (not asked for)");
    /* ---- the end: the session's start values back */
    if (x->S.open && !x->sess_lost) {
        int er = gtune_session_end(x->st, &x->S, 1), oc = 1;
        end_ok = 0;
        char om[1600] = "";
        if (!er && x->S.pending) {   /* a reset a moment ago, or the service has just started: it returns by itself after its quiet wait */
            say(x, "SRS's GPU service puts the start values back by itself after its quiet wait (about %d s); waiting for it",
                x->S.pending_s > 0 ? x->S.pending_s : BS_QUIET_S);
            oc = gtune_session_outcome(x->st, x->pci, (x->S.pending_s > 0 ? x->S.pending_s : BS_QUIET_S) + 60, om, sizeof om);
        }
        end_ok = !er && oc == 1;
        emit(x, "session_end", ",\"ok\":%s,\"pending\":%s,\"text\":%s", end_ok ? "true" : "false", x->S.pending ? "true" : "false",
             jq(q, sizeof q, er ? x->S.msg : om));
        if (er) say(x, "SRS's GPU service did not confirm the return to the start values (%s): it returns by itself after its quiet wait", x->S.msg);
        else if (oc == 0) say(x, "SRS's GPU service could NOT put the start values back: %s. Check the card (burner status)", om);
        else if (oc < 0) say(x, "%s; burner status shows the outcome", om);
    }
    {   /* what the card reads now */
        gtune_status *now = calloc(1, sizeof *now);
        int j2;
        for (j2 = 0; j2 < GTV_N; j2++) end_v[j2] = GTN_NONE;
        if (now) {
            gtune_read(now, 0);
            if ((j2 = gtune_find_pci(now, x->pci)) >= 0) card_values(&now->gpu[j2], end_v);
            free(now);
        }
    }
    /* is the card back on its start values? The session's return said so, and the card reads them (each value known) */
    returned = end_ok && end_v[GTV_VO] != GTN_NONE && end_v[GTV_VO] == x->start_v[GTV_VO] &&
               (x->start_v[GTV_SCLK] == GTN_NONE || end_v[GTV_SCLK] == x->start_v[GTV_SCLK]) &&
               (x->start_v[GTV_MCLK] == GTN_NONE || end_v[GTV_MCLK] == x->start_v[GTV_MCLK]);
    if (!have_sug) snprintf(summary, sizeof summary, "no suggestion: %s", why);
    if (have_sug) {
        char b2[100] = "";
        if (have_good) { char b3[16]; snprintf(b2, sizeof b2, "deepest value that passed %s %s", sval(b3, sizeof b3, last_good), x->a->unit); }
        snprintf(summary, sizeof summary, "suggested %+d %s (%s); %s; %s", sug, x->a->unit, checked ? "checked" : "not checked", b2,
                 !strcmp(ending, "failure") ? "ended at the first failure" : !strcmp(ending, "limit") ? "ended at a limit of SRS's GPU service" : "every value passed");
    }
    x->returned = returned;
    if (!returned) {
        size_t l = strlen(summary);
        snprintf(summary + l, sizeof summary - l, "; the card is NOT confirmed back on its start values: check it (burner status)%s",
                 x->sess_lost || !end_ok ? " - SRS's GPU service puts them back by itself after its quiet wait if it can" : "");
    }
    write_records(x, started, ending, failure, have_good, last_good, first_fail, have_sug, sug, checked, final_result, summary, end_v);
    {
        char o1[40], o2[40], o3[40], o4[40];
        emit(x, "search_end", ",\"ending\":\"%s\",\"failure\":\"%s\"%s%s,\"checked\":%s,\"returned\":%s,\"text\":%s%s%s", ending, failure,
             oi(o1, sizeof o1, "last_good", have_good ? last_good : BS_NONE), oi(o2, sizeof o2, "suggestion", have_sug ? sug : BS_NONE),
             checked ? "true" : "false", returned ? "true" : "false", jq(q, sizeof q, summary), oi(o3, sizeof o3, "start_value", x->start_v[GTV_VO] == GTN_NONE ? BS_NONE : x->start_v[GTV_VO]),
             oi(o4, sizeof o4, "end_value", end_v[GTV_VO] == GTN_NONE ? BS_NONE : end_v[GTV_VO]));
    }
    if (!o->events) {
        printf("\nResult: %s\n", summary);
        printf("Final check: %s\n", final_result);
        if (end_v[GTV_VO] != GTN_NONE) { char b1[16], b2[16]; printf("The card reads %s %s now (%s %s when the search began).\n", sval(b1, sizeof b1, end_v[GTV_VO]), x->a->unit,
                                                                     sval(b2, sizeof b2, x->start_v[GTV_VO]), x->a->unit); }
        printf("Run record: %s\n", x->recp);
        if (have_sug) printf("Result kept: %s\n(SRS's profiles, in a later version, offer it to save, name and apply.)\n", x->resp);
    }
    if (x->ev) fclose(x->ev);
    if (x->txt_fd >= 0) close(x->txt_fd);
    kw_close(x->k);
    free(x->st);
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
