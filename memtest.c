/* memtest.c - Memory Test (SRS 4.0): the controller (see memtest.h). Modelled on cycler.c: one controller thread, g_mu
 * guards the status, mtest_tick copies it, mtest_* calls come from one caller thread.
 *
 * mtest_start (caller thread): the two-way test-mode interlock first (a refused start touches nothing), bad input, sizing
 * and the CPU list, then memtest.lock (rr_lock_take) and the load gate (lg_blocked(LG_MEMTEST): take-then-check, A's
 * Task 3a), then the minimal run record, then the controller thread. Everything else runs on the controller thread:
 *   3. the kernel log (mce_open) and the EDAC baseline;
 *   4. the engine (mtk_spawn from this thread: PR_SET_PDEATHSIG follows the forking thread), ALLOC, READY;
 *   5. the sequence: per cycle, per sequence entry: a runnable step = the record, STEP, events until STEP_END; a step
 *      that cannot run = SKIP; a clamped chunk = one log note per profile step (L17);
 *   6. the engine is let go (QUIT, its events read to EOF, reaped), then the wait for late errors min(check_interval,
 *      300) s, skippable.
 * The loop (pump) runs every 50 ms: the engine's records (mtk_recv + mtk_check) and the watchdog; every 1 s the safety
 * net (mtest_guard on MemAvailable / PSI), the child's VmSwap, the DIMM temperature and the kernel log (mtest_mce_poll:
 * machine checks by class, hwpoison lines, lost lines); every 5 s the EDAC counts.
 *
 * Every pipe write is on the controller thread, with SIGPIPE blocked there (an engine killed by the OOM killer must give
 * EPIPE, not end the window). Every child is reaped on the controller thread, by its PID; a SIGKILL SRS sends is flagged
 * before kill(), so it is never taken for an OOM kill.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "memtest.h"
#include "bench_cachemem.h"
#include "cpu_topo.h"
#include "load_gate.h"
#include "mce_watch.h"
#include "memtest_engine.h"
#include "run_record.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define WATCHDOG_S 10.0
#define TICK_S 0.05
#define LATE_MAX_S 300
#define LATE_MIN_S 2           /* mce_watch completes a report after 1 s of quiet: always wait a little after the last step */
#define QUIT_WAIT_S 2.0        /* the engine ends after QUIT / STOP within this, or SRS kills it */
#define STOP_STEP_S 2.0        /* a STOP the running step does not answer within this: the engine is killed (mtest_stop <= 3 s) */
#define LOCK_NAME "memtest.lock"
#define REC_NAME "memtest-run.json"
#define LIVE_WHY "A memory test is running in another SRS window."
#define MAX_WIN 64             /* the step windows kept for tying a kernel report to the step that ran then */

extern char **environ;

/* ======================================================================
 * small helpers
 * ====================================================================== */
static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void nap(double s)
{
    struct timespec ts = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    while (nanosleep(&ts, &ts) && errno == EINTR) { }
}

static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

/* the made-up root (the rule of cpu_topo.c / cycler.c): honoured only with SRS_TESTING=1 */
static const char *mt_root(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    if (!testing()) return "";
    return r && r[0] == '/' && r[1] && strlen(r) < 200 ? r : "";
}

static int mt_rd_long(const char *path, long *v)
{
    char b[64], *e;
    FILE *f = fopen(path, "r");
    long x;
    if (!f) return -1;
    if (!fgets(b, sizeof b, f)) { fclose(f); return -1; }
    fclose(f);
    x = strtol(b, &e, 10);
    if (e == b) return -1;
    *v = x;
    return 0;
}

static void size_text(char *b, size_t n, long mib)
{
    if (mib < 1024) snprintf(b, n, "%ld MB", mib);
    else snprintf(b, n, "%.1f GB", (double)mib / 1024.0);
}

static const char *test_name(int t) { return t >= 0 && t < MT_NTESTS ? mtest_test_name[t] : "not available"; }

/* ======================================================================
 * the state
 * ====================================================================== */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    mtest_status st;                       /* g_mu */
    mtest_profile prof;                    /* the run's own copy: set before the controller starts, read-only while it runs */
    mtest_opts opt;                        /* likewise */
    int cycles, time_pct, workers_asked;   /* the run's: the options over the profile */
    int cpus[MTEST_MAX_WORKERS], ncpu;     /* the allowed CPUs, physical cores first */
    long gran_mib;
    double t0, est_s;                      /* the run's start; the estimate of its length */
    double wd_s;
    int stop, skip, user_stop;             /* atomic: the run ends (Stop, or an end of its own: end_why), skip the late wait */
    int lock_fd, have_lock;                /* g_mu: memtest.lock, held from mtest_start to the end of finish */
    pthread_t th;                          /* caller thread only */
    int have_th;
    int eng_pid;                           /* g_mu: the running engine, 0 = none */
    mtest_err err[MTEST_MAX_ERRS]; int nerr;   /* g_mu */
    unsigned long long seen[2 * MTEST_MAX_ERRS]; int nseen;   /* g_mu: distinct (worker, offset) keys of the kept records */
    long long cyc[MTEST_MAX_ROWS][MTEST_CYCLES_KEPT];          /* g_mu: errors per row per cycle (cycle % KEPT) */
    int cyc_begun;                         /* g_mu */
    char log[MTEST_LOG_MAX][240]; int nlog, log_total;        /* g_mu */
} g;

/* the engine as the controller sees it (controller thread only) */
static struct {
    int pid, cmd, ev;
    unsigned char acc[MTK_LEN]; size_t accn;
    int n; size_t words; long per_mib;
    int up, ready, dead, srs_kill, quit_sent, alloc_fail;
    char bad[200], fail_why[200];
    unsigned char live[MTEST_MAX_WORKERS]; /* the workers that still have an area */
    int shrink_pending, shrink_keep;
    /* the running step */
    int stepping, step_end, step_fail, stop_sent, cur_ri, cur_step, step_err_seen, hold_seen;
    double stop_t, step_t0;
    char step_fail_why[200];
    mtk_msg end;
    mtest_wd wd;
    unsigned long long done[MTEST_MAX_WORKERS], total[MTEST_MAX_WORKERS];
    long long base_err, base_rd, base_st, rbase_err, rbase_rd, rbase_st;   /* the run's / the row's totals before this step */
    unsigned long long base_bit[64];
    long long live_err, live_rd, live_st;  /* ERROR records of this step */
    unsigned long long live_bit[64];
} ce;

/* controller thread only */
static struct {
    mce_watch *mw;
    mtest_edac edac;
    mtest_guard_st guard;
    double t1, t5;
    int err_lines, temp_warned, start_workers;
    unsigned char chunk_noted[MTP_MAX_STEPS];
    struct { int ri; long long a, b; } win[MAX_WIN]; int nwin;   /* step windows (kernel-time microseconds) */
    long long run_us;
    char core_line[200];
} c;

static int stopping(void) { return __atomic_load_n(&g.stop, __ATOMIC_ACQUIRE); }

/* ======================================================================
 * the log
 * ====================================================================== */
static void mlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void mlog(const char *fmt, ...)
{
    char t[16], body[220];
    time_t now = time(NULL);
    struct tm tmv;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof body, fmt, ap);
    va_end(ap);
    if (localtime_r(&now, &tmv)) strftime(t, sizeof t, "%H:%M:%S", &tmv);
    else snprintf(t, sizeof t, "--:--:--");
    pthread_mutex_lock(&g_mu);
    if (g.nlog < MTEST_LOG_MAX) snprintf(g.log[g.nlog++], sizeof g.log[0], "%s  %s", t, body);
    g.log_total++;
    pthread_mutex_unlock(&g_mu);
}

int mtest_log(char (*lines)[240], int from, int max, int *total)
{
    int n = 0;
    pthread_mutex_lock(&g_mu);
    if (total) *total = g.log_total;
    if (from < 0) from = 0;
    for (; from < g.nlog && n < max; from++, n++) memcpy(lines[n], g.log[from], sizeof lines[n]);
    pthread_mutex_unlock(&g_mu);
    return n;
}

/* ======================================================================
 * the run record (the minimal part, L12; Task 8 adds the rest of spec 13)
 * ====================================================================== */
static void j_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; s && *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
        else if (ch < 0x20) fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}

static char *record_body(const mtest_status *st, const char *state)
{
    char *buf = NULL, uuid[64], bt[32];
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    int step = st->cur_seq >= 0 && st->cur_seq < st->nrows ? st->row[st->cur_seq].step : -1;
    if (!f) return NULL;
    rr_boot_ident(uuid, sizeof uuid, bt, sizeof bt);
    fprintf(f, "{\"srs_memtest\":1,\"format\":1,\"state\":");
    j_str(f, state);
    fprintf(f, ",\"pid\":%d,\"boot_id\":", (int)getpid());
    j_str(f, uuid);
    fprintf(f, ",\"btime\":");
    j_str(f, bt);
    fprintf(f, ",\"cycle\":%d,\"seq\":%d,\"step\":%d,\"phase\":%d,\"end_why\":", st->cycle, st->cur_seq, step, st->phase);
    j_str(f, st->end_why);
    fprintf(f, ",\"llc_bytes\":%llu,\"llc_fallback\":%d}\n", st->llc_bytes, st->llc_fallback);
    if (fclose(f) || !buf) { free(buf); return NULL; }
    return buf;
}

static int record_write(const mtest_status *st, const char *state, char *err, size_t en)
{
    char path[600], *buf = record_body(st, state);
    int rc;
    if (!buf) { if (err) snprintf(err, en, "out of memory"); return -1; }
    rc = rr_write_synced(rr_state_path(path, sizeof path, REC_NAME, 1), buf);
    if (rc == -1 && err) snprintf(err, en, "%s", strerror(errno));
    free(buf);
    return rc == -1 ? -1 : 0;   /* -2: in place, only the folder sync failed */
}

static mtest_status snap;   /* the record's copy: one writer at a time (the caller before the thread, then the thread) */

static int record_now(const char *state)
{
    pthread_mutex_lock(&g_mu);
    snap = g.st;
    pthread_mutex_unlock(&g_mu);
    return record_write(&snap, state, NULL, 0);
}

/* the run ends early, with the reason (kept: the first reason given stays) */
static void end_run(const char *why, int stopped)
{
    pthread_mutex_lock(&g_mu);
    if (why && why[0] && !g.st.end_why[0]) snprintf(g.st.end_why, sizeof g.st.end_why, "%s", why);
    if (stopped) g.st.stopped = 1;
    pthread_mutex_unlock(&g_mu);
    __atomic_store_n(&g.stop, 1, __ATOMIC_RELEASE);
}

/* a record write that matters failed: never blame a crash on the wrong step */
static void record_fail_end(void)
{
    mlog("the run record could not be written: the run ends");
    end_run("the run record could not be written, so a crash could not be tied to the right step", 1);
}

/* the final record could not be written the usual way: rewrite in place, else remove it (cycler.c's record_fallback) */
static void record_fallback(const char *state)
{
    char path[600], *buf;
    int fd, ok = 0;
    pthread_mutex_lock(&g_mu);
    snap = g.st;
    pthread_mutex_unlock(&g_mu);
    rr_state_path(path, sizeof path, REC_NAME, 0);
    if ((buf = record_body(&snap, state)) && (fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC | O_NOFOLLOW)) >= 0) {
        size_t l = strlen(buf), o = 0;
        ok = 1;
        while (o < l) {
            ssize_t w = write(fd, buf + o, l - o);
            if (w <= 0) { if (w < 0 && errno == EINTR) continue; ok = 0; break; }
            o += (size_t)w;
        }
        if (ok && fsync(fd)) ok = 0;
        close(fd);
    }
    free(buf);
    if (ok || !unlink(path) || errno == ENOENT) return;
    pthread_mutex_lock(&g_mu);
    snprintf(g.st.end_why, sizeof g.st.end_why, "the run record could not be written, and the old one could not be cleared "
             "either (%s): it may wrongly read as a crash at the next start", strerror(errno));
    pthread_mutex_unlock(&g_mu);
}

/* ======================================================================
 * the watchdog decision (pure)
 * ====================================================================== */
void mtest_wd_start(mtest_wd *w, const unsigned char *live, int n, double now)
{
    int i;
    memset(w, 0, sizeof *w);
    w->n = n < 0 ? 0 : n > MTEST_MAX_WORKERS ? MTEST_MAX_WORKERS : n;
    for (i = 0; i < w->n; i++) { w->st[i] = live && live[i] ? MTW_WATCH : MTW_OFF; w->t[i] = now; }
}

void mtest_wd_progress(mtest_wd *w, int worker, unsigned long long done, unsigned long long total, double now)
{
    if (worker < 0 || worker >= w->n || w->st[worker] != MTW_WATCH) return;
    w->t[worker] = now;
    if (total && done >= total) w->st[worker] = MTW_DONE;
}

void mtest_wd_gone(mtest_wd *w, int worker)
{
    if (worker >= 0 && worker < w->n) w->st[worker] = MTW_GONE;
}

int mtest_wd_hung(const mtest_wd *w, double now, double limit_s)
{
    int i;
    for (i = 0; i < w->n; i++)
        if (w->st[i] == MTW_WATCH && now - w->t[i] > limit_s) return i;
    return -1;
}

/* ======================================================================
 * refusals (spec 10.1): the interlock, bad input, sizing
 * ====================================================================== */
int mtest_available(void)
{
#if defined(__x86_64__) && defined(__linux__)
    return 1;
#else
    return 0;
#endif
}

void mtest_opts_default(mtest_opts *o)
{
    memset(o, 0, sizeof *o);
    o->cycles = o->time_pct = o->workers = -1;
}

/* M11, both ways: inside test mode only a made-up size; outside it, no test setting at all */
static int interlock(char *why, size_t n)
{
    char **e;
    if (testing()) {
        const char *mb = getenv("SRS_TEST_MEMTEST_MB");
        char *end;
        long v = mb ? strtol(mb, &end, 10) : 0;
        if (!mb || end == mb || *end || v < 16 || v > 256) {
            snprintf(why, n, "Memory Test was not started: tests run only on a made-up size (SRS_TEST_MEMTEST_MB, 16 to 256).");
            return -1;
        }
        return 0;
    }
    for (e = environ; e && *e; e++)
        if (!strncmp(*e, "SRS_TEST_MEMTEST_", 17) || !strncmp(*e, "SRS_TEST_SYSFS_ROOT=", 20)) {
            snprintf(why, n, "Memory Test: test settings found outside test mode - not started.");
            return -1;
        }
    return 0;
}

static void size_input(const mtest_profile *p, const mtest_opts *o, int ncpu, mtest_size_in *in)
{
    memset(in, 0, sizeof *in);
    in->avail_mib = mtest_memavail_mib();
    in->total_mib = mtest_memtotal_mib();
    in->profile_headroom_mib = o->headroom_mib > 0 ? o->headroom_mib : p->headroom_mb;
    in->per_worker_max_mib = p->per_worker_max_mb;
    in->gran_mib = p->lock_gran_mb;
    in->user_total_mib = o->total_mib;
    in->user_per_worker_mib = o->per_worker_mib;
    in->workers_asked = o->workers >= 0 ? o->workers : p->workers;
    in->ncpu_allowed = ncpu;
    in->leave_one = o->leave_one;
}

/* everything that needs no lock: -1 + why when refused (sz, cpus filled) */
static int check_input(const mtest_profile *p, const mtest_opts *o, mtest_size_out *sz, int *cpus, int *ncpu, char *why, size_t n)
{
    mtest_size_in in;
    memset(sz, 0, sizeof *sz);
    if (!mtest_available()) { snprintf(why, n, "Memory Test needs an x86-64 CPU."); return -1; }
    if (!p || !o) { snprintf(why, n, "No profile to run."); return -1; }
    if (o->cycles < -1 || o->cycles > 9999) { snprintf(why, n, "Cycles must be 0 (until Stop) to 9999."); return -1; }
    if (o->time_pct < -1 || o->time_pct == 0 || o->time_pct > 10000) { snprintf(why, n, "Time must be 1 to 10000 %%."); return -1; }
    if (o->workers < -1 || o->workers > MTEST_MAX_WORKERS) { snprintf(why, n, "Workers must be 0 (one per CPU) to %d.", MTEST_MAX_WORKERS); return -1; }
    if (o->total_mib < 0 || o->per_worker_mib < 0 || o->headroom_mib < 0 || o->total_mib > (1L << 30) ||
        o->per_worker_mib > (1L << 30) || o->headroom_mib > (1L << 30)) {
        snprintf(why, n, "Memory out of range: the memory to test must be a positive size.");
        return -1;
    }
    if (p->nseq <= 0 || mtp_runnable(p) <= 0) { snprintf(why, n, "The profile has no step SRS can run."); return -1; }
    if ((p->cycles < 0 || p->cycles > 9999) && o->cycles < 0) { snprintf(why, n, "The profile's Cycles is out of range."); return -1; }
    *ncpu = mtest_cpus_allowed(cpus, MTEST_MAX_WORKERS);
    if (*ncpu <= 0) {
        snprintf(why, n, "No CPU could be found to run the test on: neither the CPU list nor the CPUs this process may use could be read.");
        return -1;
    }
    size_input(p, o, *ncpu, &in);
    mtest_size(&in, sz);
    if (sz->refuse) {
        snprintf(why, n, "%s", sz->why);
        if (why[0] >= 'a' && why[0] <= 'z') why[0] = (char)(why[0] - 'a' + 'A');
        return -1;
    }
    return 0;
}

static int step_runnable(const mtest_step *s) { return s->enabled && s->test != MT_NONE && !s->unavailable[0]; }

int mtest_precheck(const mtest_profile *p, const mtest_opts *o, mtest_size_out *sz, char (*warn)[200], int maxw, char *why, size_t n)
{
    static int cpus[MTEST_MAX_WORKERS];   /* caller thread only */
    int ncpu = 0, k = 0, i, t, nh, nun = 0;
    char heavy[5][120], first[160] = "";
    struct rlimit rl;
#define WARN(...) do { if (k < maxw) snprintf(warn[k++], 200, __VA_ARGS__); } while (0)
    if (why && n) why[0] = 0;
    if (interlock(why, n) || check_input(p, o, sz, cpus, &ncpu, why, n)) return -1;
    for (i = 0; i < sz->warn_n; i++) WARN("%s", sz->warn[i]);
    if (p->lock && !o->no_lock && !getrlimit(RLIMIT_MEMLOCK, &rl) && rl.rlim_max != RLIM_INFINITY &&
        rl.rlim_max < (rlim_t)sz->total_mib << 20)
        WARN("The area can't be fully locked: the lock limit is %lu MB and the test needs %ld MB. Linux may move parts of it to swap; "
             "those parts aren't tested. Raise the lock limit (/etc/security/limits.d) or close programs.",
             (unsigned long)(rl.rlim_max >> 20), sz->total_mib);
    if (mtest_on_battery()) WARN("Running on battery power: a power cut during the test would end it like a crash. Plug in the charger first.");
    if ((t = mtest_dimm_temp_c()) > 70)
        WARN("The DIMMs are already at %d C before the test (above 70 C). They get hotter under the test: let them cool or improve the airflow.", t);
    if ((nh = mtest_heavy_programs(heavy, 5)) > 0) {
        char l[200] = "";
        for (i = 0; i < nh; i++) snprintf(l + strlen(l), sizeof l - strlen(l), "%s%s", i ? ", " : "", heavy[i]);
        WARN("Programs that load memory or the CPU are running: %s. Close them for a fuller test and a clearer result.", l);
    }
    for (i = 0; i < p->nseq; i++) {
        const mtest_step *s = &p->step[p->seq[i]];
        if (step_runnable(s)) continue;
        if (!nun++) snprintf(first, sizeof first, "Step%d: %s", s->num, s->unavailable[0] ? s->unavailable : "no test");
    }
    if (nun) WARN("%d step%s of the profile %s not available and will be skipped (%s).", nun, nun == 1 ? "" : "s", nun == 1 ? "is" : "are", first);
    {   /* the profile's notes, less those about a step not available (said just above) */
        int nn = 0, f = -1;
        for (i = 0; i < p->nnote; i++) {
            size_t l = strlen(p->note[i]);
            if (l >= 19 && !strcmp(p->note[i] + l - 19, "the step is skipped")) continue;
            if (f < 0) f = i;
            nn++;
        }
        if (nn) WARN("The profile has %d note%s (values SRS changed or skipped): %s", nn, nn == 1 ? "" : "s", p->note[f]);
    }
#undef WARN
    return k;
}

/* ======================================================================
 * the engine (controller thread)
 * ====================================================================== */
static void eng_send(const mtk_msg *m)
{
    if (ce.cmd >= 0 && mtk_send(ce.cmd, m)) { /* EPIPE (SIGPIPE blocked here): the engine is gone, EOF follows */ }
}

static void eng_send_type(int type)
{
    mtk_msg m;
    mtk_init(&m, type);
    eng_send(&m);
}

/* reap the engine by its PID: the end classified. SIGKILL by PID after QUIT_WAIT_S. Never blocks longer than that */
static void eng_reap(void)
{
    int st = 0, got = 0;
    double t0 = now_s();
    pid_t r;
    if (ce.pid <= 0) return;
    if (ce.cmd >= 0) { close(ce.cmd); ce.cmd = -1; }   /* EOF on its stdin = QUIT */
    while ((r = waitpid(ce.pid, &st, WNOHANG)) == 0 && now_s() - t0 < QUIT_WAIT_S) {
        if (ce.ev >= 0) { mtk_msg m; while (mtk_recv(ce.ev, &m, ce.acc, &ce.accn) == 1) { } }   /* drain: it may block on a write */
        nap(0.01);
    }
    if (r == ce.pid) got = 1;
    else if (r < 0 && errno == ECHILD) got = 0;
    else {
        ce.srs_kill = 1;   /* flagged before the kill: never taken for an OOM kill */
        kill(ce.pid, SIGKILL);
        while ((r = waitpid(ce.pid, &st, 0)) < 0 && errno == EINTR) { }
        got = r == ce.pid;
    }
    if (ce.ev >= 0) { close(ce.ev); ce.ev = -1; }
    pthread_mutex_lock(&g_mu);
    g.eng_pid = 0;
    pthread_mutex_unlock(&g_mu);
    ce.pid = 0;
    ce.up = 0;
    if (!got) return;
    /* what ended it */
    if (ce.bad[0]) {
        char w[200];
        snprintf(w, sizeof w, "the test process sent a bad record (%s)", ce.bad);
        pthread_mutex_lock(&g_mu);
        g.st.child_sig = -1;
        pthread_mutex_unlock(&g_mu);
        mlog("%s", w);
        end_run(w, 0);
    } else if (WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL && !ce.srs_kill) {
        pthread_mutex_lock(&g_mu);
        g.st.oom_killed = 1;
        pthread_mutex_unlock(&g_mu);
        mlog("Linux's out-of-memory killer ended the test");
        end_run("Linux's out-of-memory killer ended the test", 0);
    } else if (WIFSIGNALED(st) && !ce.srs_kill) {
        char w[200];
        snprintf(w, sizeof w, "the test process ended (signal %d)", WTERMSIG(st));
        pthread_mutex_lock(&g_mu);
        g.st.child_sig = WTERMSIG(st);
        pthread_mutex_unlock(&g_mu);
        mlog("%s", w);
        end_run(w, 0);
    } else if (WIFEXITED(st) && (WEXITSTATUS(st) != 0 || !ce.quit_sent) && !ce.alloc_fail) {
        char w[200];
        snprintf(w, sizeof w, "the test process ended (exit %d)", WEXITSTATUS(st));
        pthread_mutex_lock(&g_mu);
        g.st.child_sig = -1;
        pthread_mutex_unlock(&g_mu);
        mlog("%s", w);
        end_run(w, 0);
    }
}

/* QUIT, its events read until EOF (bounded), reaped */
static void eng_down(void)
{
    double t0 = now_s();
    mtk_msg m;
    if (ce.pid <= 0) return;
    ce.quit_sent = 1;
    eng_send_type(MTK_QUIT);
    while (!ce.dead && ce.ev >= 0 && now_s() - t0 < QUIT_WAIT_S) {
        struct pollfd pf = { ce.ev, POLLIN, 0 };
        int r;
        poll(&pf, 1, 50);
        while ((r = mtk_recv(ce.ev, &m, ce.acc, &ce.accn)) == 1) { }
        if (r < 0) ce.dead = 1;
    }
    eng_reap();
}

/* SRS ends the engine itself (a hang, or a STOP not answered): flagged first, then killed by its PID and reaped */
static void eng_kill(void)
{
    if (ce.pid <= 0) return;
    ce.srs_kill = 1;
    kill(ce.pid, SIGKILL);
    eng_reap();
}

/* ======================================================================
 * the kernel watches
 * ====================================================================== */
static long long kern_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

/* the row a kernel report belongs to: the step that ran at its kernel time when that is known and within this run,
   else the step running now (-1 = none) */
static int tie_row(long long t_us)
{
    int i, cur;
    pthread_mutex_lock(&g_mu);
    cur = g.st.cur_seq;
    pthread_mutex_unlock(&g_mu);
    if (t_us > 0 && t_us >= c.run_us)
        for (i = c.nwin - 1; i >= 0; i--)
            if (t_us >= c.win[i].a && (c.win[i].b == 0 || t_us <= c.win[i].b)) return c.win[i].ri;
    return cur;
}

static void core_of_cpu(int cpu, int *core)
{
    ct_core *cores = calloc(CT_MAX_CORES, sizeof *cores);
    int nc = cores ? ct_cores_at(mt_root(), cores, CT_MAX_CORES) : 0, k;
    *core = cpu;
    if (nc > 0 && (k = ct_core_of_cpu(cores, nc, cpu)) >= 0) *core = cores[k].index;
    free(cores);
}

/* g_mu held */
static void row_fail(int ri, const char *why)
{
    mtest_row *r;
    if (ri < 0 || ri >= g.st.nrows) return;
    r = &g.st.row[ri];
    if (r->state == MTR_FAIL || r->state == MTR_CRASH) return;   /* keeps its first reason */
    r->state = MTR_FAIL;
    snprintf(r->why, sizeof r->why, "%s", why);
}

static void take_mce(const mtest_mce_sample *s)
{
    int i;
    for (i = 0; i < s->nev; i++) {
        const mce_event *e = &s->ev[i];
        int cls = mce_class(e), ri = tie_row(e->t_us), core = -1;
        char line[200];
        switch (cls) {
        case MCE_C_MEM: snprintf(line, sizeof line, "machine-check error from the memory controller (%s)", e->corrected ? "corrected" : "uncorrected"); break;
        case MCE_C_FABRIC: snprintf(line, sizeof line, "machine-check error from the fabric or cache (%s), often VSOC/FCLK", e->what[0] ? e->what : "shared unit"); break;
        case MCE_C_CORE:
            core_of_cpu(e->cpu, &core);
            snprintf(line, sizeof line, "the error came from CPU core %d (%s), not the memory - test that core with Core Cycler", core,
                     e->what[0] ? e->what : "a core unit");
            break;
        default: snprintf(line, sizeof line, "a machine-check error that could not be tied to anything"); break;
        }
        mlog("Machine-check error: %s", line);
        pthread_mutex_lock(&g_mu);
        if (cls >= 0 && cls < 4) g.st.mce[cls]++;
        if (cls == MCE_C_CORE && !c.core_line[0]) {   /* the per-core sentence is kept: the verdict names the core */
            snprintf(c.core_line, sizeof c.core_line, "%s", line);
            snprintf(g.st.mce_line, sizeof g.st.mce_line, "%s", line);
        } else if (!g.st.mce_line[0]) snprintf(g.st.mce_line, sizeof g.st.mce_line, "%s", line);
        if (cls == MCE_C_MEM || cls == MCE_C_FABRIC) row_fail(ri, cls == MCE_C_MEM ? "machine-check error from the memory controller" :
                                                                                     "machine-check error from the fabric or cache");
        pthread_mutex_unlock(&g_mu);
    }
    for (i = 0; i < s->nmf; i++) {
        int ri = tie_row(s->t_us[i]);
        mlog("Memory failure: the kernel retired the page at pfn 0x%llx (hardware error)", s->pfn[i]);
        pthread_mutex_lock(&g_mu);
        g.st.memfail++;
        row_fail(ri, "the kernel reported a memory failure during this test");
        pthread_mutex_unlock(&g_mu);
    }
    if (s->log_lost > 0 || s->mf_lost > 0) {
        pthread_mutex_lock(&g_mu);
        if (!g.st.log_lost) { g.st.log_lost = 1; pthread_mutex_unlock(&g_mu); mlog("The kernel log overran: a machine-check report may have been missed"); }
        else pthread_mutex_unlock(&g_mu);
    }
}

static void poll_mce(int flush)
{
    mtest_mce_sample s;
    if (!c.mw) return;
    if (mtest_mce_poll(c.mw, &s) == 0) take_mce(&s);
    if (flush) {
        memset(&s, 0, sizeof s);
        s.nev = mce_flush(c.mw, s.ev, (int)(sizeof s.ev / sizeof *s.ev));
        s.log_lost = mce_lost(c.mw);
        s.mf_lost = mce_memfail_lost(c.mw);
        take_mce(&s);
    }
}

/* fail-closed (fix round 1, I2): counts that could not be read, or went down, are never "no change" */
static void edac_lost_note(void)
{
    pthread_mutex_lock(&g_mu);
    if (c.edac.lost && !g.st.edac_lost) {
        g.st.edac_lost = 1;
        if (!g.st.edac_rise) snprintf(g.st.edac_line, sizeof g.st.edac_line, "EDAC: could not be read during the run (%s)", c.edac.why);
        pthread_mutex_unlock(&g_mu);
        mlog("The ECC (EDAC) counts could not be read: %s", c.edac.why);
        return;
    }
    pthread_mutex_unlock(&g_mu);
}

static void edac_check(void)
{
    int i, rose;
    char line[200] = "";
    if (!c.edac.present) return;
    rose = mtest_edac_read(&c.edac, 0);
    edac_lost_note();
    if (!rose) return;
    for (i = 0; i < c.edac.n; i++)
        if (c.edac.ce[i] > c.edac.ce0[i] || c.edac.ue[i] > c.edac.ue0[i]) {
            size_t l = strlen(line);
            snprintf(line + l, sizeof line - l, "%s%s corrected %ld -> %ld, uncorrected %ld -> %ld", l ? "; " : "EDAC: ",
                     c.edac.label[i][0] ? c.edac.label[i] : "a DIMM", c.edac.ce0[i], c.edac.ce[i], c.edac.ue0[i], c.edac.ue[i]);
        }
    pthread_mutex_lock(&g_mu);
    if (!g.st.edac_rise || strcmp(g.st.edac_line, line)) {
        int first = !g.st.edac_rise;
        g.st.edac_rise = 1;
        snprintf(g.st.edac_line, sizeof g.st.edac_line, "%s", line);
        if (first) row_fail(g.st.cur_seq, "an EDAC error count rose during this test");
        pthread_mutex_unlock(&g_mu);
        mlog("%s", line);
    } else pthread_mutex_unlock(&g_mu);
}

/* ======================================================================
 * the engine's records
 * ====================================================================== */
static void shrink_done(const mtk_msg *m)
{
    char a[32], b[32], t[16], line[200];
    time_t now = time(NULL);
    struct tm tmv;
    int w;
    for (w = ce.shrink_keep; w < ce.n; w++) if (ce.live[w]) { ce.live[w] = 0; mtest_wd_gone(&ce.wd, w); }
    ce.shrink_pending = 0;
    if (localtime_r(&now, &tmv)) strftime(t, sizeof t, "%H:%M", &tmv); else snprintf(t, sizeof t, "--:--");
    pthread_mutex_lock(&g_mu);
    g.st.workers = m->u.shrunk.workers;
    g.st.total_mib = (long)m->u.shrunk.mib_total;
    size_text(a, sizeof a, g.st.start_mib);
    size_text(b, sizeof b, g.st.total_mib);
    snprintf(line, sizeof line, "Area reduced from %s to %s at %s (the desktop was short of memory)", a, b, t);
    snprintf(g.st.shrink_line, sizeof g.st.shrink_line, "%s", line);
    pthread_mutex_unlock(&g_mu);
    mlog("%s", line);
}

static void take_error(const mtest_err *e)
{
    char bits[100] = "";
    unsigned long long d = e->read ^ e->expect;
    int b, nb = 0, first, keep;
    for (b = 0; b < 64; b++) if (d >> b & 1) { if (nb++ < 8) snprintf(bits + strlen(bits), sizeof bits - strlen(bits), "%s%d", nb > 1 ? " " : "", b); }
    pthread_mutex_lock(&g_mu);
    first = g.st.errors == 0;
    ce.live_err++;
    if (e->kind == MTE_READ) ce.live_rd++; else ce.live_st++;
    for (b = 0; b < 64; b++) if (d >> b & 1) ce.live_bit[b]++;
    g.st.errors = ce.base_err + ce.live_err;
    g.st.read_errs = ce.base_rd + ce.live_rd;
    g.st.stored_errs = ce.base_st + ce.live_st;
    if (ce.cur_ri >= 0) {
        mtest_row *r = &g.st.row[ce.cur_ri];
        r->errors = ce.rbase_err + ce.live_err;
        r->read_errs = ce.rbase_rd + ce.live_rd;
        r->stored_errs = ce.rbase_st + ce.live_st;
    }
    for (b = 0; b < 64; b++) g.st.bit[b] = ce.base_bit[b] + ce.live_bit[b];
    if (first) g.st.first_err_s = now_s() - g.t0;
    keep = g.nerr < MTEST_MAX_ERRS;
    if (keep) {
        unsigned long long key = ((unsigned long long)(unsigned)e->worker << 48) ^ e->offset, h = key * 0x9E3779B97F4A7C15ULL;
        size_t i = (size_t)(h >> 50) % (2 * MTEST_MAX_ERRS);
        g.err[g.nerr++] = *e;
        g.st.errors_listed = g.nerr;
        while (g.seen[i] && g.seen[i] != key + 1) i = (i + 1) % (2 * MTEST_MAX_ERRS);
        if (!g.seen[i]) { g.seen[i] = key + 1; g.nseen++; }
        g.st.distinct_offsets = g.nseen;
    }
    pthread_mutex_unlock(&g_mu);
    if (c.err_lines < MTEST_LOG_ERRS) {
        c.err_lines++;
        mlog("ERROR  step %d %s, cycle %d, worker %d (CPU %d): offset 0x%llX read 0x%016llX expected 0x%016llX bit%s %s%s (%s)",
             e->step >= 0 && e->step < g.prof.nstep ? g.prof.step[e->step].num : e->step, test_name(e->test), e->cycle + 1, e->worker,
             e->cpu, e->offset, e->read, e->expect, nb == 1 ? "" : "s", bits, nb > 8 ? " ..." : "",
             e->kind == MTE_READ ? "read error, re-read OK" : "stored wrong, re-read wrong twice");
    } else if (c.err_lines == MTEST_LOG_ERRS) {
        c.err_lines++;
        mlog("More errors are counted, not listed here (Details has the kept records)");
    }
    if (first && record_now("running") < 0) record_fail_end();   /* the first error of the run is on the disk at once */
    if (g.opt.stop_on_error && !stopping()) {
        pthread_mutex_lock(&g_mu);
        g.st.stop_first_error = 1;
        pthread_mutex_unlock(&g_mu);
        mlog("Stopped at the first error (the option is on)");
        end_run("stopped at the first error", 1);
    }
}

static void take_record(const mtk_msg *m)
{
    double t = now_s();
    int w, i;
    switch (m->type) {
    case MTK_READY:
        ce.ready = 1;
        ce.n = m->u.ready.workers;
        ce.per_mib = (long)m->u.ready.per_mib;
        ce.words = (size_t)ce.per_mib << 17;
        for (w = 0; w < ce.n && w < MTEST_MAX_WORKERS; w++) ce.live[w] = 1;
        pthread_mutex_lock(&g_mu);
        g.st.workers = ce.n;
        g.st.per_mib = ce.per_mib;
        g.st.total_mib = ce.per_mib * ce.n;
        if (!g.st.start_mib) g.st.start_mib = g.st.total_mib;
        g.st.locked_mib = (long)m->u.ready.locked_mib;
        g.st.lock_partial = m->u.ready.lock_partial || g.st.locked_mib < g.st.total_mib;
        g.st.huge_pct = m->u.ready.huge_pct;
        g.st.pin_failed = m->u.ready.pin_failed;
        g.st.llc_bytes = m->u.ready.llc_bytes;
        g.st.llc_fallback = m->u.ready.llc_fallback;
        pthread_mutex_unlock(&g_mu);
        if (m->u.ready.why[0]) mlog("%s", m->u.ready.why);
        if (m->u.ready.llc_fallback) mlog("The last-level cache size could not be read: 1 GB is assumed (the test flushes more)");
        break;
    case MTK_PROGRESS:
        w = m->u.progress.worker;
        if (w < 0 || w >= MTEST_MAX_WORKERS) break;
        ce.done[w] = m->u.progress.units_done;
        ce.total[w] = m->u.progress.units_total;
        mtest_wd_progress(&ce.wd, w, ce.done[w], ce.total[w], t);
        {
            double pct = 100.0; int any = 0;
            for (i = 0; i < ce.n; i++)
                if (ce.wd.st[i] != MTW_OFF && ce.wd.st[i] != MTW_GONE && ce.total[i]) {
                    double q = 100.0 * (double)ce.done[i] / (double)ce.total[i];
                    if (!any || q < pct) pct = q;
                    any = 1;
                }
            pthread_mutex_lock(&g_mu);
            if (any) g.st.cur_pct = pct;
            pthread_mutex_unlock(&g_mu);
        }
        break;
    case MTK_ERROR:
        take_error(&m->u.error.e);
        break;
    case MTK_HOLD:
        ce.hold_seen = 1;
        pthread_mutex_lock(&g_mu);
        g.st.hold_left_s = m->u.hold.left_s;
        pthread_mutex_unlock(&g_mu);
        break;
    case MTK_SIGBUS:
        w = m->u.sigbus.worker;
        mlog("The kernel took a page of worker %d's area away (hardware error, %s): that area is dropped", w,
             m->u.sigbus.code == 4 ? "BUS_MCEERR_AR" : m->u.sigbus.code == 5 ? "BUS_MCEERR_AO" : "SIGBUS");
        if (w >= 0 && w < MTEST_MAX_WORKERS) {
            if (ce.live[w]) {
                ce.live[w] = 0;
                pthread_mutex_lock(&g_mu);
                if (g.st.workers > 0) g.st.workers--;
                g.st.total_mib -= ce.per_mib;
                pthread_mutex_unlock(&g_mu);
            }
            mtest_wd_gone(&ce.wd, w);
        }
        pthread_mutex_lock(&g_mu);
        g.st.sigbus++;
        row_fail(ce.stepping ? ce.cur_ri : -1, "the kernel took a page of the test area away (hardware error)");
        pthread_mutex_unlock(&g_mu);
        break;
    case MTK_STEP_END:
        ce.end = *m;
        ce.step_end = 1;
        break;
    case MTK_SHRUNK:
        shrink_done(m);
        break;
    case MTK_FAIL:
        if (!ce.ready) { ce.alloc_fail = 1; snprintf(ce.fail_why, sizeof ce.fail_why, "%s", m->u.fail.why); }
        else if (ce.stepping) { ce.step_fail = 1; snprintf(ce.step_fail_why, sizeof ce.step_fail_why, "%s", m->u.fail.why); }
        else mlog("The test process refused a command: %s", m->u.fail.why);
        break;
    default: break;
    }
}

/* ======================================================================
 * the loop: the engine's records, then the 1 s and 5 s samples
 * ====================================================================== */
static void sample_1s(void)
{
    long avail, swap = 0;
    double psi = 0;
    int temp, act;
    if (ce.up && ce.ready && !ce.dead && !ce.shrink_pending && !stopping()) {
        avail = mtest_memavail_mib();
        if (mtest_psi_full10(&psi)) psi = 0;
        act = mtest_guard(&c.guard, avail, psi, ce.per_mib);
        pthread_mutex_lock(&g_mu);
        g.st.mem_unreadable = c.guard.unreadable_seen;
        pthread_mutex_unlock(&g_mu);
        if (act == MTG_SHRINK) {
            int keep = -1, w;
            for (w = ce.n - 1; w >= 0; w--) if (ce.live[w]) { keep = w; break; }
            if (keep <= 0) act = MTG_STOP;
            else {
                mtk_msg m;
                mtk_init(&m, MTK_SHRINK);
                m.u.shrink.keep = keep;
                ce.shrink_pending = 1;
                ce.shrink_keep = keep;
                mlog("The desktop is short of memory (%ld MB free): giving back worker %d's area", avail, keep);
                eng_send(&m);
            }
        }
        if (act == MTG_STOP) {
            mlog("%s", c.guard.why);
            end_run(c.guard.why, 1);
        }
    }
    if (ce.up && ce.pid > 0 && !mtest_child_mem(ce.pid, &swap, NULL, NULL) && swap > 0) {
        pthread_mutex_lock(&g_mu);
        if (!g.st.swapped_seen) { g.st.swapped_seen = 1; pthread_mutex_unlock(&g_mu); mlog("Linux moved %ld KB of the test area to swap: those pages are not tested", swap); }
        else pthread_mutex_unlock(&g_mu);
    }
    temp = mtest_dimm_temp_c();
    pthread_mutex_lock(&g_mu);
    g.st.dimm_temp_c = temp;
    if (temp > g.st.dimm_temp_max_c) g.st.dimm_temp_max_c = temp;
    pthread_mutex_unlock(&g_mu);
    if (temp > 85 && !c.temp_warned) {
        c.temp_warned = 1;
        mlog("DIMM temperature %d C (above 85 C): DDR5 doubles its refresh rate there. The test goes on; Stop is one click away.", temp);
    }
    poll_mce(0);
}

static void status_step(void);

/* one pass: wait up to wait_s for the engine's records, take them all, then the samples that are due */
static void pump(double wait_s)
{
    double t;
    mtk_msg m;
    if (ce.up && ce.ev >= 0 && !ce.dead) {
        struct pollfd pf = { ce.ev, POLLIN, 0 };
        int r;
        poll(&pf, 1, (int)(wait_s * 1000));
        for (;;) {
            char why[200];
            size_t before = ce.accn;   /* mtk_recv drops a part record at EOF: what it held names the cut */
            if ((r = mtk_recv(ce.ev, &m, ce.acc, &ce.accn)) != 1) {
                if (r < 0 && before > 0 && !ce.bad[0])
                    snprintf(ce.bad, sizeof ce.bad, "a record cut short at %zu of %d bytes", before, MTK_LEN);
                break;
            }
            if (mtk_check(&m, ce.ready ? ce.n : 0, ce.ready ? ce.words : 0, why, sizeof why)) {
                snprintf(ce.bad, sizeof ce.bad, "%s", why);
                ce.dead = 1;
                break;
            }
            take_record(&m);
        }
        if (r < 0) ce.dead = 1;
    } else nap(wait_s);
    t = now_s();
    pthread_mutex_lock(&g_mu);
    g.st.elapsed_s = t - g.t0;
    g.st.eta_s = g.est_s > g.st.elapsed_s ? g.est_s - g.st.elapsed_s : 0;
    pthread_mutex_unlock(&g_mu);
    if (ce.stepping) status_step();
    if (t - c.t1 >= 1.0) { c.t1 = t; sample_1s(); }
    if (t - c.t5 >= 5.0) { c.t5 = t; edac_check(); }
}

/* ======================================================================
 * start the engine (controller thread): ALLOC, READY
 * ====================================================================== */
static int eng_up(int again)
{
    mtest_size_in in;
    mtest_size_out sz;
    mtk_msg m;
    char why[200], a[32];
    int pid, cmd, ev, w, workers;
    long per;
    double ts;
    size_input(&g.prof, &g.opt, g.ncpu, &in);
    mtest_size(&in, &sz);   /* sized again at every start (ruling R-b) */
    if (sz.refuse) {
        mlog("%s", sz.why);
        end_run(sz.why, 1);
        return -1;
    }
    workers = sz.workers;
    per = sz.per_mib;
    memset(&ce, 0, sizeof ce);
    ce.cmd = ce.ev = -1;
    ce.cur_ri = -1;
    if (mtk_spawn(&pid, &cmd, &ev, why, sizeof why)) {
        char w2[240];
        snprintf(w2, sizeof w2, "the test process could not be started: %s", why);
        mlog("%s", w2);
        end_run(w2, 1);
        return -1;
    }
    ce.pid = pid; ce.cmd = cmd; ce.ev = ev; ce.up = 1;
    pthread_mutex_lock(&g_mu);
    g.eng_pid = pid;
    g.st.phase = 0;
    size_text(a, sizeof a, per * workers);
    snprintf(g.st.status, sizeof g.st.status, "Setting up: locking the test area (%s in %d worker%s)...", a, workers, workers == 1 ? "" : "s");
    pthread_mutex_unlock(&g_mu);
    mtk_init(&m, MTK_ALLOC);
    m.u.alloc.nworkers = workers;
    m.u.alloc.per_mib = per;
    m.u.alloc.gran_mib = getenv("SRS_TEST_MEMTEST_MB") && testing() ? 1 : g.gran_mib;
    m.u.alloc.lock = g.prof.lock && !g.opt.no_lock;
    m.u.alloc.huge = g.prof.huge;
    for (w = 0; w < workers; w++) m.u.alloc.cpu[w] = (uint16_t)g.cpus[w % g.ncpu];
    eng_send(&m);
    ts = now_s();
    while (!ce.ready && !ce.dead && !ce.alloc_fail) {
        if (stopping() && !ce.stop_sent) { ce.stop_sent = 1; ce.stop_t = now_s(); ce.quit_sent = 1; eng_send_type(MTK_STOP); }
        if (ce.stop_sent && now_s() - ce.stop_t > QUIT_WAIT_S) { eng_kill(); return -1; }
        pump(TICK_S);
    }
    if (ce.dead || ce.alloc_fail) {
        if (ce.alloc_fail) {
            char w2[240];
            snprintf(w2, sizeof w2, "the test could not start: %s", ce.fail_why);
            mlog("%s", w2);
            end_run(w2, 1);
        }
        eng_reap();
        return -1;
    }
    if (stopping()) { eng_down(); return -1; }
    {
        char b[32], f[32];
        long left = mtest_memavail_mib();
        pthread_mutex_lock(&g_mu);
        size_text(a, sizeof a, ce.per_mib);
        size_text(b, sizeof b, ce.per_mib * ce.n);
        if (left >= 0) { size_text(f, sizeof f, left); snprintf(g.st.size_line, sizeof g.st.size_line, "%d x %s = %s (%s left free)", ce.n, a, b, f); }
        else snprintf(g.st.size_line, sizeof g.st.size_line, "%d x %s = %s", ce.n, a, b);
        pthread_mutex_unlock(&g_mu);
        mlog("%s test area: %s, %s, ready in %.1f s", again ? "New" : "The", g.st.size_line, g.st.lock_partial ? "not fully locked" : "locked",
             now_s() - ts);
    }
    if (!again) {
        mtest_guard_init(&c.guard, ce.per_mib * ce.n);
        c.start_workers = ce.n;
    } else c.guard.now_mib = ce.per_mib * ce.n;
    return 0;
}

/* ======================================================================
 * the sequence (controller thread)
 * ====================================================================== */
static void status_step(void)
{
    const mtest_step *s;
    char cyc[40], chunk[40] = "";
    pthread_mutex_lock(&g_mu);
    if (g.st.cur_seq < 0) { pthread_mutex_unlock(&g_mu); return; }
    s = &g.prof.step[g.st.row[g.st.cur_seq].step];
    if (g.st.cycles) snprintf(cyc, sizeof cyc, "Cycle %d of %d", g.st.cycle, g.st.cycles);
    else snprintf(cyc, sizeof cyc, "Cycle %d (until Stop)", g.st.cycle);
    if (s->test != MT_FADE && s->chunk_mb > 0) snprintf(chunk, sizeof chunk, " - %ld MB chunks", s->chunk_mb);
    if (s->test == MT_FADE && g.st.hold_left_s > 0)
        snprintf(g.st.status, sizeof g.st.status, "%s: step %d %s - refresh hold: waiting %.0f s", cyc, s->num, test_name(s->test), g.st.hold_left_s);
    else
        snprintf(g.st.status, sizeof g.st.status, "%s: step %d %s%s - %.0f %%", cyc, s->num, test_name(s->test), chunk, g.st.cur_pct);
    pthread_mutex_unlock(&g_mu);
}

/* the end of one step's STEP_END: totals in place of the live counts (g_mu held) */
static void step_totals(int ri, int cyc0)
{
    const mtk_msg *m = &ce.end;
    mtest_row *r = &g.st.row[ri];
    int b;
    r->errors = ce.rbase_err + (long long)m->u.end.errors;
    r->read_errs = ce.rbase_rd + (long long)m->u.end.read_errs;
    r->stored_errs = ce.rbase_st + (long long)m->u.end.stored_errs;
    g.st.errors = ce.base_err + (long long)m->u.end.errors;
    g.st.read_errs = ce.base_rd + (long long)m->u.end.read_errs;
    g.st.stored_errs = ce.base_st + (long long)m->u.end.stored_errs;
    for (b = 0; b < 64; b++) g.st.bit[b] = ce.base_bit[b] + m->u.end.bit[b];
    g.cyc[ri][cyc0 % MTEST_CYCLES_KEPT] += (long long)m->u.end.errors;
    if (m->u.end.rounded_up) r->rounded_up = 1;
    if (m->u.end.nonresident_pages > 0) {
        if ((int)m->u.end.nonresident_pages > g.st.nonresident) g.st.nonresident = (int)m->u.end.nonresident_pages;
        g.st.swapped_seen = 1;
    }
}

static void same_bit_update(void)   /* g_mu held */
{
    int b, lanes = 0;
    for (b = 0; b < 64; b++) if (g.st.bit[b]) lanes++;
    g.st.same_bit = g.st.errors > 0 && lanes == 1;
}

/* one sequence entry: 0 = go on, 1 = the run ends */
static int run_entry(int ri, int cyc0)
{
    const mtest_step *s;
    mtk_msg m;
    int prev, idx, clamped = 0, hung;
    pthread_mutex_lock(&g_mu);
    idx = g.st.row[ri].step;
    pthread_mutex_unlock(&g_mu);
    s = &g.prof.step[idx];
    if (!step_runnable(s)) {
        int first;
        pthread_mutex_lock(&g_mu);
        first = g.st.row[ri].state != MTR_SKIP;
        if (first) {
            g.st.row[ri].state = MTR_SKIP;
            snprintf(g.st.row[ri].why, sizeof g.st.row[ri].why, "%s", s->unavailable[0] ? s->unavailable : "not available");
            g.st.skipped_steps++;
        }
        pthread_mutex_unlock(&g_mu);
        if (first) mlog("Step %d skipped, not available: %s", s->num, s->unavailable[0] ? s->unavailable : "no test");
        return 0;
    }
    if (!ce.up && eng_up(1)) return 1;   /* after a hang: a new engine for the remaining steps */
    if (s->test != MT_FADE) {
        mtest_chunk_words(ce.words, s->chunk_mb, &clamped);
        if (clamped && idx < MTP_MAX_STEPS && !c.chunk_noted[idx]) {
            c.chunk_noted[idx] = 1;
            mlog("Step %d: chunk %ld MB is larger than the area per worker: whole area used", s->num, s->chunk_mb);
        }
    }
    pthread_mutex_lock(&g_mu);
    prev = g.st.row[ri].state;
    if (prev != MTR_FAIL) g.st.row[ri].state = MTR_RUN;
    g.st.cur_seq = ri;
    g.st.cur_pct = 0;
    g.st.hold_left_s = 0;
    g.st.phase = 1;
    ce.base_err = g.st.errors; ce.base_rd = g.st.read_errs; ce.base_st = g.st.stored_errs;
    memcpy(ce.base_bit, g.st.bit, sizeof ce.base_bit);
    ce.rbase_err = g.st.row[ri].errors; ce.rbase_rd = g.st.row[ri].read_errs; ce.rbase_st = g.st.row[ri].stored_errs;
    pthread_mutex_unlock(&g_mu);
    status_step();
    if (record_now("running") < 0) { record_fail_end(); return 1; }   /* on the disk before the step begins */
    mtk_init(&m, MTK_STEP);
    m.u.step.st = *s;
    m.u.step.step = idx;
    m.u.step.seq = ri;
    m.u.step.cycle = cyc0;
    m.u.step.units = 0;
    m.u.step.chunk_words = 0;
    m.u.step.llc_bytes = 0;
    m.u.step.isa = CM_ISA_AUTO;
    m.u.step.hold_s = 0;
    m.u.step.main_pct = g.time_pct;
    m.u.step.nworkers_cross = ce.n;
    ce.stepping = 1; ce.step_end = 0; ce.step_fail = 0; ce.stop_sent = 0; ce.cur_ri = ri; ce.cur_step = idx; ce.hold_seen = 0;
    ce.live_err = ce.live_rd = ce.live_st = 0;
    memset(ce.live_bit, 0, sizeof ce.live_bit);
    memset(ce.done, 0, sizeof ce.done);
    memset(ce.total, 0, sizeof ce.total);
    ce.step_t0 = now_s();
    if (c.nwin == MAX_WIN) { memmove(c.win, c.win + 1, sizeof c.win[0] * (MAX_WIN - 1)); c.nwin--; }
    c.win[c.nwin].ri = ri; c.win[c.nwin].a = kern_now_us(); c.win[c.nwin].b = 0; c.nwin++;
    mtest_wd_start(&ce.wd, ce.live, ce.n, ce.step_t0);
    eng_send(&m);
    hung = -1;
    while (!ce.step_end && !ce.step_fail && !ce.dead) {
        pump(TICK_S);
        if (ce.step_end || ce.step_fail || ce.dead) break;
        if (stopping() && !ce.stop_sent) { ce.stop_sent = 1; ce.stop_t = now_s(); eng_send_type(MTK_STOP); }
        if (ce.stop_sent && now_s() - ce.stop_t > STOP_STEP_S) {
            mlog("The test process did not answer Stop within %.0f s: it was ended", STOP_STEP_S);
            break;
        }
        if (!ce.stop_sent && (hung = mtest_wd_hung(&ce.wd, now_s(), g.wd_s)) >= 0) break;
    }
    c.win[c.nwin - 1].b = kern_now_us();
    ce.stepping = 0;
    pthread_mutex_lock(&g_mu);
    g.st.cur_seq = -1;
    g.st.hold_left_s = 0;
    pthread_mutex_unlock(&g_mu);
    if (ce.step_end) {
        int done = ce.end.u.end.status == MTJ_DONE;
        if (ce.end.u.end.note[0]) mlog("Step %d: %s", s->num, ce.end.u.end.note);
        if (ce.end.u.end.not_counted) mlog("Step %d: %llu mismatches in an area that was dropped were not counted", s->num,
                                           (unsigned long long)ce.end.u.end.not_counted);
        pthread_mutex_lock(&g_mu);
        step_totals(ri, cyc0);
        same_bit_update();
        {
            mtest_row *r = &g.st.row[ri];
            if (r->errors > 0 && r->state != MTR_FAIL && r->state != MTR_CRASH) {
                r->state = MTR_FAIL;
                snprintf(r->why, sizeof r->why, "%lld error%s", r->errors, r->errors == 1 ? "" : "s");
            } else if (r->state == MTR_RUN) {
                if (done) r->state = MTR_DONE;
                else { r->state = prev == MTR_DONE ? MTR_DONE : MTR_WAIT; if (prev != MTR_DONE) snprintf(r->why, sizeof r->why, "stopped before the end of this step"); }
            }
        }
        pthread_mutex_unlock(&g_mu);
        mlog("Step %d %s, cycle %d: %s, %llu error%s", s->num, test_name(s->test), cyc0 + 1, done ? "done" : "stopped",
             (unsigned long long)ce.end.u.end.errors, ce.end.u.end.errors == 1 ? "" : "s");
        return stopping() ? 1 : 0;
    }
    if (ce.step_fail) {   /* the engine refused this step: not run (not an error of the RAM) */
        pthread_mutex_lock(&g_mu);
        if (g.st.row[ri].state == MTR_RUN) {
            g.st.row[ri].state = MTR_SKIP;
            snprintf(g.st.row[ri].why, sizeof g.st.row[ri].why, "not run: %s", ce.step_fail_why);
            g.st.skipped_steps++;
        }
        pthread_mutex_unlock(&g_mu);
        mlog("Step %d was not run: %s", s->num, ce.step_fail_why);
        return stopping() ? 1 : 0;
    }
    if (hung >= 0) {   /* the watchdog (ruling R-b): FAIL, the engine killed, a new one for the remaining steps */
        pthread_mutex_lock(&g_mu);
        g.st.hangs++;
        {   /* a row that failed already keeps its reason: the hang is added to it, never put in its place */
            mtest_row *r = &g.st.row[ri];
            if (r->state == MTR_FAIL || r->state == MTR_CRASH) {
                size_t l = strlen(r->why);
                if (!strstr(r->why, "stopped responding"))
                    snprintf(r->why + l, sizeof r->why - l, "%s", l ? "; then the test stopped responding" : "test stopped responding");
            } else {
                r->state = MTR_FAIL;
                snprintf(r->why, sizeof r->why, "test stopped responding");
            }
        }
        pthread_mutex_unlock(&g_mu);
        mlog("Step %d %s: test stopped responding (worker %d sent nothing for %.0f s); the test process was ended", s->num,
             test_name(s->test), hung, g.wd_s);
        eng_kill();
        if (!stopping()) mlog("A new test process will be started for the remaining steps (the area is sized again)");
        return stopping() ? 1 : 0;
    }
    /* the engine is gone (or did not answer Stop): its end decides */
    if (ce.pid > 0) {
        if (ce.dead) eng_reap(); else eng_kill();
    }
    pthread_mutex_lock(&g_mu);
    {
        mtest_row *r = &g.st.row[ri];
        if (g.st.oom_killed) {
            if (r->state == MTR_RUN) { r->state = prev == MTR_DONE ? MTR_DONE : MTR_WAIT; snprintf(r->why, sizeof r->why, "not finished: Linux's out-of-memory killer ended the test"); }
        } else if (g.st.child_sig) {
            row_fail(ri, g.st.end_why[0] ? g.st.end_why : "the test process ended");
        } else if (r->state == MTR_RUN) {
            r->state = prev == MTR_DONE ? MTR_DONE : MTR_WAIT;
            snprintf(r->why, sizeof r->why, "stopped before the end of this step");
        }
    }
    pthread_mutex_unlock(&g_mu);
    if (!stopping()) end_run("the test process ended", 0);
    return 1;
}

static int late_wait_s(void)
{
    char p[300];
    long v;
    int w;
    snprintf(p, sizeof p, "%s/sys/devices/system/machinecheck/machinecheck0/check_interval", mt_root());
    if (mt_rd_long(p, &v) || v <= 0 || v > LATE_MAX_S) v = LATE_MAX_S;
    w = (int)v;
    return w < LATE_MIN_S ? LATE_MIN_S : w;
}

/* after the last step (the engine already let go): errors the kernel reports late */
static void late_wait(void)
{
    double t0 = now_s(), end = t0 + late_wait_s(), t;
    if (g.opt.skip_late) __atomic_store_n(&g.skip, 1, __ATOMIC_RELEASE);
    pthread_mutex_lock(&g_mu);
    g.st.phase = 2;
    g.st.cur_seq = -1;
    g.st.late_left_s = end - t0;
    pthread_mutex_unlock(&g_mu);
    if (record_now("running") < 0) { record_fail_end(); return; }
    while ((t = now_s()) < end && !stopping()) {
        if (__atomic_load_n(&g.skip, __ATOMIC_ACQUIRE)) {
            double e2 = t0 + 1.0 > t ? t0 + 1.0 : t;   /* at least 1 s: a report being written completes */
            if (e2 < end) {
                end = e2;
                pthread_mutex_lock(&g_mu);
                if (!g.st.late_skipped) { g.st.late_skipped = 1; pthread_mutex_unlock(&g_mu); mlog("The wait for late errors was skipped"); }
                else pthread_mutex_unlock(&g_mu);
            }
        }
        pthread_mutex_lock(&g_mu);
        g.st.late_left_s = end - t > 0 ? end - t : 0;
        snprintf(g.st.status, sizeof g.st.status, "Every step has run. Waiting %.0f s more for errors the kernel reports late "
                 "(Skip ends the wait).", g.st.late_left_s);
        pthread_mutex_unlock(&g_mu);
        pump(TICK_S * 2);
    }
    if (stopping()) { pthread_mutex_lock(&g_mu); g.st.late_skipped = 1; pthread_mutex_unlock(&g_mu); }
}

static void finish(int completed)
{
    int i, stopped, nfail = 0;
    const char *state;
    double t_end;
    if (ce.pid > 0) eng_down();
    stopped = stopping();
    t_end = now_s() + 0.5;   /* after a Stop: keep reading the kernel log a little, a report being written completes */
    while (stopped && c.mw && now_s() < t_end) pump(TICK_S * 2);
    poll_mce(1);
    if (c.mw) { mce_close(c.mw); c.mw = NULL; }
    edac_check();   /* a rise in the last seconds is never missed */
    pthread_mutex_lock(&g_mu);
    for (i = 0; i < g.st.nrows; i++) {
        mtest_row *r = &g.st.row[i];
        if (r->state == MTR_RUN) { r->state = MTR_WAIT; snprintf(r->why, sizeof r->why, "stopped before the end of this step"); }
        if (r->state == MTR_FAIL || r->state == MTR_CRASH) nfail++;
    }
    if (__atomic_load_n(&g.user_stop, __ATOMIC_ACQUIRE)) g.st.stopped = 1;
    if (stopped || !completed) g.st.late_skipped = 1;   /* the full wait for late errors did not happen */
    if (!completed && g.st.cycle > 0) g.st.cycle--;     /* the cycle in progress did not finish */
    same_bit_update();
    g.st.phase = 3;
    g.st.cur_seq = -1;
    g.st.cur_pct = g.st.hold_left_s = g.st.late_left_s = 0;
    g.st.eta_s = 0;
    if (g.st.end_why[0]) snprintf(g.st.status, sizeof g.st.status, "Ended: %s. %lld error%s.", g.st.end_why, g.st.errors, g.st.errors == 1 ? "" : "s");
    else snprintf(g.st.status, sizeof g.st.status, "%s: %lld error%s, %d step%s failed.", g.st.stopped ? "Stopped" : "Finished",
                  g.st.errors, g.st.errors == 1 ? "" : "s", nfail, nfail == 1 ? "" : "s");
    state = completed && !g.st.stopped && !g.st.end_why[0] ? "done" : "stopped";
    pthread_mutex_unlock(&g_mu);
    mlog("%s", g.st.status);
    if (record_now(state) < 0) record_fallback(state);
    pthread_mutex_lock(&g_mu);
    if (g.have_lock) { close(g.lock_fd); g.have_lock = 0; g.lock_fd = -1; }   /* after the final record */
    g.st.running = 0;   /* last: mtest_tick then joins this thread */
    pthread_mutex_unlock(&g_mu);
}

static void *ctl_main(void *arg)
{
    sigset_t sp, old;
    char mwhy[160] = "", tl[200] = "";
    int cyc0, ri, completed = 0, nrows;
    struct timespec zero = { 0, 0 };
    (void)arg;
    sigemptyset(&sp);
    sigaddset(&sp, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &sp, &old);   /* a dead engine gives EPIPE here, never a SIGPIPE that ends SRS */
    /* 3. the kernel log and the EDAC baseline */
    c.mw = mce_open(mwhy, sizeof mwhy);
    c.run_us = kern_now_us();
    mtest_edac_read(&c.edac, 1);
    mtest_timings_line(tl, sizeof tl);
    pthread_mutex_lock(&g_mu);
    g.st.errors_checked = c.mw != NULL;
    g.st.edac_present = c.edac.present;
    g.st.edac_unwatched = c.edac.total > c.edac.n ? c.edac.total - c.edac.n : 0;
    snprintf(g.st.edac_line, sizeof g.st.edac_line, "%s", c.edac.present ? "EDAC: no change" : "EDAC: not present (memory without ECC)");
    snprintf(g.st.timings, sizeof g.st.timings, "%s", tl);
    nrows = g.st.nrows;
    pthread_mutex_unlock(&g_mu);
    if (!c.mw) mlog("Machine-check errors cannot be checked: %s", mwhy[0] ? mwhy : "the kernel log cannot be read");
    edac_lost_note();   /* a counter already unreadable at the start */
    if (g.st.edac_unwatched) mlog("EDAC: %d of %d modules are watched; %d are not", c.edac.n, c.edac.total, g.st.edac_unwatched);
    c.t1 = c.t5 = now_s();
    sample_1s();
    if (g.st.dimm_temp_c > 70) mlog("The DIMMs are at %d C at the start (above 70 C)", g.st.dimm_temp_c);
    /* 4. the engine */
    if (!eng_up(0)) {
        /* 5. the sequence */
        for (cyc0 = 0; !stopping() && (g.cycles == 0 || cyc0 < g.cycles); cyc0++) {
            pthread_mutex_lock(&g_mu);
            g.st.cycle = cyc0 + 1;
            g.cyc_begun = cyc0 + 1;
            for (ri = 0; ri < nrows; ri++) g.cyc[ri][cyc0 % MTEST_CYCLES_KEPT] = 0;
            pthread_mutex_unlock(&g_mu);
            mlog("Cycle %d%s", cyc0 + 1, g.cycles ? "" : " (until Stop)");
            for (ri = 0; ri < nrows && !stopping(); ri++)
                if (run_entry(ri, cyc0)) break;
            if (stopping()) break;
            if (g.cycles && cyc0 + 1 == g.cycles) completed = 1;
        }
        /* 6. let the engine go, then wait for late errors */
        if (ce.pid > 0) eng_down();
        if (completed && !stopping()) late_wait();
    }
    finish(completed);
    while (sigtimedwait(&sp, NULL, &zero) > 0) { }   /* drop a SIGPIPE that may be pending on this thread */
    return NULL;
}

/* ======================================================================
 * public: start, resume, stop, tick
 * ====================================================================== */
static int join_finished(char *why, size_t n)
{
    int running;
    if (!g.have_th) return 0;
    pthread_mutex_lock(&g_mu);
    running = g.st.running;
    pthread_mutex_unlock(&g_mu);
    if (running) { snprintf(why, n, "A memory test is already running in this window."); return -1; }
    pthread_join(g.th, NULL);
    g.have_th = 0;
    return 0;
}

int mtest_start(const mtest_profile *p, const mtest_opts *o, char *why, size_t n)
{
    static int cpus[MTEST_MAX_WORKERS];   /* caller thread only */
    mtest_size_out sz;
    mtest_profile cp;
    int ncpu = 0, fd, i;
    char err[160], *text = NULL;
    if (why && n) why[0] = 0;
    /* 1. refusals: the interlock first (a refused start touches nothing), then bad input, then the lock and the gate */
    if (interlock(why, n) || join_finished(why, n) || check_input(p, o, &sz, cpus, &ncpu, why, n)) return -1;
    fd = rr_lock_take(LOCK_NAME);
    if (fd < 0) {
        if (errno == EWOULDBLOCK) snprintf(why, n, LIVE_WHY);
        else snprintf(why, n, "The run record cannot be written (%s), so a crash could not be told apart from a finished run.", strerror(errno));
        return -1;
    }
    if (lg_blocked(LG_MEMTEST, why, n)) { close(fd); return -1; }   /* take-then-check (A's Task 3a): never both run */
    if (p->text) {
        text = malloc(p->textlen + 1);
        if (!text) { close(fd); snprintf(why, n, "Out of memory."); return -1; }
        memcpy(text, p->text, p->textlen);
        text[p->textlen] = 0;
    }
    cp = *p;
    cp.text = text;
    /* the run's state */
    pthread_mutex_lock(&g_mu);
    free(g.prof.text);
    g.prof = cp;
    g.opt = *o;
    g.cycles = o->cycles >= 0 ? o->cycles : p->cycles;
    g.time_pct = o->time_pct > 0 ? o->time_pct : p->time_pct > 0 ? p->time_pct : 100;
    g.workers_asked = o->workers >= 0 ? o->workers : p->workers;
    memcpy(g.cpus, cpus, sizeof g.cpus);
    g.ncpu = ncpu;
    g.gran_mib = p->lock_gran_mb > 0 ? p->lock_gran_mb : 16;
    g.wd_s = WATCHDOG_S;
    if (testing() && getenv("SRS_TEST_MEMTEST_WATCHDOG")) {
        double w = strtod(getenv("SRS_TEST_MEMTEST_WATCHDOG"), NULL);
        if (w > 0) g.wd_s = w;
    }
    memset(&g.st, 0, sizeof g.st);
    g.nerr = g.nseen = g.nlog = g.log_total = g.cyc_begun = 0;
    memset(g.seen, 0, sizeof g.seen);
    memset(g.cyc, 0, sizeof g.cyc);
    g.st.running = 1;
    g.st.phase = 0;
    g.st.cycles = g.cycles;
    g.st.cur_seq = -1;
    g.st.first_err_s = -1;
    g.st.dimm_temp_c = g.st.dimm_temp_max_c = -1;
    g.st.rec_kind = MT_REC_NONE;
    g.st.rec_own = 1;
    snprintf(g.st.profile_name, sizeof g.st.profile_name, "%s", p->name);
    snprintf(g.st.profile_src, sizeof g.st.profile_src, "%s", p->source);
    g.st.profile_kind = p->kind;
    g.st.nrows = p->nseq < MTEST_MAX_ROWS ? p->nseq : MTEST_MAX_ROWS;
    for (i = 0; i < g.st.nrows; i++) {
        mtest_row *r = &g.st.row[i];
        r->seq = i;
        r->step = p->seq[i];
        r->test = p->step[p->seq[i]].test;
        r->state = MTR_WAIT;
    }
    g.st.workers = sz.workers;
    g.st.per_mib = sz.per_mib;
    g.st.total_mib = sz.total_mib;
    {
        char a[32];
        size_text(a, sizeof a, sz.total_mib);
        snprintf(g.st.status, sizeof g.st.status, "Setting up: locking the test area (%s in %d worker%s)...", a, sz.workers,
                 sz.workers == 1 ? "" : "s");
    }
    {
        mtest_profile *e = malloc(sizeof *e);   /* the estimate: the run's cycles and Time % */
        double bw = 0;
        g.est_s = 0;
        if (e) {
            *e = g.prof;
            e->cycles = g.cycles;
            e->time_pct = g.time_pct;
            if (mtest_ref_bw(&bw)) bw = 0;
            g.est_s = mtest_estimate_s(e, (double)sz.total_mib * 1048576.0, bw);
            free(e);
        }
    }
    g.lock_fd = fd;
    g.have_lock = 1;
    g.t0 = now_s();
    pthread_mutex_unlock(&g_mu);
    memset(&c, 0, sizeof c);
    memset(&ce, 0, sizeof ce);
    ce.cmd = ce.ev = -1;
    __atomic_store_n(&g.stop, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g.skip, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g.user_stop, 0, __ATOMIC_RELEASE);
    /* 2. the minimal record, before anything starts */
    pthread_mutex_lock(&g_mu);
    snap = g.st;
    pthread_mutex_unlock(&g_mu);
    if (record_write(&snap, "running", err, sizeof err)) {
        snprintf(why, n, "The run record cannot be written (%s), so a crash could not be told apart from a finished run.", err);
        goto fail;
    }
    mlog("%s - %d step%s, %d cycle%s%s, %d worker%s x %ld MB. Started", p->name, g.st.nrows, g.st.nrows == 1 ? "" : "s", g.cycles,
         g.cycles == 1 ? "" : "s", g.cycles ? "" : " (until Stop)", sz.workers, sz.workers == 1 ? "" : "s", sz.per_mib);
    if (pthread_create(&g.th, NULL, ctl_main, NULL)) {
        snprintf(why, n, "Memory Test could not start a thread.");
        snap.running = 0;
        record_write(&snap, "stopped", NULL, 0);
        goto fail;
    }
    g.have_th = 1;
    return 0;
fail:
    pthread_mutex_lock(&g_mu);
    g.st.running = 0;
    close(g.lock_fd);
    g.lock_fd = -1;
    g.have_lock = 0;
    pthread_mutex_unlock(&g_mu);
    return -1;
}

int mtest_resume(char *why, size_t n)
{
    snprintf(why, n, "There is no interrupted memory test to resume.");   /* Task 8 */
    return -1;
}

void mtest_stop(void)
{
    if (!g.have_th) return;
    __atomic_store_n(&g.user_stop, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&g.stop, 1, __ATOMIC_RELEASE);
    pthread_join(g.th, NULL);
    g.have_th = 0;
}

void mtest_skip_late_wait(void) { __atomic_store_n(&g.skip, 1, __ATOMIC_RELEASE); }

int mtest_tick(mtest_status *st)
{
    int running;
    pthread_mutex_lock(&g_mu);
    running = g.st.running;
    if (st) *st = g.st;
    pthread_mutex_unlock(&g_mu);
    if (!running && g.have_th) { pthread_join(g.th, NULL); g.have_th = 0; }   /* the final record is written */
    return running;
}

int mtest_active(void)
{
    int r;
    pthread_mutex_lock(&g_mu);
    r = g.st.running;
    pthread_mutex_unlock(&g_mu);
    return r;
}

int mtest_engine_pid(void)
{
    int p;
    pthread_mutex_lock(&g_mu);
    p = g.eng_pid;
    pthread_mutex_unlock(&g_mu);
    return p;
}

int mtest_errors(mtest_err *out, int from, int max)
{
    int k = 0;
    pthread_mutex_lock(&g_mu);
    for (; from >= 0 && from < g.nerr && k < max; from++) out[k++] = g.err[from];
    pthread_mutex_unlock(&g_mu);
    return k;
}

int mtest_cycle_errors(int row, long long *out, int max)
{
    int k = 0, first, cy;
    pthread_mutex_lock(&g_mu);
    if (row >= 0 && row < g.st.nrows) {
        first = g.cyc_begun > MTEST_CYCLES_KEPT ? g.cyc_begun - MTEST_CYCLES_KEPT : 0;
        for (cy = first; cy < g.cyc_begun && k < max; cy++) out[k++] = g.cyc[row][cy % MTEST_CYCLES_KEPT];
    }
    pthread_mutex_unlock(&g_mu);
    return k;
}

/* ======================================================================
 * the verdict (spec 7.3) and the hints (8.3)
 * ====================================================================== */
typedef struct { char *b; size_t n; int k; } rs_t;
static void rs_add(rs_t *r, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void rs_add(rs_t *r, const char *fmt, ...)
{
    size_t l = strlen(r->b);
    va_list ap;
    if (l + 3 >= r->n) return;
    if (r->k++) { snprintf(r->b + l, r->n - l, "; "); l += 2; }
    va_start(ap, fmt);
    vsnprintf(r->b + l, r->n - l, fmt, ap);
    va_end(ap);
}

static const char *s_(long long v) { return v == 1 ? "" : "s"; }

int mtest_verdict(const mtest_status *st, char *sentence, size_t n)
{
    char red[600] = "", orange[600] = "";
    rs_t R = { red, sizeof red, 0 }, O = { orange, sizeof orange, 0 };
    int i, failrow = 0, notrun = 0, all_done = st->nrows > 0, other_red;
    if (n) sentence[0] = 0;
    if (st->running || st->phase != 3) { if (n) snprintf(sentence, n, "not yet - the run is still going"); return MTV_NONE; }
    /* red: any of these */
    if (st->errors > 0) {
        int fr = -1, nr = 0;
        for (i = 0; i < st->nrows; i++) if (st->row[i].errors > 0) { if (fr < 0) fr = i; nr++; }
        if (fr >= 0)
            rs_add(&R, "%lld error%s in %s%s%s (%s)", st->errors, s_(st->errors), test_name(st->row[fr].test),
                   nr > 1 ? " and " : "", nr > 1 ? (nr == 2 ? "1 other step" : "other steps") : "",
                   st->read_errs == st->errors ? "read errors" : st->stored_errs == st->errors ? "stored wrong" : "read errors and stored wrong");
        else rs_add(&R, "%lld error%s", st->errors, s_(st->errors));
    }
    if (st->mce[MCE_C_MEM]) rs_add(&R, "%d machine-check error%s from the memory controller", st->mce[MCE_C_MEM], s_(st->mce[MCE_C_MEM]));
    if (st->mce[MCE_C_FABRIC]) rs_add(&R, "%d machine-check error%s from the fabric or cache, often VSOC/FCLK", st->mce[MCE_C_FABRIC], s_(st->mce[MCE_C_FABRIC]));
    if (st->mce[MCE_C_CORE]) {
        if (!strncmp(st->mce_line, "the error came from CPU core", 28)) rs_add(&R, "%s", st->mce_line);
        else rs_add(&R, "the error came from a CPU core, not the memory - test that core with Core Cycler");
    }
    if (st->mce[MCE_C_UNTIED]) rs_add(&R, "%d machine-check error%s that could not be tied to anything", st->mce[MCE_C_UNTIED], s_(st->mce[MCE_C_UNTIED]));
    if (st->edac_rise) rs_add(&R, "%s", st->edac_line[0] ? st->edac_line : "EDAC: an error count rose");
    if (st->memfail) rs_add(&R, "%d memory-failure line%s from the kernel (it retired a page)", st->memfail, s_(st->memfail));
    if (st->sigbus) rs_add(&R, "the kernel took a page of the test area away (hardware error)");
    for (i = 0; i < st->nrows; i++)
        if (st->row[i].state == MTR_CRASH) rs_add(&R, "step %d (%s): %s", i + 1, test_name(st->row[i].test), st->row[i].why[0] ? st->row[i].why : "PC restarted during this test");
    if (st->hangs) rs_add(&R, "a test stopped responding");
    if (st->child_sig && !st->oom_killed) rs_add(&R, "%s", st->end_why[0] ? st->end_why : "the test process ended");
    for (i = 0; i < st->nrows; i++)
        if (st->row[i].aborts >= 2 && st->row[i].state == MTR_FAIL) rs_add(&R, "step %d: %s", i + 1, st->row[i].why[0] ? st->row[i].why : "SRS itself stopped twice during this test");
    for (i = 0; i < st->nrows; i++) if (st->row[i].state == MTR_FAIL) failrow = i + 1;
    other_red = R.k > 0;
    if (failrow && !other_red)   /* default-deny: a failed row is never less than red */
        rs_add(&R, "step %d (%s) failed: %s", failrow, test_name(st->row[failrow - 1].test), st->row[failrow - 1].why);
    if (R.k) {
        if (st->stop_first_error) rs_add(&R, "stopped at the first error");
        if (n) snprintf(sentence, n, "FAIL - %s", red);
        return MTV_RED;
    }
    /* orange: anything that makes a pass less certain */
    for (i = 0; i < st->nrows; i++) {
        if (st->row[i].state != MTR_DONE) all_done = 0;
        if (st->row[i].state == MTR_WAIT || st->row[i].state == MTR_RUN) notrun++;
    }
    if (st->oom_killed) rs_add(&O, "%s", "Linux's out-of-memory killer ended the test");
    if (st->end_why[0] && !st->oom_killed) rs_add(&O, "%s", st->end_why);
    else if (st->stopped && !st->oom_killed) rs_add(&O, "stopped early");
    if (notrun && !st->stopped && !st->end_why[0]) rs_add(&O, "not every step ran");
    if (!st->stopped && !st->end_why[0] && (st->cycles <= 0 || st->cycle < st->cycles)) rs_add(&O, "not every cycle finished");
    if (st->skipped_steps) rs_add(&O, "%d step%s skipped as not available", st->skipped_steps, s_(st->skipped_steps));
    if (st->lock_partial || st->locked_mib < st->total_mib)
        rs_add(&O, "the area was not fully locked (%ld of %ld MB)", st->locked_mib, st->total_mib);
    if (st->swapped_seen) rs_add(&O, "pages of the area were moved to swap and not tested");
    if (st->pin_failed) rs_add(&O, "%d worker%s could not be pinned to %s CPU", st->pin_failed, s_(st->pin_failed), st->pin_failed == 1 ? "its" : "their");
    if (st->shrink_line[0]) rs_add(&O, "the area was reduced while it ran (less was tested)");
    if (st->late_skipped && !st->stopped && !st->end_why[0]) rs_add(&O, "the wait for late errors was skipped");
    if (!st->errors_checked) rs_add(&O, "the kernel log could not be read, so machine-check errors were not checked");
    if (st->edac_lost) rs_add(&O, "the ECC (EDAC) counts could not be read during the run");
    if (st->edac_unwatched) rs_add(&O, "EDAC watched only some modules (%d not watched)", st->edac_unwatched);
    if (st->log_lost) rs_add(&O, "the kernel log overran, so a machine-check report may have been missed");
    if (st->crashes_untied) rs_add(&O, "the PC went down outside a test step (%d time%s)", st->crashes_untied, s_(st->crashes_untied));
    if (st->stops_untied) rs_add(&O, "SRS ended without Stop outside a test step (%d time%s)", st->stops_untied, s_(st->stops_untied));
    if (!O.k && !all_done) rs_add(&O, "not every step finished");
    if (O.k) {
        if (n) snprintf(sentence, n, "No errors found, but %s.", orange);
        return MTV_ORANGE;
    }
    if (n) snprintf(sentence, n, "PASS - %d cycle%s, 0 errors", st->cycles, s_(st->cycles));
    return MTV_GREEN;
}

static int root_is_btrfs(void)
{
    char p[300], l[512];
    FILE *f;
    int r = 0;
    snprintf(p, sizeof p, "%s/proc/mounts", mt_root());
    if (!(f = fopen(p, "r"))) return 0;
    while (fgets(l, sizeof l, f)) {
        char dev[200], mnt[200], fs[64];
        if (sscanf(l, "%199s %199s %63s", dev, mnt, fs) == 3 && !strcmp(mnt, "/") && !strcmp(fs, "btrfs")) { r = 1; break; }
    }
    fclose(f);
    return r;
}

int mtest_hints(const mtest_status *st, char (*lines)[240], int max)
{
    int k = 0, i, crash = st->crashes_untied > 0;
    long long fade = 0, bw = 0, all = 0;
#define HINT(...) do { if (k < max) snprintf(lines[k++], 240, __VA_ARGS__); } while (0)
    for (i = 0; i < st->nrows; i++) {
        if (st->row[i].state == MTR_CRASH) crash = 1;
        all += st->row[i].errors;
        if (st->row[i].test == MT_FADE) fade += st->row[i].errors;
        if (st->row[i].test == MT_RANDOM || st->row[i].test == MT_BLOCK_MOVE || st->row[i].test == MT_WIDE_MOVE) bw += st->row[i].errors;
    }
    if (mtest_verdict(st, NULL, 0) != MTV_RED && !crash) return 0;
    if (all > 0) {
        int one_place = st->errors >= 3 && (st->same_bit || st->distinct_offsets == 1);
        if (fade == all) {
            if (st->dimm_temp_max_c > 0)
                HINT("Refresh: tREFI too long or tRFC too short, or the DIMMs are too hot. DIMM temperature during the run: %d C.", st->dimm_temp_max_c);
            else HINT("Refresh: tREFI too long or tRFC too short, or the DIMMs are too hot (no DIMM temperature could be read).");
        }
        if (st->read_errs == st->errors)
            HINT("The value in memory was right; reading it came back wrong once. Read path / signal timing.");
        if (one_place)
            HINT("Points at one place: one chip, one contact or one signal line. SRS can't tell which DIMM from here. To find out, test with one DIMM at a time.");
        if (!one_place && bw * 2 > all && fade != all)
            HINT("Usually a timing or voltage that is a little too tight (VDD/VDDQ, tRFC, secondary timings). Loosen the last change and test again.");
    }
    if (root_is_btrfs())
        HINT("Files written while the memory was unstable may be damaged. Check with `sudo btrfs scrub start -B /` (SRS does not run it).");
#undef HINT
    return k;
}
