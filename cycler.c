/* cycler.c - the Core Cycler run engine (see cycler.h).
 *
 * One controller thread runs the sequence: for each core (in the order asked), for each thread step (first thread,
 * second thread, both: as the Threads option says), for each checked load: write the run record, start one worker per
 * CPU thread of the step (pinned there; the other CPUs stay idle), watch it for the step's time, stop it. A core fails
 * on a wrong result, on a load that stops responding (no finished pass for 10 s: the watchdog) or on a machine-check
 * error the kernel logs for one of its CPUs; then the run moves on to the next core. After the last core it waits
 * min(check_interval, 300) s for errors the kernel reports late (skippable): an error naming a core that already passed
 * fails it ("error reported after its turn"). Overnight repeats the cores until Stop.
 *
 * Locking: g_mu guards g.st (everything cc_tick copies) and g.step_t0. The controller is the only thread that changes
 * g.st once the run is going; it takes g_mu for each change. Each worker has its own heap block (worker) with atomics
 * that only it writes (passes, wrong results, last pass time, state) and a run flag that only the controller writes.
 * The block is reference-counted (controller + worker): a worker abandoned by the watchdog keeps its block until it
 * returns, so it never touches freed memory. cc_start / cc_resume / cc_stop / cc_tick / cc_skip_late_wait come from
 * one caller thread (the GUI's or the CLI's), which also owns g.th / g.have_th.
 *
 * Test hooks (SRS_TESTING=1 only): SRS_TEST_SYSFS_ROOT (topology, clocks, k10temp, check_interval), SRS_TEST_CYCLER_SECS
 * (seconds per load), SRS_TEST_CYCLER_KMSG (mce_watch), SRS_TEST_CYCLER_FAULT and SRS_TEST_CYCLER_KAT (cpu_loads),
 * SRS_TEST_CYCLER_HANG=<load id> (that load's worker sleeps 2 s without a pass and without looking at Stop) and
 * SRS_TEST_CYCLER_WATCHDOG=<seconds> (instead of 10), SRS_TEST_CYCLER_FAULT_AT_STOP=1 (the pass cut short by Stop reports one
 * wrong result: a wrong result found just before Stop).
 *
 * One run at a time on the PC: a run holds flock(LOCK_EX) on core-cycler.lock in the state folder for as long as it goes
 * (the lock = "its owner is alive", whatever happens to pid numbers). The record carries the pid, the boot_id and the
 * boot time (see boot_kind), so a
 * record still saying "running" tells apart a run going in another SRS window (lock held), a crash of the PC (another
 * boot_id) and SRS ending without Stop on the same boot (lock free).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cycler.h"
#include "cpu_loads.h"
#include "mce_watch.h"
#include "tjson.h"
#include "sec.h"
#include "burner.h"      /* burn_active */
#include "bench_gpu.h"   /* gpu_busy */
#include "gpu_tune_run.h"   /* gtr_running: an SRS Burner search (its child process or srs-burnerd) */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define WATCHDOG_S 10.0
#define STOP_WAIT_S 2.0      /* a stopped worker ends within one sweep (milliseconds); 2 s without it = not responding */
#define TICK_S 0.05          /* the controller's loop */
#define LATE_MAX_S 300
#define LATE_MIN_S 2         /* mce_watch completes a report after 1 s of quiet: always wait a little after the last step */

static const char *const thread_word[3] = { "first thread", "second thread", "both threads" };

/* ======================================================================
 * small helpers
 * ====================================================================== */
static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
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

/* the made-up root (same rule as cpu_topo.c): honoured only when SRS_TESTING=1, and "/" is the real root */
static const char *cc_root(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    if (!testing()) return "";
    return r && r[0] == '/' && r[1] && strlen(r) < 200 ? r : "";
}

static int rd_int(const char *path, long *v)
{
    char b[64], *e;
    FILE *f = fopen(path, "r");
    long n;
    if (!f) return -1;
    if (!fgets(b, sizeof b, f)) { fclose(f); return -1; }
    fclose(f);
    n = strtol(b, &e, 10);
    if (e == b) return -1;
    *v = n;
    return 0;
}

static const char *load_name(int l) { return l >= 0 && l < CL_N ? cl_name[l] : "-"; }

/* ======================================================================
 * the engine's state
 * ====================================================================== */
typedef struct worker {
    int refs;                   /* atomic: controller + thread; the last one out frees the block */
    int cpu, load;
    volatile int run;           /* 1 = keep going (cl_pass polls it); written by the controller only */
    long bad, passes;           /* atomic, written by the worker */
    long long last_us;          /* atomic: CLOCK_MONOTONIC microseconds of the last finished pass, 0 = none yet */
    int fail;                   /* atomic: 0, W_NOPIN, W_NOLOAD */
    int ended;                  /* atomic: 1 = the thread is about to return */
    pthread_t th;
} worker;
enum { W_NOPIN = 1, W_NOLOAD };

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    cc_status st;               /* g_mu */
    double step_t0;             /* g_mu: when the running step began */
    cc_cfg cfg;                 /* set before the controller starts, read-only while it runs */
    ct_core all[CT_MAX_CORES];
    int nall;
    int order[CT_MAX_CORES];    /* row -> index in all[] (-1 = the core is gone: Resume on a changed CPU) */
    int loads[CL_N], nloads;
    int step_s;
    double wd_s;
    char hwmon[300];            /* the k10temp folder, "" = none */
    char rec_err[100];          /* g_mu: why the last record write failed, "" = it did not */
    mce_watch *mw;              /* the controller's (cc_start / cc_resume open it before the controller starts) */
    int start_row;              /* where the controller begins (Resume: the row after the crashed one) */
    int stop, skip;             /* atomic: Stop (or the run ending itself early, g.st.end_why), skip the late-error wait */
    int fault_at_stop;          /* test hook SRS_TEST_CYCLER_FAULT_AT_STOP, read-only while running */
    int lock_fd, have_lock;     /* g_mu: the run lock (held from begin to the end of finish) */
    pthread_t th;               /* caller thread only */
    int have_th;
    cs_read co;                 /* caller thread only: the CO reading for the next start / resume (cc_co_reading) */
    int have_co;
} g;

/* ======================================================================
 * the run record: ~/.local/state/srs/core-cycler-run.json
 * ====================================================================== */
static int mkdirs(const char *path, mode_t mode)   /* as gpu_tune_run.c */
{
    char p[512];
    size_t i;
    snprintf(p, sizeof p, "%s", path);
    for (i = 1; p[i]; i++) if (p[i] == '/') { p[i] = 0; mkdir(p, 0700); p[i] = '/'; }
    return mkdir(p, mode) && errno != EEXIST ? -1 : 0;
}

/* the gpu_tune_run.c base_dir pattern: $XDG_STATE_HOME/srs or ~/.local/state/srs, made 0700 when mk */
static const char *base_dir(char *b, size_t n, const char *env, const char *dflt, int mk)
{
    const char *x = getenv(env), *h = getenv("HOME");
    if (x && *x == '/') snprintf(b, n, "%s/srs", x);
    else snprintf(b, n, "%s/%s/srs", h && *h ? h : ".", dflt);
    if (mk) mkdirs(b, 0700);
    return b;
}

static const char *record_path(char *b, size_t n, int mk)
{
    char d[480];
    snprintf(b, n, "%s/core-cycler-run.json", base_dir(d, sizeof d, "XDG_STATE_HOME", ".local/state", mk));
    return b;
}

static const char *lock_path(char *b, size_t n, int mk)
{
    char d[480];
    snprintf(b, n, "%s/core-cycler.lock", base_dir(d, sizeof d, "XDG_STATE_HOME", ".local/state", mk));
    return b;
}

/* this boot's identity, two kinds kept apart: uuid = /proc/sys/kernel/random/boot_id (exact), btime = the boot time
   from /proc/stat (only a hint: it moves when the clock is stepped); "" = not readable.
   Test hook (SRS_TESTING=1): SRS_TEST_CYCLER_BOOT=none (neither readable) or btime (boot_id not readable) */
static void boot_ident(char *uuid, size_t un, char *bt, size_t bn)
{
    const char *h = testing() ? getenv("SRS_TEST_CYCLER_BOOT") : NULL;
    char line[128];
    FILE *f;
    uuid[0] = bt[0] = 0;
    if (h && !strcmp(h, "none")) return;
    if (!(h && !strcmp(h, "btime")) && (f = fopen("/proc/sys/kernel/random/boot_id", "r"))) {
        if (!fgets(uuid, (int)un, f)) uuid[0] = 0;
        fclose(f);
        uuid[strcspn(uuid, "\n")] = 0;
    }
    if (!(f = fopen("/proc/stat", "r"))) return;
    while (fgets(line, sizeof line, f)) {
        long long t;
        if (sscanf(line, "btime %lld", &t) == 1 && t > 0) { snprintf(bt, bn, "%lld", t); break; }
    }
    fclose(f);
}

/* the record's boot against this one: like kinds only. Both boot_ids known: equal = same boot (ABORTED), different = the
   PC restarted (CRASH). Otherwise both btimes known: equal = same boot, different = cannot tell (UNSURE: the clock may
   have been stepped). No kind in common: UNSURE */
static int boot_kind(const char *ruuid, const char *rbt)
{
    char uuid[64], bt[32];
    boot_ident(uuid, sizeof uuid, bt, sizeof bt);
    if (ruuid[0] && uuid[0]) return strcmp(ruuid, uuid) ? CC_REC_CRASH : CC_REC_ABORTED;
    if (rbt[0] && bt[0]) return strcmp(rbt, bt) ? CC_REC_UNSURE : CC_REC_ABORTED;
    return CC_REC_UNSURE;
}

/* the run lock: an fd holding flock(LOCK_EX), or -1 (errno EWOULDBLOCK: another process holds it) */
static int lock_take(void)
{
    char p[600];
    int fd, i, e;
    if ((fd = open(lock_path(p, sizeof p, 1), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600)) < 0) return -1;
    for (i = 0; i < 5; i++) {   /* a reader's short LOCK_SH probe (cc_record_get) is not a run: try a few times */
        if (!flock(fd, LOCK_EX | LOCK_NB)) return fd;
        if (errno != EWOULDBLOCK && errno != EINTR) break;
        nap(0.02);
    }
    e = errno;
    close(fd);
    errno = e;
    return -1;
}

/* a shared hold on the run lock for reading the record: fd >= 0 = held (no run can start meanwhile), -1 and *busy = 1 =
   a live run holds it (another process, or this one through its own descriptor), -1 and *busy = 0 = no lock file */
static int lock_share(int *busy)
{
    char p[600];
    int fd = open(lock_path(p, sizeof p, 0), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    *busy = 0;
    if (fd < 0) return -1;
    if (flock(fd, LOCK_SH | LOCK_NB)) { *busy = errno == EWOULDBLOCK; close(fd); return -1; }
    return fd;
}

/* a whole file to a new name, synced, renamed over the old one, the folder synced (gpu_tune_run.c write_synced: a reader
   never sees half a file, and the record is on the disk before the step begins). 0 = done; -1 = not written (errno);
   -2 = in place, but the folder could not be synced (errno) */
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
    if (rc) { unlink(tmp); errno = e; return -1; }
    snprintf(dir, sizeof dir, "%s", path);
    if ((sl = strrchr(dir, '/'))) {
        *sl = 0;
        if ((fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) < 0) return -2;
        if (fsync(fd)) { e = errno; close(fd); errno = e; return -2; }
        close(fd);
    }
    return 0;
}

static void j_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') fprintf(f, "\\%c", c);
        else if (c < 0x20) fprintf(f, "\\u%04x", c);
        else fputc(c, f);
    }
    fputc('"', f);
}

/* the record's text (malloc'd, NULL = out of memory) from a copy of the status */
static char *record_body(const cc_status *st, const cc_cfg *c, const char *state)
{
    char *buf = NULL, uuid[64], bt[32];
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    int i;
    if (!f) return NULL;
    boot_ident(uuid, sizeof uuid, bt, sizeof bt);
    fprintf(f, "{\"srs_core_cycler\":1,\"state\":");
    j_str(f, state);
    fprintf(f, ",\"pid\":%d,\"boot_id\":", (int)getpid());
    j_str(f, uuid);
    fprintf(f, ",\"btime\":");
    j_str(f, bt);
    fprintf(f, ",\"end_why\":");
    j_str(f, st->end_why);
    fprintf(f, ",\"preset\":%d,\"minutes\":%d,\"loads\":%u,\"threads\":%d,\"ncores\":%d,\"cores\":[", c->preset, c->minutes,
            c->loads, c->threads, c->ncores);
    for (i = 0; i < c->ncores && i < CT_MAX_CORES; i++) fprintf(f, "%s%d", i ? "," : "", c->cores[i]);
    fprintf(f, "],\"crashes_untied\":%d,\"stops_untied\":%d", st->crashes_untied, st->stops_untied);
    fprintf(f, ",\"round\":%d,\"phase\":%d,\"cur_core\":%d,\"cur_load\":%d,\"cur_thread_step\":%d,\"shared_mce\":%d,\"other_mce\":%d,"
               "\"errors_checked\":%d,\"log_lost\":%d,\"late_skipped\":%d,\"errors_why\":", st->round, st->phase, st->cur_core,
            st->cur_load, st->cur_thread_step, st->shared_mce, st->other_mce, st->errors_checked, st->log_lost, st->late_skipped);
    j_str(f, st->errors_why);
    fprintf(f, ",\"co_state\":%d,\"co_line\":", st->co_state);
    j_str(f, st->co_line);
    fprintf(f, ",\"co_changed\":");
    j_str(f, st->co_changed);
    fprintf(f, ",\"co_resume_line\":");
    j_str(f, st->co_resume_line);
    fprintf(f, ",\"rows\":[");
    for (i = 0; i < st->nrows; i++) {
        const cc_row *r = &st->row[i];
        fprintf(f, "%s\n{\"core\":%d,\"state\":%d,\"failed_load\":%d,\"failed_after_ms\":%d,\"mce\":%d,\"top_mhz\":%d,\"max_temp_c\":%d,"
                   "\"late\":%d,\"aborts\":%d,\"co\":%d,\"co_next\":%d,\"why\":", i ? "," : "", r->core, r->state, r->failed_load,
                r->failed_after_s < 0 ? -1 : (int)(r->failed_after_s * 1000 + 0.5), r->mce, r->top_mhz, r->max_temp_c, r->late, r->aborts, r->co,
                r->co_next);
        j_str(f, r->why);
        fputc('}', f);
    }
    fprintf(f, "]}\n");
    if (fclose(f) || !buf) { free(buf); return NULL; }
    return buf;
}

static int record_write(const cc_status *st, const cc_cfg *c, const char *state, char *err, size_t en)
{
    char path[600], *buf = record_body(st, c, state);
    int rc;
    if (!buf) { if (err) snprintf(err, en, "out of memory"); return -1; }
    rc = write_synced(record_path(path, sizeof path, 1), buf);
    if (rc == -1 && err) snprintf(err, en, "%s", strerror(errno));   /* -2: in place, so no "not written" */
    free(buf);
    return rc == -1 ? -1 : 0;   /* -2 (folder not synced): the record is in place; the next write tries again */
}

/* the controller's record write: a copy of the status under the lock, the write without it. 0 = written (perhaps
   without the folder sync), -1 = not written (the status line says so until a write works again) */
static int record_now(const char *state)
{
    static cc_status snap;   /* controller thread only (or the caller before / after it) */
    char err[160];
    int rc;
    pthread_mutex_lock(&g_mu);
    snap = g.st;
    pthread_mutex_unlock(&g_mu);
    err[0] = 0;
    rc = record_write(&snap, &g.cfg, state, err, sizeof err);
    if (rc && !err[0]) snprintf(err, sizeof err, "unknown error");
    pthread_mutex_lock(&g_mu);
    snprintf(g.rec_err, sizeof g.rec_err, "%s", err);
    pthread_mutex_unlock(&g_mu);
    return rc;
}

/* a record write that matters failed: end the run (as stopped) with the plain reason, so a crash is never tied to a
   core the record does not name */
static void record_fail_end(void)
{
    pthread_mutex_lock(&g_mu);
    if (!g.st.end_why[0])
        snprintf(g.st.end_why, sizeof g.st.end_why, "the run record could not be written, so a crash could not be tied to the right core");
    pthread_mutex_unlock(&g_mu);
    __atomic_store_n(&g.stop, 1, __ATOMIC_RELEASE);
}

/* the final record could not be written the usual way (new file + rename): the old one still says "running" and would
   read as a crash at the next start. Rewrite it in place (works in a read-only folder), else remove it (works on a full
   disk); else say so. 0 = the old record no longer says "running" */
static int record_fallback(const char *state)
{
    static cc_status snap;   /* controller thread only */
    char path[600], *buf;
    int fd, ok = 0, e = 0;
    pthread_mutex_lock(&g_mu);
    snap = g.st;
    pthread_mutex_unlock(&g_mu);
    record_path(path, sizeof path, 0);
    if ((buf = record_body(&snap, &g.cfg, state)) && (fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC | O_NOFOLLOW)) >= 0) {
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
    if (ok) return 0;
    if (!unlink(path) || errno == ENOENT) {   /* the removal on the disk too, or a crash could bring back "running" */
        char dir[600], *sl;
        snprintf(dir, sizeof dir, "%s", path);
        if ((sl = strrchr(dir, '/'))) {
            *sl = 0;
            if ((fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) { if (fsync(fd)) { /* best effort */ } close(fd); }
        }
        return 0;
    }
    e = errno;
    pthread_mutex_lock(&g_mu);
    snprintf(g.st.end_why, sizeof g.st.end_why, "the run record could not be written, and the old one could not be cleared either "
             "(%s): it may wrongly read as a crash at the next start", strerror(e));
    pthread_mutex_unlock(&g_mu);
    return -1;
}

static int jnum(const char *obj, const char *key, int dflt)
{
    int v;
    return tj_num(tj_key(obj, key), &v) ? v : dflt;
}

#define AGAIN_WHY "SRS stopped on this core once before: if you Resume, that core is marked failed."

static int row_of_core_in(const cc_status *st, int core)
{
    int i;
    for (i = 0; core >= 0 && i < st->nrows; i++) if (st->row[i].core == core) return i;
    return -1;
}

static char *slurp_record(void)
{
    char path[600], *buf;
    struct stat sb;
    FILE *f;
    size_t n;
    record_path(path, sizeof path, 0);
    if (stat(path, &sb) || sb.st_size <= 0 || sb.st_size > (1 << 20) || !(f = fopen(path, "r"))) return NULL;
    buf = malloc((size_t)sb.st_size + 1);
    n = buf ? fread(buf, 1, (size_t)sb.st_size, f) : 0;
    fclose(f);
    if (buf) buf[n] = 0;
    return buf;
}

/* the record as it is on the disk: 1 = there is one. kind = CC_REC_*, phase = the phase it was written in.
   run_locked = the caller holds the run lock itself (cc_resume); otherwise the record is read under a shared hold on it,
   so no run can start between "nobody holds the lock" and the reading */
static int record_read(cc_status *st, cc_cfg *cfg, int *kind, int *phase, int run_locked)
{
    char state[32], ruuid[64], rbt[32], *buf;
    const char *rows, *cores;
    int i, k = CC_REC_DONE, own, live = 0, sfd = -1, again = 0;
    pthread_mutex_lock(&g_mu);
    own = g.have_lock;
    pthread_mutex_unlock(&g_mu);
    if (!run_locked) {
        if (own) live = 1;
        else sfd = lock_share(&live);
    }
    buf = slurp_record();
    if (sfd >= 0) { flock(sfd, LOCK_UN); close(sfd); }
    if (!buf) return 0;
    if (!tj_text(tj_key(buf, "state"), state, sizeof state)) { free(buf); return 0; }
    if (!strcmp(state, "stopped")) k = CC_REC_STOPPED;
    else if (!strcmp(state, "running")) {
        ruuid[0] = rbt[0] = 0;
        tj_text(tj_key(buf, "boot_id"), ruuid, sizeof ruuid);
        tj_text(tj_key(buf, "btime"), rbt, sizeof rbt);
        k = live ? CC_REC_LIVE : boot_kind(ruuid, rbt);   /* live: its owner is alive, not a crash */
    }
    if (kind) *kind = k;
    if (phase) *phase = jnum(buf, "phase", 0);
    if (cfg) {
        memset(cfg, 0, sizeof *cfg);
        cfg->preset = jnum(buf, "preset", CC_QUICK);
        cfg->minutes = jnum(buf, "minutes", 0);
        cfg->loads = (unsigned)jnum(buf, "loads", 0);
        cfg->threads = jnum(buf, "threads", CC_T_ONE);
        cfg->ncores = jnum(buf, "ncores", 0);
        if (cfg->ncores < 0 || cfg->ncores > CT_MAX_CORES) cfg->ncores = 0;
        cores = tj_key(buf, "cores");
        for (i = 0; i < cfg->ncores; i++) {
            int v;
            cfg->cores[i] = tj_num(tj_at(cores, i), &v) ? v : 0;
        }
    }
    if (st) {
        int ph = jnum(buf, "phase", 0);
        memset(st, 0, sizeof *st);
        st->phase = 2;
        st->rec_kind = k;
        st->rec_own = k == CC_REC_LIVE && own;
        st->round = jnum(buf, "round", 1);
        st->cur_core = jnum(buf, "cur_core", -1);
        st->cur_load = jnum(buf, "cur_load", -1);
        st->cur_thread_step = jnum(buf, "cur_thread_step", -1);
        st->shared_mce = jnum(buf, "shared_mce", 0);
        st->other_mce = jnum(buf, "other_mce", 0);
        st->errors_checked = jnum(buf, "errors_checked", 0);
        st->log_lost = jnum(buf, "log_lost", 0) != 0;
        st->late_skipped = jnum(buf, "late_skipped", 0);
        st->crashes_untied = jnum(buf, "crashes_untied", 0);
        st->stops_untied = jnum(buf, "stops_untied", 0);
        if (st->crashes_untied < 0) st->crashes_untied = 0;
        if (st->stops_untied < 0) st->stops_untied = 0;
        st->stopped = k == CC_REC_STOPPED;
        tj_text(tj_key(buf, "errors_why"), st->errors_why, sizeof st->errors_why);
        tj_text(tj_key(buf, "end_why"), st->end_why, sizeof st->end_why);
        st->co_state = jnum(buf, "co_state", -1);
        if (st->co_state < COS_UNREAD || st->co_state > COS_NOT_ASKED || !tj_text(tj_key(buf, "co_line"), st->co_line, sizeof st->co_line)) {
            st->co_state = COS_FAILED;   /* a record from before the CO read */
            snprintf(st->co_line, sizeof st->co_line, "CO: not recorded for this run");
        }
        tj_text(tj_key(buf, "co_changed"), st->co_changed, sizeof st->co_changed);
        tj_text(tj_key(buf, "co_resume_line"), st->co_resume_line, sizeof st->co_resume_line);
        rows = tj_key(buf, "rows");
        for (i = 0; i < CT_MAX_CORES; i++) {
            const char *r = tj_at(rows, i);
            cc_row *w = &st->row[i];
            int ms;
            if (!r) break;
            w->core = jnum(r, "core", -1);
            w->state = jnum(r, "state", CC_WAIT);
            if (w->state < CC_WAIT || w->state > CC_SKIP) w->state = CC_WAIT;
            w->failed_load = jnum(r, "failed_load", -1);
            ms = jnum(r, "failed_after_ms", -1);
            w->failed_after_s = ms < 0 ? -1 : ms / 1000.0;
            w->mce = jnum(r, "mce", 0);
            w->top_mhz = jnum(r, "top_mhz", 0);
            w->max_temp_c = jnum(r, "max_temp_c", -1);
            w->late = jnum(r, "late", 0);
            w->aborts = jnum(r, "aborts", 0);
            w->co = jnum(r, "co", CS_CO_NONE);
            if (w->co < CS_CO_MIN || w->co > CS_CO_MAX) w->co = CS_CO_NONE;
            w->co_next = jnum(r, "co_next", CS_CO_NONE);
            if (w->co_next < CS_CO_MIN || w->co_next > CS_CO_MAX) w->co_next = CS_CO_NONE;
            tj_text(tj_key(r, "why"), w->why, sizeof w->why);
        }
        st->nrows = i;
        {
            int r = row_of_core_in(st, st->cur_core);
            again = r >= 0 && st->row[r].state == CC_RUN && st->row[r].aborts >= 1;
        }
        switch (k) {
        case CC_REC_LIVE:
            snprintf(st->status, sizeof st->status, own ? "A Core Cycler run is going." : "A Core Cycler run is going in another SRS window.");
            break;
        case CC_REC_CRASH:
            if (st->cur_core >= 0)
                snprintf(st->status, sizeof st->status, "The last Core Cycler run ended while core %d was running %s - probably a crash: "
                         "that core is not stable at its CO.", st->cur_core, load_name(st->cur_load));
            else if (ph == 1)
                snprintf(st->status, sizeof st->status, "The last Core Cycler run ended while it waited for late errors, after every core "
                         "had its turn - probably a crash while the PC was idle.");
            else
                snprintf(st->status, sizeof st->status, "The last Core Cycler run ended before a load began - probably a crash.");
            break;
        case CC_REC_ABORTED:
            if (st->cur_core >= 0)
                snprintf(st->status, sizeof st->status, "SRS stopped without Stop while core %d was running %s (the PC did not restart). "
                         "%s", st->cur_core, load_name(st->cur_load), again ? AGAIN_WHY : "If you did not close SRS, that core may be unstable.");
            else
                snprintf(st->status, sizeof st->status, "The last Core Cycler run ended early: SRS stopped without Stop (the PC did not "
                         "restart).");
            break;
        case CC_REC_UNSURE:
            if (st->cur_core >= 0)
                snprintf(st->status, sizeof st->status, "The run ended while core %d was running %s; SRS cannot tell whether the PC "
                         "restarted. %s", st->cur_core, load_name(st->cur_load), again ? AGAIN_WHY : "Resume tests that core again.");
            else
                snprintf(st->status, sizeof st->status, "The last Core Cycler run ended early; SRS cannot tell whether the PC restarted.");
            break;
        default:
            snprintf(st->status, sizeof st->status, "The last Core Cycler run %s%s%s.", k == CC_REC_STOPPED ? "was stopped" : "finished",
                     st->end_why[0] ? ": " : "", st->end_why);
        }
    }
    free(buf);
    return 1;
}

int cc_record_get(cc_status *st, cc_cfg *cfg, int *crashed)
{
    int k = CC_REC_NONE;
    if (!record_read(st, cfg, &k, NULL, 0)) return 0;
    if (crashed) *crashed = k == CC_REC_CRASH || k == CC_REC_ABORTED || k == CC_REC_UNSURE;
    return 1;
}

void cc_record_clear(void)
{
    char path[600];
    unlink(record_path(path, sizeof path, 0));
}

/* ======================================================================
 * clock and temperature
 * ====================================================================== */
static void find_k10temp(void)
{
    char d[300], p[400], name[64];
    DIR *dir;
    struct dirent *e;
    g.hwmon[0] = 0;
    snprintf(d, sizeof d, "%s/sys/class/hwmon", cc_root());
    if (!(dir = opendir(d))) return;
    while ((e = readdir(dir))) {
        FILE *f;
        if (strncmp(e->d_name, "hwmon", 5)) continue;
        snprintf(p, sizeof p, "%s/%s/name", d, e->d_name);
        if (!(f = fopen(p, "r"))) continue;
        name[0] = 0;
        if (!fgets(name, sizeof name, f)) name[0] = 0;
        fclose(f);
        name[strcspn(name, "\n")] = 0;
        if (!strcmp(name, "k10temp")) { snprintf(g.hwmon, sizeof g.hwmon, "%s/%s", d, e->d_name); break; }
    }
    closedir(dir);
}

/* the highest of Tctl (temp1) and the Tccd sensors (temp3 and up) in whole C, -1 = none readable */
static int read_temp(void)
{
    char p[400];
    long v;
    int i, best = -1;
    if (!g.hwmon[0]) return -1;
    for (i = 1; i <= 12; i++) {
        if (i == 2) continue;   /* temp2 = Tdie on older kernels: the same as Tctl without the offset */
        snprintf(p, sizeof p, "%s/temp%d_input", g.hwmon, i);
        if (!rd_int(p, &v) && v > 0 && v / 1000 > best) best = (int)(v / 1000);
    }
    return best;
}

static int read_mhz(int cpu)
{
    char p[300];
    long v;
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", cc_root(), cpu);
    return rd_int(p, &v) || v <= 0 ? 0 : (int)(v / 1000);
}

static void sample(int ri, const int *cpus, int ncpu)
{
    int i, mhz = 0, t = read_temp();
    for (i = 0; i < ncpu; i++) { int m = read_mhz(cpus[i]); if (m > mhz) mhz = m; }
    pthread_mutex_lock(&g_mu);
    if (mhz > g.st.row[ri].top_mhz) g.st.row[ri].top_mhz = mhz;
    if (t > g.st.row[ri].max_temp_c) g.st.row[ri].max_temp_c = t;
    pthread_mutex_unlock(&g_mu);
}

/* ======================================================================
 * machine-check errors
 * ====================================================================== */
static int row_of_core(int core)
{
    int i;
    for (i = 0; i < g.st.nrows; i++) if (g.st.row[i].core == core) return i;
    return -1;
}

static void set_fail(cc_row *r, int load, double after, const char *why)
{
    r->state = CC_FAIL;
    r->failed_load = load;
    r->failed_after_s = after;
    snprintf(r->why, sizeof r->why, "%s", why);
}

/* g_mu held. 1 = a row's verdict changed */
static int attribute(const mce_event *ev)
{
    int k, ri;
    cc_row *r;
    if (ev->shared || ev->cpu < 0) { g.st.shared_mce++; return 0; }   /* not tied to a core: never a row FAIL */
    k = ct_core_of_cpu(g.all, g.nall, ev->cpu);
    ri = k < 0 ? -1 : row_of_core(g.all[k].index);
    if (ri < 0) { g.st.other_mce++; return 0; }
    r = &g.st.row[ri];
    r->mce++;
    switch (r->state) {
    case CC_RUN: set_fail(r, g.st.cur_load, now_s() - g.step_t0, "machine-check error"); return 1;
    case CC_PASS: set_fail(r, -1, -1, "error reported after its turn"); r->late = 1; return 1;
    case CC_WAIT: set_fail(r, -1, -1, "machine-check error before its turn"); return 1;   /* design 5.2: a new error for that core */
    default: return 0;   /* already FAIL (keeps its first reason) or SKIP */
    }
}

/* the reports completed since the last call, tied to rows; 1 = a row's verdict changed */
static int poll_mce(int flush)
{
    mce_event ev[32];
    int n, i, changed = 0;
    if (!g.mw) return 0;
    do {
        n = flush ? mce_flush(g.mw, ev, 32) : mce_poll(g.mw, ev, 32);
        if (n > 0) {
            pthread_mutex_lock(&g_mu);
            for (i = 0; i < n; i++) changed |= attribute(&ev[i]);
            pthread_mutex_unlock(&g_mu);
        }
    } while (n == 32);
    if (mce_lost(g.mw)) {   /* the kernel log overran: a report may be gone - never a clean pass without saying so */
        pthread_mutex_lock(&g_mu);
        if (!g.st.log_lost) { g.st.log_lost = 1; changed = 1; }   /* kept in the record (and through Resume) */
        pthread_mutex_unlock(&g_mu);
    }
    return changed;
}

/* while running: a verdict an error changed goes to the disk at once (a late FAIL must survive a crash in the wait) */
static void poll_mce_rec(void)
{
    if (poll_mce(0) && record_now("running") < 0) record_fail_end();   /* a late FAIL must never come back as a Pass */
}

/* ======================================================================
 * workers
 * ====================================================================== */
static long long now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void w_unref(worker *w)
{
    if (__atomic_sub_fetch(&w->refs, 1, __ATOMIC_ACQ_REL) == 0) free(w);
}

static int pin_self(int cpu)
{
    cpu_set_t *set;
    size_t sz;
    int rc;
    if (cpu < 0 || cpu > 65535 || !(set = CPU_ALLOC(cpu + 1))) return -1;
    sz = CPU_ALLOC_SIZE(cpu + 1);
    CPU_ZERO_S(sz, set);
    CPU_SET_S(cpu, sz, set);
    rc = pthread_setaffinity_np(pthread_self(), sz, set);
    CPU_FREE(set);
    return rc ? -1 : 0;
}

static int hang_hook(int load)
{
    const char *h = getenv("SRS_TEST_CYCLER_HANG");
    return testing() && h && !strcmp(h, cl_id[load]);
}

static void *w_main(void *p)
{
    worker *w = p;
    cl_state *s;
    if (pin_self(w->cpu)) __atomic_store_n(&w->fail, W_NOPIN, __ATOMIC_RELEASE);
    else if (hang_hook(w->load)) nap(2.0);   /* a load that stops responding: no pass, deaf to Stop */
    else if (!(s = cl_new_checked(w->load))) __atomic_store_n(&w->fail, W_NOLOAD, __ATOMIC_RELEASE);
    else {   /* allocated after pinning: the memory is local to this core */
        while (__atomic_load_n(&w->run, __ATOMIC_ACQUIRE) == 1) {
            long b = 0;
            cl_pass(s, &w->run, &b);
            if (g.fault_at_stop && __atomic_load_n(&g.stop, __ATOMIC_ACQUIRE)) b++;   /* test hook */
            if (b) __atomic_add_fetch(&w->bad, b, __ATOMIC_ACQ_REL);
            __atomic_add_fetch(&w->passes, 1, __ATOMIC_ACQ_REL);
            __atomic_store_n(&w->last_us, now_us(), __ATOMIC_RELEASE);
        }
        cl_free(s);
    }
    __atomic_store_n(&w->ended, 1, __ATOMIC_RELEASE);
    w_unref(w);
    return NULL;
}

/* ======================================================================
 * the controller
 * ====================================================================== */
static int stopping(void) { return __atomic_load_n(&g.stop, __ATOMIC_ACQUIRE); }

/* g_mu held */
static void set_status_step(int ri, int ts, int load, double left)
{
    const ct_core *c = &g.all[g.order[ri]];
    char cpus[64] = "", rnd[24] = "";
    int i;
    for (i = 0; i < c->ncpu; i++)
        snprintf(cpus + strlen(cpus), sizeof cpus - strlen(cpus), "%s%d", i ? "," : "", c->cpu[i]);
    if (g.cfg.preset == CC_OVERNIGHT) snprintf(rnd, sizeof rnd, "Round %d: ", g.st.round);
    snprintf(g.st.status, sizeof g.st.status, "%sCore %d (CPUs %s): %s, %s, %.0f s left%s%s%s", rnd, c->index, cpus, load_name(load),
             thread_word[ts], left > 0 ? left : 0, g.rec_err[0] ? " (run record not written: " : "", g.rec_err, g.rec_err[0] ? ")" : "");
}

/* one load on the CPUs of one thread step. 0 = ran its time cleanly; 1 = the row failed or was skipped (by this step
   or a machine-check error); 2 = Stop */
static int run_step(int ri, int ts, const int *cpus, int ncpu, int load)
{
    worker *w[CT_MAX_SMT];
    int abandoned[CT_MAX_SMT] = { 0 };
    int nw = 0, i, rc = 0, n = 0;
    double t0, end, wait_end;
    cc_row *r = &g.st.row[ri];

    pthread_mutex_lock(&g_mu);
    g.step_t0 = now_s();
    g.st.cur_load = load;
    g.st.cur_thread_step = ts;
    g.st.step_left_s = g.step_s;
    set_status_step(ri, ts, load, g.step_s);
    pthread_mutex_unlock(&g_mu);
    if (record_now("running") < 0) {   /* on the disk before the load begins, or the load does not begin */
        record_fail_end();
        return 2;
    }
    pthread_mutex_lock(&g_mu);
    g.step_t0 = t0 = now_s();
    pthread_mutex_unlock(&g_mu);
    end = t0 + g.step_s;

    for (i = 0; i < ncpu; i++) {
        worker *x = calloc(1, sizeof *x);
        if (!x) break;
        x->refs = 2;
        x->cpu = cpus[i];
        x->load = load;
        x->run = 1;
        if (pthread_create(&x->th, NULL, w_main, x)) { free(x); break; }
        w[nw++] = x;
    }
    if (nw < ncpu) {
        pthread_mutex_lock(&g_mu);
        r->state = CC_SKIP;
        snprintf(r->why, sizeof r->why, "the load could not start (out of memory or threads)");
        pthread_mutex_unlock(&g_mu);
        rc = 1;
    }

    while (!rc) {
        double t;
        nap(TICK_S);
        poll_mce_rec();
        t = now_s();
        if (stopping()) { rc = 2; break; }
        if (++n % 5 == 1) sample(ri, cpus, ncpu);
        pthread_mutex_lock(&g_mu);
        if (r->state != CC_RUN) rc = 1;   /* a machine-check error failed it */
        for (i = 0; i < nw && !rc; i++) {
            int f = __atomic_load_n(&w[i]->fail, __ATOMIC_ACQUIRE);
            long long last = __atomic_load_n(&w[i]->last_us, __ATOMIC_ACQUIRE);
            double since = last ? t - last / 1e6 : t - t0;
            if (since > t - t0) since = t - t0;
            if (f == W_NOPIN) {
                r->state = CC_SKIP;
                snprintf(r->why, sizeof r->why, "CPU %d is not available", w[i]->cpu);
                rc = 1;
            } else if (f == W_NOLOAD) {
                r->state = CC_SKIP;
                snprintf(r->why, sizeof r->why, "the load could not start (out of memory)");
                rc = 1;
            } else if (__atomic_load_n(&w[i]->bad, __ATOMIC_ACQUIRE) > 0) {
                set_fail(r, load, t - t0, "wrong result");
                rc = 1;
            } else if (since > g.wd_s) {
                set_fail(r, load, t - t0, "load stopped responding");
                abandoned[i] = 1;
                rc = 1;
            }
        }
        g.st.step_left_s = end - t > 0 ? end - t : 0;
        set_status_step(ri, ts, load, g.st.step_left_s);
        pthread_mutex_unlock(&g_mu);
        if (!rc && t >= end) break;
    }

    /* stop the workers: each ends within one sweep; one that does not within STOP_WAIT_S is left behind (detached, its
       block freed by itself when it returns) */
    for (i = 0; i < nw; i++) __atomic_store_n(&w[i]->run, 0, __ATOMIC_RELEASE);
    wait_end = now_s() + STOP_WAIT_S;
    for (i = 0; i < nw; i++) {
        while (!abandoned[i] && !__atomic_load_n(&w[i]->ended, __ATOMIC_ACQUIRE) && now_s() < wait_end) nap(0.005);
        if (!abandoned[i] && __atomic_load_n(&w[i]->ended, __ATOMIC_ACQUIRE)) {
            pthread_join(w[i]->th, NULL);
            pthread_mutex_lock(&g_mu);
            if (rc != 1 && __atomic_load_n(&w[i]->bad, __ATOMIC_ACQUIRE) > 0) {   /* the last, cut-short pass, also on Stop */
                set_fail(r, load, now_s() - t0, "wrong result");
                rc = 1;
            }
            pthread_mutex_unlock(&g_mu);
        } else {
            pthread_detach(w[i]->th);
            if (rc != 2) {
                pthread_mutex_lock(&g_mu);
                if (r->state == CC_RUN) set_fail(r, load, now_s() - t0, "load stopped responding");
                pthread_mutex_unlock(&g_mu);
                rc = 1;
            }
        }
        w_unref(w[i]);
    }
    return rc;
}

/* every step of one core; returns 2 on Stop */
static int run_core(int ri)
{
    const ct_core *c;
    int ts[3], nts = 0, k, l, rc = 0, prev;
    pthread_mutex_lock(&g_mu);
    if (g.order[ri] < 0) {   /* Resume on a CPU that no longer has this core */
        if (g.st.row[ri].state == CC_WAIT) { g.st.row[ri].state = CC_SKIP; snprintf(g.st.row[ri].why, sizeof g.st.row[ri].why, "core not found"); }
        pthread_mutex_unlock(&g_mu);
        return 0;
    }
    if (g.st.row[ri].state != CC_WAIT && !(g.st.row[ri].state == CC_PASS && g.cfg.preset == CC_OVERNIGHT)) {
        pthread_mutex_unlock(&g_mu);   /* FAIL / SKIP stay; a Pass is tested again only in a later Overnight round */
        return 0;
    }
    c = &g.all[g.order[ri]];
    prev = g.st.row[ri].state;   /* Overnight: PASS from an earlier round */
    g.st.row[ri].state = CC_RUN;
    if (g.st.row[ri].co_next != CS_CO_NONE) {   /* its first turn after a Resume: it runs at the CO read then */
        g.st.row[ri].co = g.st.row[ri].co_next;
        g.st.row[ri].co_next = CS_CO_NONE;
    }
    g.st.row[ri].why[0] = 0;
    g.st.cur_core = c->index;
    pthread_mutex_unlock(&g_mu);

    if (g.cfg.threads == CC_T_ONE || c->ncpu < 2) ts[nts++] = 0;
    else if (g.cfg.threads == CC_T_BOTH) ts[nts++] = 2;
    else { ts[nts++] = 0; ts[nts++] = 1; ts[nts++] = 2; }

    for (k = 0; k < nts && !rc; k++) {
        int one[1];
        const int *cpus = c->cpu;
        int ncpu = c->ncpu;
        if (ts[k] < 2) { one[0] = c->cpu[ts[k]]; cpus = one; ncpu = 1; }
        for (l = 0; l < g.nloads && !rc; l++) rc = run_step(ri, ts[k], cpus, ncpu, g.loads[l]);
    }
    pthread_mutex_lock(&g_mu);
    if (g.st.row[ri].state == CC_RUN && (!rc || (rc == 2 && prev == CC_PASS)))
        g.st.row[ri].state = CC_PASS;   /* a Stop in a later round keeps the earlier rounds' pass */
    pthread_mutex_unlock(&g_mu);
    return rc == 2 ? 2 : 0;
}

static int late_wait_s(void)
{
    char p[300];
    long v;
    int w;
    snprintf(p, sizeof p, "%s/sys/devices/system/machinecheck/machinecheck0/check_interval", cc_root());
    if (rd_int(p, &v) || v <= 0 || v > LATE_MAX_S) v = LATE_MAX_S;
    w = (int)v;
    return w < LATE_MIN_S ? LATE_MIN_S : w;
}

/* after the last core: wait for errors the kernel reports late (its corrected-error poll runs every check_interval) */
static void late_wait(void)
{
    double t0 = now_s(), end = t0 + late_wait_s(), t;
    pthread_mutex_lock(&g_mu);
    g.st.phase = 1;
    g.st.cur_core = g.st.cur_load = g.st.cur_thread_step = -1;
    g.st.step_left_s = 0;
    g.st.late_left_s = end - t0;
    pthread_mutex_unlock(&g_mu);
    if (record_now("running") < 0) {   /* the disk would keep naming the last core during an idle wait */
        record_fail_end();
        return;
    }
    while ((t = now_s()) < end && !stopping()) {
        if (__atomic_load_n(&g.skip, __ATOMIC_ACQUIRE)) {
            double e2 = t0 + 1.0 > t ? t0 + 1.0 : t;   /* at least 1 s, so a report being written completes */
            if (e2 < end) { end = e2; pthread_mutex_lock(&g_mu); g.st.late_skipped = 1; pthread_mutex_unlock(&g_mu); }
        }
        pthread_mutex_lock(&g_mu);
        g.st.late_left_s = end - t > 0 ? end - t : 0;
        snprintf(g.st.status, sizeof g.st.status, "Every core has had its turn. Waiting %.0f s more for errors the kernel reports late "
                 "(Skip ends the wait).", g.st.late_left_s);
        pthread_mutex_unlock(&g_mu);
        nap(TICK_S * 2);
        poll_mce_rec();
    }
    if (stopping()) { pthread_mutex_lock(&g_mu); g.st.late_skipped = 1; pthread_mutex_unlock(&g_mu); }
}

static void finish(void)
{
    int i, stopped = stopping(), nfail = 0;
    if (stopped && g.mw) {   /* after Stop too: keep reading ~1 s, a report the kernel is writing then completes */
        double t1 = now_s() + 1.0;
        while (now_s() < t1) { nap(TICK_S * 2); poll_mce(0); }
    }
    poll_mce(0);
    poll_mce(1);   /* the open block too, or the last report is lost */
    if (g.mw) { mce_close(g.mw); g.mw = NULL; }
    pthread_mutex_lock(&g_mu);
    for (i = 0; i < g.st.nrows; i++) {
        cc_row *r = &g.st.row[i];
        if (r->state == CC_RUN) { r->state = CC_WAIT; snprintf(r->why, sizeof r->why, "stopped before the end of its turn"); }
        if (r->state == CC_FAIL) nfail++;
    }
    g.st.stopped = stopped;
    if (stopped) g.st.late_skipped = 1;   /* the full wait for late errors did not happen */
    g.st.phase = 2;
    g.st.cur_core = g.st.cur_load = g.st.cur_thread_step = -1;
    g.st.step_left_s = g.st.late_left_s = 0;
    if (g.st.end_why[0])
        snprintf(g.st.status, sizeof g.st.status, "Stopped: %s. %d of %d core%s failed.", g.st.end_why, nfail, g.st.nrows,
                 g.st.nrows == 1 ? "" : "s");
    else
        snprintf(g.st.status, sizeof g.st.status, "%s: %d of %d core%s failed.", stopped ? "Stopped" : "Finished", nfail, g.st.nrows,
                 g.st.nrows == 1 ? "" : "s");
    pthread_mutex_unlock(&g_mu);
    if (record_now(stopped ? "stopped" : "done") < 0 && record_fallback(stopped ? "stopped" : "done") < 0) {
        pthread_mutex_lock(&g_mu);   /* a read-only file system: nothing more SRS can do; say so */
        snprintf(g.st.status, sizeof g.st.status, "Stopped: %s.", g.st.end_why);
        pthread_mutex_unlock(&g_mu);
    }
    pthread_mutex_lock(&g_mu);
    if (g.have_lock) { close(g.lock_fd); g.have_lock = 0; g.lock_fd = -1; }   /* after the final record */
    g.st.running = 0;   /* last: cc_tick then joins this thread, so the record is final when cc_tick returns 0 */
    pthread_mutex_unlock(&g_mu);
}

static void *ctl_main(void *arg)
{
    int ri, first = g.start_row;
    (void)arg;
    for (;;) {
        int left = 0;
        for (ri = first; ri < g.st.nrows && !stopping(); ri++)
            if (run_core(ri) == 2) break;
        if (stopping() || g.cfg.preset != CC_OVERNIGHT) break;
        pthread_mutex_lock(&g_mu);
        for (ri = 0; ri < g.st.nrows; ri++) if (g.st.row[ri].state == CC_PASS) left++;
        if (left) g.st.round++;
        pthread_mutex_unlock(&g_mu);
        if (!left) break;   /* every core failed or was skipped: nothing left to repeat */
        first = 0;
    }
    if (!stopping() && g.mw) late_wait();
    finish();
    return NULL;
}

/* ======================================================================
 * public: config, start, resume, stop, tick
 * ====================================================================== */
void cc_cfg_default(cc_cfg *c)
{
    int l;
    memset(c, 0, sizeof *c);
    c->preset = CC_QUICK;
    c->minutes = 10;
    c->threads = CC_T_ONE;
    for (l = 0; l < CL_N; l++) if (cl_available(l)) c->loads |= 1u << l;
}

int cc_step_seconds(const cc_cfg *c, int n)
{
    const char *k = getenv("SRS_TEST_CYCLER_SECS");
    int s;
    if (testing() && k && atoi(k) >= 1) return atoi(k);
    if (!c || n < 1) return 0;
    switch (c->preset) {
    case CC_QUICK: s = 120 / n; break;
    case CC_STANDARD: case CC_OVERNIGHT: s = 360 / n; break;
    case CC_CUSTOM:
        if (c->minutes < 1 || c->minutes > 120) return 0;
        s = c->minutes * 60 / n;
        break;
    default: return 0;
    }
    return s < 1 ? 1 : s;
}

/* checks a configuration and fills g.cfg, g.all, g.loads, g.step_s (rows are left to the caller). 0 ok, -1 + why */
static int prepare(const cc_cfg *c, char *why, size_t n)
{
    int i, l;
    unsigned loads = 0;
    if (c->preset < CC_QUICK || c->preset > CC_CUSTOM) { snprintf(why, n, "Unknown preset."); return -1; }
    if (c->threads < CC_T_ONE || c->threads > CC_T_CYCLE) { snprintf(why, n, "Unknown Threads choice."); return -1; }
    if (c->preset == CC_CUSTOM && (c->minutes < 1 || c->minutes > 120)) {
        snprintf(why, n, "Custom time must be 1 to 120 minutes per core.");
        return -1;
    }
    g.nloads = 0;
    for (l = 0; l < CL_N; l++)
        if ((c->loads & (1u << l)) && cl_available(l)) { g.loads[g.nloads++] = l; loads |= 1u << l; }
    if (!g.nloads) { snprintf(why, n, "No load to run: choose at least one load this CPU can run."); return -1; }
    g.nall = ct_cores(g.all, CT_MAX_CORES);
    if (g.nall <= 0) { snprintf(why, n, "The CPU cores cannot be read from /sys/devices/system/cpu."); return -1; }
    if (c->ncores < 0 || c->ncores > CT_MAX_CORES) { snprintf(why, n, "Too many cores asked for."); return -1; }
    for (i = 0; i < c->ncores; i++)
        if (c->cores[i] < 0 || c->cores[i] >= g.nall) {
            snprintf(why, n, "There is no core %d (this CPU has cores 0 to %d).", c->cores[i], g.nall - 1);
            return -1;
        }
    g.cfg = *c;
    g.cfg.loads = loads;
    g.step_s = cc_step_seconds(&g.cfg, g.nloads);
    g.wd_s = WATCHDOG_S;
    g.fault_at_stop = testing() && getenv("SRS_TEST_CYCLER_FAULT_AT_STOP") && !strcmp(getenv("SRS_TEST_CYCLER_FAULT_AT_STOP"), "1");
    if (testing() && getenv("SRS_TEST_CYCLER_WATCHDOG")) {
        double w = strtod(getenv("SRS_TEST_CYCLER_WATCHDOG"), NULL);
        if (w > 0) g.wd_s = w;
    }
    return 0;
}

static int others_running(char *why, size_t n)
{
    if (g.have_th) {
        int running;
        pthread_mutex_lock(&g_mu);
        running = g.st.running;
        pthread_mutex_unlock(&g_mu);
        if (running) { snprintf(why, n, "A Core Cycler run is already going."); return 1; }
        pthread_join(g.th, NULL);
        g.have_th = 0;
    }
    if (burn_active()) { snprintf(why, n, "Stress & Burnin is running: stop it first, the Core Cycler needs the other CPUs idle."); return 1; }
    if (gpu_busy()) { snprintf(why, n, "A GPU test is running: stop it first, the Core Cycler needs the PC otherwise idle."); return 1; }
    /* an SRS Burner search runs in a child process or through srs-burnerd (no GPU claim here, no bench.lock): a crash
       during it must never be blamed on the core the Core Cycler was testing */
    if (gtr_running(NULL, NULL, 0)) { snprintf(why, n, "An SRS Burner search is running - wait for it or press Stop on its page."); return 1; }
    return 0;
}

#define LIVE_WHY "A Core Cycler run is going in another SRS window."

/* g_mu held; g.st rows, g.order, g.start_row are set: take the run lock, open the kernel log, write the first record,
   start the controller. old_unchecked / old_why (Resume): the earlier part of the run could not read the kernel log, so
   the run as a whole stays "not checked" */
static int begin(char *why, size_t n, int old_unchecked, const char *old_why, int fd)
{
    char err[160], mwhy[160] = "";
    static cc_status snap;   /* caller thread only */
    if (fd < 0) fd = lock_take();
    if (fd < 0) {
        if (errno == EWOULDBLOCK) snprintf(why, n, LIVE_WHY);
        else snprintf(why, n, "The run record cannot be written (%s), so a crash could not be told apart from a finished run.", strerror(errno));
        return -1;
    }
    if (gtr_running(NULL, NULL, 0)) {   /* an SRS Burner search took its lock after others_running looked: it goes first */
        close(fd);
        snprintf(why, n, "An SRS Burner search is running - wait for it or press Stop on its page.");
        return -1;
    }
    g.lock_fd = fd;
    g.have_lock = 1;
    find_k10temp();
    g.st.running = 1;
    g.st.phase = 0;
    g.st.stopped = 0;
    g.st.late_skipped = 0;
    g.st.rec_kind = CC_REC_NONE;
    g.st.end_why[0] = 0;
    g.rec_err[0] = 0;
    g.st.step_left_s = g.st.late_left_s = 0;
    if (g.st.round < 1) g.st.round = 1;
    g.mw = mce_open(mwhy, sizeof mwhy);
    g.st.errors_checked = g.mw != NULL;
    snprintf(g.st.errors_why, sizeof g.st.errors_why, "%s", g.mw ? "" : mwhy);
    if (old_unchecked) {   /* the rows from before were never checked: never show them as "0" */
        g.st.errors_checked = 0;
        snprintf(g.st.errors_why, sizeof g.st.errors_why, "%s", old_why && old_why[0] ? old_why : "errors not checked before Resume");
    }
    /* the first record names no core: none has run yet in this session */
    g.st.cur_core = g.st.cur_load = g.st.cur_thread_step = -1;
    snprintf(g.st.status, sizeof g.st.status, "Starting.");
    snap = g.st;
    if (record_write(&snap, &g.cfg, "running", err, sizeof err)) {
        snprintf(why, n, "The run record cannot be written (%s), so a crash could not be told apart from a finished run.", err);
        goto fail;
    }
    __atomic_store_n(&g.stop, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g.skip, 0, __ATOMIC_RELEASE);
    if (pthread_create(&g.th, NULL, ctl_main, NULL)) {
        snprintf(why, n, "The Core Cycler could not start a thread.");
        snap.running = 0;
        record_write(&snap, &g.cfg, "stopped", NULL, 0);
        goto fail;
    }
    g.have_th = 1;
    return 0;
fail:
    if (g.mw) { mce_close(g.mw); g.mw = NULL; }
    g.st.running = 0;
    close(g.lock_fd);
    g.lock_fd = -1;
    g.have_lock = 0;
    return -1;
}

void cc_co_reading(const cs_read *r)
{
    if (!r) { g.have_co = 0; return; }
    g.co = *r;
    g.have_co = 1;
}

static void co_text(int v, char *b, size_t n) { snprintf(b, n, v > 0 ? "+%d" : "%d", v); }

/* g_mu held, g.st set up. A fresh start: every row takes the reading (the run-start CO, co_state / co_line). A resumed
   run (3.2 review): co_state / co_line stay those of the run's start; a finished row (Pass, FAIL, Skipped - also the core a
   crash just failed) keeps the CO recorded for it, or none; a row still to run (also a core tested again after SRS
   stopped without Stop) takes the CO read now, the CO it will run at. The reading at Resume is shown as its own line
   (co_resume_line), and a recorded value that differs now is noted (co_changed). The reading is used once */
static void co_apply(int resumed)
{
    int i, co, have;
    char ch[300] = "", t[300];
    g.st.co_changed[0] = 0;
    if (!resumed) {
        g.st.co_resume_line[0] = 0;
        if (!g.have_co) { g.st.co_state = COS_NOT_ASKED; snprintf(g.st.co_line, sizeof g.st.co_line, "CO: not read"); return; }
        g.have_co = 0;
        g.st.co_state = g.co.state;
        cs_line(&g.co, g.st.co_line, sizeof g.st.co_line);
        for (i = 0; i < g.st.nrows; i++) if (cs_co_of(&g.co, g.st.row[i].core, &co)) g.st.row[i].co = co;
        return;
    }
    if (!g.have_co) return;   /* nothing read at Resume: every row keeps what was recorded */
    g.have_co = 0;
    cs_line(&g.co, t, sizeof t);
    snprintf(g.st.co_resume_line, sizeof g.st.co_resume_line, "At Resume: %s", t);
    for (i = 0; i < g.st.nrows; i++) {
        cc_row *r = &g.st.row[i];
        int to_run = r->state == CC_WAIT || r->state == CC_RUN;
        have = cs_co_of(&g.co, r->core, &co);
        r->co_next = CS_CO_NONE;
        /* Overnight: a Pass from an earlier round runs again in a later round - at the CO read now. Its recorded Pass keeps
           the CO it was tested at until that turn begins (run_core) */
        if (r->state == CC_PASS && g.cfg.preset == CC_OVERNIGHT && have) r->co_next = co;
        if (r->co != CS_CO_NONE && have && r->co != co && strlen(ch) + 40 < sizeof ch) {
            char a[16], b[16];
            co_text(r->co, a, sizeof a);
            co_text(co, b, sizeof b);
            snprintf(ch + strlen(ch), sizeof ch - strlen(ch), "%score %d %s -> %s", ch[0] ? ", " : "", r->core, a, b);
        }
        if (to_run) r->co = have ? co : CS_CO_NONE;   /* the CO it will run at */
    }
    if (ch[0]) snprintf(g.st.co_changed, sizeof g.st.co_changed, "CO changed since the run began: %s.", ch);
}

static int start_run(const cc_cfg *c, char *why, size_t n)
{
    int i, j;
    if (!c) { snprintf(why, n, "No settings."); return -1; }
    if (others_running(why, n) || prepare(c, why, n)) return -1;
    pthread_mutex_lock(&g_mu);
    memset(&g.st, 0, sizeof g.st);
    if (g.cfg.ncores == 0)
        for (i = 0; i < g.nall; i++) g.order[g.st.nrows++] = i;
    else
        for (i = 0; i < g.cfg.ncores; i++) {
            for (j = 0; j < g.st.nrows; j++) if (g.order[j] == g.cfg.cores[i]) break;
            if (j == g.st.nrows) g.order[g.st.nrows++] = g.cfg.cores[i];   /* a core asked for twice runs once */
        }
    for (i = 0; i < g.st.nrows; i++) {
        cc_row *r = &g.st.row[i];
        r->core = g.all[g.order[i]].index;
        r->state = CC_WAIT;
        r->failed_load = -1;
        r->failed_after_s = -1;
        r->max_temp_c = -1;
        r->co = r->co_next = CS_CO_NONE;
    }
    co_apply(0);
    g.st.round = 1;
    g.start_row = 0;
    i = begin(why, n, 0, NULL, -1);
    pthread_mutex_unlock(&g_mu);
    return i;
}

static int resume_run(char *why, size_t n)
{
    static cc_status rs;   /* caller thread only */
    cc_cfg rc;
    int kind = CC_REC_NONE, phase = 0, i, k, run_row = -1, fd;
    if (others_running(why, n)) return -1;
    if ((fd = lock_take()) < 0) {   /* the run lock first, then the record under it: nothing can change in between */
        if (errno == EWOULDBLOCK) snprintf(why, n, LIVE_WHY);
        else snprintf(why, n, "The run record cannot be written (%s), so a crash could not be told apart from a finished run.", strerror(errno));
        return -1;
    }
    if (!record_read(&rs, &rc, &kind, &phase, 1) || (kind != CC_REC_CRASH && kind != CC_REC_ABORTED && kind != CC_REC_UNSURE)) {
        snprintf(why, n, "There is no interrupted Core Cycler run to resume.");
        close(fd);
        return -1;
    }
    if (prepare(&rc, why, n)) { close(fd); return -1; }
    pthread_mutex_lock(&g_mu);
    g.st = rs;
    g.st.running = 0;
    for (i = 0; i < g.st.nrows; i++) {
        cc_row *r = &g.st.row[i];
        g.order[i] = -1;
        for (k = 0; k < g.nall; k++) if (g.all[k].index == r->core) g.order[i] = k;
        if (r->state == CC_RUN) run_row = i;   /* the core that was running when SRS or the PC went down */
    }
    if (run_row >= 0 && kind == CC_REC_CRASH) {   /* the PC went down: that core is not stable */
        set_fail(&g.st.row[run_row], rs.cur_load, -1, "crash");
        g.start_row = run_row + 1;
    } else if (run_row >= 0 && ++g.st.row[run_row].aborts >= 2) {   /* SRS itself went down twice on this core */
        set_fail(&g.st.row[run_row], rs.cur_load, -1, "SRS itself stopped twice while this core was tested");
        g.start_row = run_row + 1;
    } else if (run_row >= 0) {   /* SRS ended without Stop once (or the boot cannot be told): test that core again */
        g.st.row[run_row].state = CC_WAIT;
        g.st.row[run_row].why[0] = 0;
        g.start_row = run_row;
        g.st.stops_untied++;   /* nothing failed for it: a later pass is less certain (release check S1) */
    } else {   /* no core running: before the first load (run the rest) or in the late-error wait (only finish) */
        g.start_row = phase == 1 ? g.st.nrows : 0;
        /* release check S1: the PC went down (or may have) while no core was under test - never a clean pass after Resume */
        if (kind == CC_REC_CRASH) g.st.crashes_untied++;
        else g.st.stops_untied++;   /* 3.2.1 D2: UNSURE (SRS cannot tell) is a cut-short run, as cycler.h says; still orange */
    }
    co_apply(1);
    i = begin(why, n, !rs.errors_checked, rs.errors_why, fd);
    pthread_mutex_unlock(&g_mu);
    return i;
}

/* the reading handed over by cc_co_reading is for this one start / resume: it is forgotten whatever happens (3.2 review) */
int cc_start(const cc_cfg *c, char *why, size_t n)
{
    int rc = start_run(c, why, n);
    g.have_co = 0;
    return rc;
}
int cc_resume(char *why, size_t n)
{
    int rc = resume_run(why, n);
    g.have_co = 0;
    return rc;
}

void cc_stop(void)
{
    if (!g.have_th) return;
    __atomic_store_n(&g.stop, 1, __ATOMIC_RELEASE);
    pthread_join(g.th, NULL);
    g.have_th = 0;
}

void cc_skip_late_wait(void) { __atomic_store_n(&g.skip, 1, __ATOMIC_RELEASE); }

int cc_active(void)
{
    int r;
    pthread_mutex_lock(&g_mu);
    r = g.st.running;
    pthread_mutex_unlock(&g_mu);
    return r;
}

int cc_running_anywhere(void)
{
    int busy = 0, fd;
    pthread_mutex_lock(&g_mu);
    busy = g.have_lock;
    pthread_mutex_unlock(&g_mu);
    if (busy) return 1;
    fd = lock_share(&busy);   /* a run holds the lock exclusively: the shared probe is refused */
    if (fd >= 0) { flock(fd, LOCK_UN); close(fd); }
    return busy;
}

int cc_tick(cc_status *st)
{
    int running;
    pthread_mutex_lock(&g_mu);
    running = g.st.running;
    if (st) *st = g.st;
    pthread_mutex_unlock(&g_mu);
    if (!running && g.have_th) { pthread_join(g.th, NULL); g.have_th = 0; }   /* it has written the final record */
    return running;
}

/* ======================================================================
 * the report
 * ====================================================================== */
static void fmt_dur(double s, char *b, size_t n)
{
    int t = (int)(s + 0.5);
    if (t >= 60) snprintf(b, n, "%d m %d s", t / 60, t % 60);
    else snprintf(b, n, "%d s", t);
}

static const char *preset_name(int p)
{
    static const char *const nm[4] = { "Quick", "Standard", "Overnight", "Custom" };
    return p >= 0 && p < 4 ? nm[p] : "?";
}

void cc_render(srs_out *o, const cc_status *st, const cc_cfg *c)
{
    static const int tabs[7] = { 49, 140, 329, 413, 763, 882, 973 };
    static ct_core cache[CT_MAX_CORES];   /* the CPUs of each core: read once per report (caller thread only) */
    char loads[160] = "", fails[160] = "", failco[400] = "";
    int failco1 = CS_CO_NONE, failsame = 1, failknown = 1;
    int i, l, nl = 0, npass = 0, nfail = 0, nwait = 0, nskip = 0, firstfail = -1, nall = ct_cores(cache, CT_MAX_CORES), ncav = 0;
    /* what the record says (cc_record_get): a run going (this process's or another SRS's), or one cut short - never "passed" */
    int live = !st->running && st->rec_kind == CC_REC_LIVE, going = st->running || (live && st->rec_own),
        cut = !st->running && (st->rec_kind == CC_REC_CRASH || st->rec_kind == CC_REC_ABORTED || st->rec_kind == CC_REC_UNSURE);
    for (l = 0; l < CL_N; l++)
        if (c && (c->loads & (1u << l)) && cl_available(l)) {
            snprintf(loads + strlen(loads), sizeof loads - strlen(loads), "%s%s", nl ? ", " : "", cl_name[l]);
            nl++;
        }
    so_b(o, C_VALUE, "Core Cycler");
    so_par(o);
    if (c) {
        int s = cc_step_seconds(c, nl);
        so_t(o, C_LABEL, "Preset  ");
        if (c->preset == CC_CUSTOM) so_f(o, C_BLACK, "Custom, %d min per core", c->minutes);
        else so_t(o, C_BLACK, preset_name(c->preset));
        so_f(o, C_GRAY, " (%d s per load)", s);
        so_t(o, C_LABEL, "   Threads  ");
        so_t(o, C_BLACK, c->threads == CC_T_BOTH ? "both threads" : c->threads == CC_T_CYCLE ? "first, second, both" : "one thread (its sibling idle)");
        so_par(o);
        so_t(o, C_LABEL, "Loads  ");
        so_t(o, C_BLACK, loads[0] ? loads : "-");
        so_par(o);
    }
    if (st->co_line[0]) {   /* 3.2: the CO when the run started (design 13) */
        so_t(o, st->co_state == COS_OK ? C_BLACK : C_GRAY, st->co_line);
        so_par(o);
    }
    if (st->co_resume_line[0]) {   /* the CO read at Resume: what the cores still to run run at */
        so_t(o, C_GRAY, st->co_resume_line);
        so_par(o);
    }
    if (st->co_changed[0]) {
        so_t(o, C_ORANGE, st->co_changed);
        so_par(o);
    }
    so_t(o, C_GRAY, st->status);
    so_par(o);
    so_par(o);
    so_tabs(o, tabs, 7);
    so_row(o, 8, (const char *const[]){ "Core", "CPUs", "CO", "Result", "Failed load / after", "Errors (MCE)", "Top clock", "Max temp" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < st->nrows; i++) {
        const cc_row *r = &st->row[i];
        char cc[8][120], d[32];
        int col = C_BLACK, k;
        snprintf(cc[0], sizeof cc[0], "%d", r->core);
        cc[1][0] = 0;
        for (k = 0; k < nall; k++)
            if (cache[k].index == r->core) {
                int j;
                for (j = 0; j < cache[k].ncpu; j++)
                    snprintf(cc[1] + strlen(cc[1]), sizeof cc[1] - strlen(cc[1]), "%s%d", j ? "," : "", cache[k].cpu[j]);
            }
        if (!cc[1][0]) snprintf(cc[1], sizeof cc[1], "-");
        if (r->co != CS_CO_NONE) co_text(r->co, cc[2], sizeof cc[2]);
        else snprintf(cc[2], sizeof cc[2], "%s", cs_short(st->co_state));
        snprintf(cc[4], sizeof cc[4], "-");
        switch (r->state) {
        case CC_PASS: snprintf(cc[3], sizeof cc[3], "Pass"); col = C_GREEN; npass++; break;
        case CC_FAIL:
            snprintf(cc[3], sizeof cc[3], "FAIL");
            col = C_RED;
            if (firstfail < 0) firstfail = i;
            snprintf(fails + strlen(fails), sizeof fails - strlen(fails), "%s%d", nfail ? ", " : "", r->core);
            if (r->co != CS_CO_NONE) {   /* "cores 2 (at CO -25), 3 (at CO -20)" when they differ */
                char v[16];
                co_text(r->co, v, sizeof v);
                snprintf(failco + strlen(failco), sizeof failco - strlen(failco), "%s%d (at CO %s)", nfail ? ", " : "", r->core, v);
                if (nfail && r->co != failco1) failsame = 0;
                if (!nfail) failco1 = r->co;
            } else failsame = failknown = 0;
            nfail++;
            if (r->failed_load >= 0 && r->failed_after_s >= 0) {
                fmt_dur(r->failed_after_s, d, sizeof d);
                snprintf(cc[4], sizeof cc[4], "%s / %s - %s", load_name(r->failed_load), d, r->why);
            } else if (r->failed_load >= 0)
                snprintf(cc[4], sizeof cc[4], "%s - %s", load_name(r->failed_load), r->why);
            else snprintf(cc[4], sizeof cc[4], "%s", r->why);
            break;
        case CC_SKIP: snprintf(cc[3], sizeof cc[3], "Skipped"); col = C_GRAY; snprintf(cc[4], sizeof cc[4], "%s", r->why); nskip++; break;
        case CC_RUN:
            col = C_ORANGE;
            if (st->running) {
                snprintf(cc[3], sizeof cc[3], "testing...");
                snprintf(cc[4], sizeof cc[4], "%s, %.0f s left", load_name(st->cur_load), st->step_left_s);
            } else if (live) {   /* the record of a run still going: no time left to show */
                snprintf(cc[3], sizeof cc[3], "%s", st->rec_own ? "testing..." : "testing (another SRS window)");
                snprintf(cc[4], sizeof cc[4], "%s", load_name(st->cur_load));
            } else {   /* a record cut short (a crash, SRS ended without Stop): the core it was on, as the status says */
                snprintf(cc[3], sizeof cc[3], "interrupted");
                if (st->rec_kind == CC_REC_CRASH) col = C_RED;
                snprintf(cc[4], sizeof cc[4], "%s - the run ended while this core was tested", load_name(st->cur_load));
                nwait++;   /* never counted as passed */
            }
            break;
        default:
            snprintf(cc[3], sizeof cc[3], "%s", st->running || live ? "waiting" : "not tested");
            col = C_GRAY;
            nwait++;
            if (r->why[0]) snprintf(cc[4], sizeof cc[4], "%s", r->why);
            break;
        }
        if (!st->errors_checked) snprintf(cc[5], sizeof cc[5], "not checked");
        else snprintf(cc[5], sizeof cc[5], "%d%s", r->mce, r->late ? " (late)" : "");
        if (r->top_mhz > 0) snprintf(cc[6], sizeof cc[6], "%d MHz", r->top_mhz);
        else snprintf(cc[6], sizeof cc[6], "-");
        if (r->max_temp_c >= 0) snprintf(cc[7], sizeof cc[7], "%d\xC2\xB0" "C", r->max_temp_c);
        else snprintf(cc[7], sizeof cc[7], "-");
        so_row(o, 8, (const char *const[]){ cc[0], cc[1], cc[2], cc[3], cc[4], cc[5], cc[6], cc[7] },
               (const int[]){ C_VALUE, C_GRAY, C_GRAY, col, col == C_RED ? C_RED : C_GRAY, r->mce ? C_RED : C_BLACK, C_TEAL, C_BLACK });
    }
    so_par(o);
    if (st->errors_checked) {
        so_f(o, st->shared_mce ? C_ORANGE : C_GRAY, "Errors not tied to a core (shared parts such as the L3 cache or the memory controller): %d",
             st->shared_mce);
        so_par(o);
        if (st->other_mce) { so_f(o, C_ORANGE, "Errors on cores not in this run: %d", st->other_mce); so_par(o); }
    } else {
        so_f(o, C_ORANGE, "Machine-check %s", st->errors_why[0] ? st->errors_why : "errors not checked");
        so_par(o);
    }
    if (st->errors_checked && st->log_lost) {
        so_t(o, C_ORANGE, "Some kernel log lines were lost (the log overran while SRS read it): machine-check errors may have been missed.");
        so_par(o);
    }
    so_t(o, C_LABEL, "Verdict  ");
    if (going)
        so_t(o, C_BLACK, st->running && st->phase == 1 ? "not yet - waiting for errors the kernel reports late."
                                                       : "not yet - the run is still going.");
    else if (live) so_t(o, C_BLACK, "not yet - the run is going in another SRS window.");
    else if (cut) {   /* the record of a run that a crash or a closed SRS cut short: what Resume does next (cc_resume acts on the
                         CC_RUN row: the core-specific sentences only when the core it names is still that row) */
        int run = -1, crash = st->rec_kind == CC_REC_CRASH;
        for (i = 0; i < st->nrows; i++) if (st->row[i].core == st->cur_core && st->row[i].state == CC_RUN) run = i;
        if (st->cur_core < 0 && !nwait)   /* every core had had its turn: it went down in the wait for late errors (as the banner says) */
            so_t(o, C_ORANGE, crash ? "not finished - every core had its turn, then the PC went down while it was idle (probably a crash); "
                                      "Resume finishes the wait for late errors."
                                    : "not finished - every core had its turn, then the run ended while it waited for late errors; Resume "
                                      "finishes the wait.");
        else if (st->cur_core < 0)
            so_t(o, C_ORANGE, crash ? "not finished - the PC went down before a load began (probably a crash); Resume runs the cores not yet tested."
                                    : "not finished - the run ended before a load began; Resume runs the cores not yet tested.");
        else if (run < 0)   /* that core had already failed (e.g. a machine-check error) when the run ended: Resume does not test it */
            so_f(o, C_ORANGE, "not finished - the %s after core %d had failed; Resume goes on with the cores not yet tested.",
                 crash ? "PC went down" : "run ended", st->cur_core);
        else if (crash)
            so_f(o, C_RED, "core %d: the PC went down during its turn - probably not stable; Resume marks it failed.", st->cur_core);
        else if (st->row[run].aborts >= 1)
            so_f(o, C_RED, "core %d was not finished, and SRS stopped on it once before: Resume marks it failed.", st->cur_core);
        else so_f(o, C_ORANGE, "core %d was not finished; Resume tests it again.", st->cur_core);
        if (nfail) so_f(o, C_RED, " Failed so far: core%s %s.", nfail > 1 ? "s" : "", fails);
    } else if (nfail == 1) {
        const cc_row *r = &st->row[firstfail];
        char at[32] = "";
        if (r->co != CS_CO_NONE) { char v[16]; co_text(r->co, v, sizeof v); snprintf(at, sizeof at, " at CO %s", v); }
        if (r->failed_load >= 0)
            so_f(o, C_RED, "core %d failed%s under %s (%s) - raise its CO (less negative), e.g. by 3, and test again.", r->core, at,
                 load_name(r->failed_load), r->why);
        else so_f(o, C_RED, "core %d failed%s (%s) - raise its CO (less negative), e.g. by 3, and test again.", r->core, at, r->why);
    } else if (nfail > 1 && failknown && failsame) {
        char v[16];
        co_text(failco1, v, sizeof v);
        so_f(o, C_RED, "cores %s failed at CO %s - raise their CO (less negative), e.g. by 3, and test them again.", fails, v);
    } else if (nfail > 1 && failknown)
        so_f(o, C_RED, "cores %s failed - raise their CO (less negative), e.g. by 3, and test them again.", failco);
    else if (nfail > 1)
        so_f(o, C_RED, "cores %s failed - raise their CO (less negative), e.g. by 3, and test them again.", fails);
    else if (!npass) so_t(o, C_BLACK, "no core was tested to the end.");
    else if (nwait) so_t(o, C_ORANGE, "the cores marked Pass passed; the run ended before the others were tested.");
    else {   /* every core passed: green only when nothing makes that pass less certain */
        /* (owner, 3.1.99-2 hands-on) a cut-short wait for late errors makes the pass less certain too: orange, not green */
        ncav = !st->errors_checked || st->log_lost || st->shared_mce || st->other_mce || st->late_skipped ||
               st->crashes_untied || st->stops_untied || nskip;   /* (release check S1, N1) */
        so_t(o, ncav ? C_ORANGE : C_GREEN, "every tested core passed at its present CO.");
    }
    if (!going && !live) {   /* the caveats, on the verdict's own line (the tab shows that line) */
        if (!st->errors_checked) so_t(o, C_GRAY, " Machine-check errors were not checked, so a pass is less certain.");
        else {
            if (st->log_lost) so_t(o, C_ORANGE, " Some kernel log lines were lost - errors may have been missed, so a pass is less certain.");
            if (st->shared_mce)
                so_f(o, C_ORANGE, " %d machine-check error%s could not be tied to a core - a pass is less certain.", st->shared_mce,
                     st->shared_mce == 1 ? "" : "s");
            if (st->other_mce)
                so_f(o, C_ORANGE, " %d machine-check error%s came from cores not in this run - a pass is less certain.", st->other_mce,
                     st->other_mce == 1 ? "" : "s");
        }
        if (st->late_skipped && npass) so_t(o, C_GRAY, " The wait for late errors was cut short: a core may still fail later.");
        if (st->crashes_untied && npass) {   /* release check S1 */
            if (st->crashes_untied == 1)
                so_t(o, C_ORANGE, " The PC went down once during this run while no core was under test - a pass is less certain (an idle "
                                  "crash can also come from a CO that is too low).");
            else
                so_f(o, C_ORANGE, " The PC went down %d times during this run while no core was under test - a pass is less certain (an "
                                  "idle crash can also come from a CO that is too low).", st->crashes_untied);
        }
        if (st->stops_untied && npass) {
            if (st->stops_untied == 1) so_t(o, C_ORANGE, " The run was cut short once without Stop and went on after Resume - a pass is less certain.");
            else so_f(o, C_ORANGE, " The run was cut short %d times without Stop and went on after Resume - a pass is less certain.", st->stops_untied);
        }
        if (nskip && npass) so_f(o, C_ORANGE, " %d core%s skipped.", nskip, nskip == 1 ? " was" : "s were");   /* release check N1 */
    }
    so_par(o);
}

/* the colour of the verdict's sentence: cc_render into a sink that keeps the colour of the first piece after "Verdict  " */
typedef struct { int seen, color; } vc_ctx;
static void vc_text(srs_out *o, int color, int bold, int mono, const char *s)
{
    vc_ctx *v = o->ctx;
    (void)bold; (void)mono;
    if (v->seen == 1 && s && *s) { v->color = color; v->seen = 2; }
    if (!v->seen && s && !strcmp(s, "Verdict  ")) v->seen = 1;
}
static void vc_none(srs_out *o) { (void)o; }
static void vc_tabs(srs_out *o, const int *px, int n) { (void)o; (void)px; (void)n; }
int cc_verdict_color(const cc_status *st, const cc_cfg *c)
{
    vc_ctx v = { 0, C_BLACK };
    srs_out o;
    memset(&o, 0, sizeof o);
    o.text = vc_text;
    o.tab = vc_none;
    o.par = vc_none;
    o.tabs = vc_tabs;
    o.ctx = &v;
    cc_render(&o, st, c);
    return v.color;
}

int cc_save_summary(const cc_status *st, const cc_cfg *c, char *path, size_t n)
{
    const char *h = getenv("HOME");
    char d[1024], name[64];
    time_t now = time(NULL);
    struct tm tm;
    FILE *f;
    srs_out o;
    if (!h || !*h) return -1;
    snprintf(d, sizeof d, "%s/.cache", h);
    mkdir(d, 0755);
    snprintf(d, sizeof d, "%s/.cache/srs", h);
    mkdir(d, 0755);
    localtime_r(&now, &tm);
    strftime(name, sizeof name, "core-cycler-%Y%m%d-%H%M%S.txt", &tm);
    snprintf(path, n, "%s/%s", d, name);
    if (!(f = fopen(path, "w"))) return -1;
    so_text_init(&o, f);
    cc_render(&o, st, c);
    if (o.col) fputc('\n', f);
    return fclose(f) ? -1 : 0;
}
