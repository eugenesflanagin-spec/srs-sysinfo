/* co_run.c - the CO search runner (see co_run.h).
 *
 * Locking: g_mu guards g.st (everything cor_tick copies) and g.lost_why. s_mu is held around every ctune_* call on the one
 * session (cpu_tune.h: one call at a time per session; the heartbeat never runs beside a set or the end). The controller is
 * the only thread that changes g.cs, g.held and the in-flight fields; cor_start / cor_stop / cor_tick come from one caller
 * thread, which also owns g.th / g.have_th. The flags stop, tstop, skip, lost, hb_quit and progress_ms are atomics.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "co_run.h"
#include "co_search.h"
#include "core_test.h"
#include "cpu_loads.h"
#include "cpu_smu.h"
#include "cpu_tune.h"
#include "cycler.h"         /* cc_step_seconds, CC_QUICK / CC_STANDARD, CC_T_ONE */
#include "gpu_tune.h"       /* gtune_cpu_co: every core's CO through srs-burnerd */
#include "load_gate.h"
#include "mce_watch.h"
#include "run_record.h"
#include "sec.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOCK_NAME "co-search.lock"
#define REC_NAME "co-search-run.json"
#define WATCHDOG_S 10.0
#define TICK_S 0.05
#define LATE_MAX_S 300
#define LATE_MIN_S 2          /* mce_watch completes a report after 1 s of quiet */
#define HB_EVERY_MS 5000      /* the client's heartbeat */
#define PROGRESS_MS 15000     /* no progress for this long: no heartbeat (F8) */
#define END_TRIES 3           /* ctune_end again while the service still holds the session */
#define END_POLL_S 8.0        /* a return still running: how long the end polls ctune_return_check */

static const char *const set_word[2] = { "Quick", "Standard" };

/* ======================================================================
 * small helpers
 * ====================================================================== */
static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}
static long long now_ms(void) { return (long long)(now_s() * 1000.0); }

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

/* the made-up root (as cpu_topo.c / cycler.c): only with SRS_TESTING=1; "" = the real one */
static const char *co_root(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    if (!testing()) return "";
    return r && r[0] == '/' && r[1] && strlen(r) < 200 ? r : "";
}

/* a test hook's number in lo .. hi, or dflt */
static int hook_int(const char *name, int lo, int hi, int dflt)
{
    const char *v = testing() ? getenv(name) : NULL;
    char *e;
    long x;
    if (!v || !*v) return dflt;
    x = strtol(v, &e, 10);
    return *e || x < lo || x > hi ? dflt : (int)x;
}

static int rd_num(const char *path, long *v)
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

static void co_text(int v, char *b, size_t n)
{
    if (v == CS_CO_NONE) snprintf(b, n, "-");
    else snprintf(b, n, v > 0 ? "+%d" : "%d", v);
}

/* a sentence from the load gate (lower case first) with a capital */
static void capital(char *s) { if (s && s[0]) s[0] = (char)toupper((unsigned char)s[0]); }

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

/* ======================================================================
 * the runner's state
 * ====================================================================== */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;   /* one ctune_* call at a time on g_sess */
static ctune_session *g_sess;   /* zeroed once (calloc) and never again: an unconfirmed earlier session lives in it (cpu_tune.h) */

typedef struct { const char *phase; int core, value, prev, set; } inflight_t;

static struct {
    cor_status st;              /* g_mu */
    char lost_why[400];         /* g_mu: the heartbeat's "session over" words */
    cor_cfg cfg;                /* set before the controller starts, read-only while it runs */
    ct_core all[CT_MAX_CORES];
    int nall;
    int loads[CL_N], nloads;
    int secs[2];                /* seconds per load: CSR_QUICK, CSR_STANDARD */
    double wd_s;
    char hwmon[300];
    int fault_at_stop;
    int hb_ms, window_ms;       /* the heartbeat and the progress window */
    int hang;                   /* SRS_TEST_CO_HANG_WRITE */
    int nunst, unst_core[16], unst_v[16];   /* SRS_TEST_CO_UNSTABLE */
    char reclog[300];           /* SRS_TEST_CO_REC_LOG */
    int bad_core, bad_value;    /* SRS_TEST_CO_BAD_WANT: the runner's own guard must stop this write (-1 = none) */
    int pause_core, pause_value, pause_ms;   /* SRS_TEST_CO_PAUSE_APPLY: a pause after that write's record, before the kernel log poll */
    int keep_session;           /* SRS_TEST_CO_KEEP_SESSION: the end leaves the session held (a stand-in for an end the service never answered) */
    char earlier_latch[400];    /* an earlier session of this window whose return was not confirmed: shown by the NEXT start (before it
                                   begins) and kept until a search has begun with it shown */
    int bad_target;             /* SRS_TEST_CO_BAD_WANT's third field: the write goes to this core instead (-1 = none) */
    int ptest_core, ptest_value, ptest_ms;   /* SRS_TEST_CO_PAUSE_TEST: a pause after that test's record, before its CO read */
    int latch_current;          /* M-6: the last run ended not started with the "not reset" question: the next start may answer it */
    /* ---- the controller's own ---- */
    csr_state cs;
    int sidx[CT_MAX_CORES];     /* csr index -> session index (g_sess->core[] / start[]) */
    int tidx[CT_MAX_CORES];     /* csr index -> g.all[] */
    int held[CT_MAX_CORES];     /* session index -> the CO the core holds now (the last read-back) */
    int nsess;
    int test_idx, in_test, test_failed, void_step, wrote_core0;
    char test_why[96];
    int end_kind;               /* COR_REC_DONE / STOPPED / SAFETY: how it ends (0 = not decided yet) */
    char end_why[400];
    inflight_t inf;
    mce_watch *mw;
    int lock_fd;
    /* ---- atomics ---- */
    int stop, tstop, skip, lost, hb_quit;
    long long progress_ms;
    /* ---- the caller's ---- */
    pthread_t th, hb;
    int have_th, have_hb;
} g;

static int stopping(void) { return __atomic_load_n(&g.stop, __ATOMIC_ACQUIRE) || __atomic_load_n(&g.lost, __ATOMIC_ACQUIRE); }
static void progress(void) { __atomic_store_n(&g.progress_ms, now_ms(), __ATOMIC_RELEASE); }

static void set_status(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void set_status(const char *fmt, ...)
{
    va_list ap;
    pthread_mutex_lock(&g_mu);
    va_start(ap, fmt);
    vsnprintf(g.st.status, sizeof g.st.status, fmt, ap);
    va_end(ap);
    pthread_mutex_unlock(&g_mu);
}

/* how it ends: the first reason is kept, but a SAFETY reason replaces a STOPPED one (it is the graver) */
static void end_as(int kind, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void end_as(int kind, const char *fmt, ...)
{
    va_list ap;
    if (g.end_kind && !(kind == COR_REC_SAFETY && g.end_kind != COR_REC_SAFETY)) return;
    g.end_kind = kind;
    va_start(ap, fmt);
    vsnprintf(g.end_why, sizeof g.end_why, fmt, ap);
    va_end(ap);
    __atomic_store_n(&g.tstop, 1, __ATOMIC_RELEASE);   /* a load running now ends at its next tick */
}

/* csr index of "Core N", -1 = not searched */
static int idx_of_core(int core)
{
    int i;
    for (i = 0; i < g.cs.n; i++) if (g.cs.c[i].core == core) return i;
    return -1;
}
/* session index of "Core N", -1 = not in the session */
static int sess_of_core(int core)
{
    int k;
    for (k = 0; k < g.nsess; k++) if (g_sess->core[k] == core) return k;
    return -1;
}

/* the rows from the decisions (controller; takes g_mu) */
static void rows_update(int cur_set)
{
    int i;
    char t[sizeof g.st.table];
    csr_table(&g.cs, t, sizeof t);
    pthread_mutex_lock(&g_mu);
    for (i = 0; i < g.cs.n && i < CT_MAX_CORES; i++) {
        const csr_core *c = &g.cs.c[i];
        cor_row *r = &g.st.row[i];
        int searching = c->state == CSR_BIOS_CHECK || c->state == CSR_STEPPING || c->state == CSR_REFINE || c->state == CSR_CONFIRM ||
                        c->state == CSR_BACKING_OFF;
        r->bios = c->bios;
        r->state = c->state;
        r->now_testing = searching ? (c->state == CSR_BIOS_CHECK ? c->bios : c->value) : CS_CO_NONE;
        r->best = c->best_quick;
        r->found = c->state == CSR_FOUND ? c->found : CS_CO_NONE;
        r->note = c->note;
        r->set = i == g.test_idx && g.in_test ? cur_set : -1;
        _Static_assert(sizeof r->why == sizeof c->why, "the row keeps the decision's words whole");
        memcpy(r->why, c->why, sizeof r->why);
        r->why[sizeof r->why - 1] = 0;
    }
    g.st.phase = g.cs.phase;
    g.st.final_round = g.cs.final_round;
    snprintf(g.st.table, sizeof g.st.table, "%s", t);
    pthread_mutex_unlock(&g_mu);
}

/* ======================================================================
 * the search record: ~/.local/state/srs/co-search-run.json (Task 11 reads it and adds the crash rules)
 * ====================================================================== */
static char *rec_body(const char *state)
{
    static cor_status snap;   /* controller thread only */
    char *buf = NULL, uuid[64], bt[32], *cj;
    size_t len = 0;
    FILE *f;
    int i;
    pthread_mutex_lock(&g_mu);
    snap = g.st;
    pthread_mutex_unlock(&g_mu);
    if (!(cj = csr_json(&g.cs))) return NULL;
    if (!(f = open_memstream(&buf, &len))) { free(cj); return NULL; }
    rr_boot_ident(uuid, sizeof uuid, bt, sizeof bt);
    fprintf(f, "{\"srs_co_search\":1,\"state\":");
    j_str(f, state);
    fprintf(f, ",\"pid\":%d,\"boot_id\":", (int)getpid());
    j_str(f, uuid);
    fprintf(f, ",\"btime\":");
    j_str(f, bt);
    fprintf(f, ",\"svc_id\":");
    j_str(f, g_sess ? g_sess->pub : "");
    fprintf(f, ",\"cfg\":{\"loads\":%u,\"threads\":%d,\"ncores\":%d,\"cores\":[", g.cfg.loads, g.cfg.threads, g.cfg.ncores);
    for (i = 0; i < g.cfg.ncores && i < CT_MAX_CORES; i++) fprintf(f, "%s%d", i ? "," : "", g.cfg.cores[i]);
    fprintf(f, "],\"co_floor\":%d},\"start\":[", g.cfg.co_floor);
    for (i = 0; i < g.nsess; i++) fprintf(f, "%s[%d,%d]", i ? "," : "", g_sess->core[i], g_sess->start[i]);
    fprintf(f, "],\"inflight\":{\"phase\":");
    j_str(f, g.inf.phase ? g.inf.phase : "idle");
    fprintf(f, ",\"core\":%d,\"value\":%d,\"prev\":%d,\"set\":%d},\"csr\":%s", g.inf.core, g.inf.value, g.inf.prev, g.inf.set, cj);
    free(cj);
    fprintf(f, ",\"tools\":");
    j_str(f, snap.tools);
    fprintf(f, ",\"end_why\":");
    j_str(f, g.end_why);
    fprintf(f, ",\"co_changed\":");
    j_str(f, snap.co_changed);
    fprintf(f, ",\"crashes_untied\":%d,\"not_confirmed\":%d,\"shared_mce\":%d,\"other_mce\":%d,\"late_unjudged\":%d,\"errors_checked\":%d,"
               "\"log_lost\":%d,\"late_skipped\":%d,\"unconfirmed\":%d,\"errors_why\":", snap.crashes_untied, snap.not_confirmed,
            snap.shared_mce, snap.other_mce, snap.late_unjudged, snap.errors_checked, snap.log_lost, snap.late_skipped, snap.unconfirmed);
    j_str(f, snap.errors_why);
    fprintf(f, ",\"rows\":[");
    for (i = 0; i < snap.nrows; i++)
        fprintf(f, "%s{\"core\":%d,\"mce\":%d,\"top_mhz\":%d,\"max_temp_c\":%d}", i ? "," : "", snap.row[i].core, snap.row[i].mce,
                snap.row[i].top_mhz, snap.row[i].max_temp_c);
    fprintf(f, "]}\n");
    if (fclose(f) || !buf) { free(buf); return NULL; }
    return buf;
}

static void rec_log(const char *state)   /* the test hook SRS_TEST_CO_REC_LOG: one line per record on the disk */
{
    FILE *f;
    if (!g.reclog[0] || !(f = fopen(g.reclog, "a"))) return;
    fprintf(f, "%s %s %d %d %d %lld\n", state, g.inf.phase ? g.inf.phase : "idle", g.inf.core, g.inf.value, g.inf.prev, now_ms());
    fclose(f);
}

/* the record, synced: 0 = on the disk (perhaps without the folder sync); -1 = not written: the caller ends the search (a SAFETY
   stop: a crash could then not be tied to the right core, Task 11) */
static int cor_rec_write(const char *state)
{
    char path[600], *buf = rec_body(state);
    int rc;
    if (!buf) { errno = ENOMEM; return -1; }
    rc = rr_write_synced(rr_state_path(path, sizeof path, REC_NAME, 1), buf);
    free(buf);
    if (rc == -1) return -1;
    rec_log(state);
    return 0;
}

/* the final record could not be written the usual way (a full disk, a read-only folder): rewrite the old one in place, else
   remove it, so it never says "running" (a crash) at the next start. 0 = done */
static int rec_fallback(const char *state)
{
    char path[600], *buf = rec_body(state);
    int fd, ok = 0;
    rr_state_path(path, sizeof path, REC_NAME, 0);
    if (buf && (fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC | O_NOFOLLOW)) >= 0) {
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
    if (ok) { rec_log(state); return 0; }
    return !unlink(path) || errno == ENOENT ? 0 : -1;
}

/* a record write before a step: on failure the search ends (SAFETY) */
static int rec_or_end(void)
{
    if (!cor_rec_write("running")) return 0;
    end_as(COR_REC_SAFETY, "the search record could not be written (%s), so a crash could not be tied to the right core", strerror(errno));
    return -1;
}

/* ======================================================================
 * clocks and temperatures (as the Core Cycler shows them)
 * ====================================================================== */
static void find_k10temp(void)
{
    char d[300], p[600], name[64];
    DIR *dir;
    struct dirent *e;
    FILE *f;
    g.hwmon[0] = 0;
    snprintf(d, sizeof d, "%s/sys/class/hwmon", co_root());
    if (!(dir = opendir(d))) return;
    while ((e = readdir(dir)) && !g.hwmon[0]) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s/name", d, e->d_name);
        if (!(f = fopen(p, "r"))) continue;
        if (fgets(name, sizeof name, f) && !strncmp(name, "k10temp", 7)) snprintf(g.hwmon, sizeof g.hwmon, "%s/%s", d, e->d_name);
        fclose(f);
    }
    closedir(dir);
}
static int read_temp(void)
{
    char p[400];
    long v, best = -1;
    int i;
    if (!g.hwmon[0]) return -1;
    for (i = 1; i <= 12; i++) {
        snprintf(p, sizeof p, "%s/temp%d_input", g.hwmon, i);
        if (!rd_num(p, &v) && v > best) best = v;
    }
    return best < 0 ? -1 : (int)(best / 1000);
}
static void sample(int i, int cpu)
{
    char p[300];
    long v;
    int t = read_temp(), mhz = 0;
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", co_root(), cpu);
    if (!rd_num(p, &v) && v > 0) mhz = (int)(v / 1000);
    pthread_mutex_lock(&g_mu);
    if (mhz > g.st.row[i].top_mhz) g.st.row[i].top_mhz = mhz;
    if (t > g.st.row[i].max_temp_c) g.st.row[i].max_temp_c = t;
    pthread_mutex_unlock(&g_mu);
}

/* ======================================================================
 * machine-check errors (design 10)
 * ====================================================================== */
static void attribute(const mce_event *ev)
{
    int k, i;
    pthread_mutex_lock(&g_mu);
    if (ev->shared || ev->cpu < 0) { g.st.shared_mce++; pthread_mutex_unlock(&g_mu); return; }   /* not one core's fault */
    k = ct_core_of_cpu(g.all, g.nall, ev->cpu);
    i = k < 0 ? -1 : idx_of_core(g.all[k].index);
    if (i < 0) { g.st.other_mce++; pthread_mutex_unlock(&g_mu); return; }   /* a core this search does not change */
    g.st.row[i].mce++;
    if (g.cs.phase == CSR_PH_DONE) { g.st.late_unjudged++; pthread_mutex_unlock(&g_mu); return; }
    pthread_mutex_unlock(&g_mu);
    if (g.in_test && i == g.test_idx) {   /* the core under test: the step fails */
        if (!g.test_failed) { g.test_failed = 1; snprintf(g.test_why, sizeof g.test_why, "machine-check error"); }
        return;
    }
    csr_late_error(&g.cs, i);   /* another searched core: its last value + 2, capped at its BIOS value (co_search.c) */
}

static void poll_mce(int flush)
{
    mce_event ev[32];
    int n, i;
    if (!g.mw) return;
    do {
        n = flush ? mce_flush(g.mw, ev, 32) : mce_poll(g.mw, ev, 32);
        for (i = 0; i < n; i++) attribute(&ev[i]);
    } while (n == 32);
    if (mce_lost(g.mw)) { pthread_mutex_lock(&g_mu); g.st.log_lost = 1; pthread_mutex_unlock(&g_mu); }
}

/* ======================================================================
 * the session (cpu_tune.h): every call under s_mu
 * ====================================================================== */
static void *hb_main(void *arg)
{
    long long next = now_ms() + g.hb_ms;
    (void)arg;
    while (!__atomic_load_n(&g.hb_quit, __ATOMIC_ACQUIRE)) {
        long long t = now_ms();
        int rc;
        if (t < next) { nap(0.02); continue; }
        next = t + g.hb_ms;
        if (t - __atomic_load_n(&g.progress_ms, __ATOMIC_ACQUIRE) > g.window_ms) continue;   /* the controller is stuck: no beat */
        if (pthread_mutex_trylock(&s_mu)) continue;   /* a set or the end runs: the service counts it as a beat */
        rc = g_sess->open ? ctune_heartbeat(g_sess) : CTUNE_HB_LIVE;
        if (rc == CTUNE_HB_OVER) {
            pthread_mutex_lock(&g_mu);
            snprintf(g.lost_why, sizeof g.lost_why, "%s", g_sess->msg[0] ? g_sess->msg : "the service ended the session");
            pthread_mutex_unlock(&g_mu);
            __atomic_store_n(&g.lost, 1, __ATOMIC_RELEASE);
            __atomic_store_n(&g.tstop, 1, __ATOMIC_RELEASE);
        }
        pthread_mutex_unlock(&s_mu);
    }
    return NULL;
}

static void hb_stop(void)
{
    if (!g.have_hb) return;
    __atomic_store_n(&g.hb_quit, 1, __ATOMIC_RELEASE);
    pthread_join(g.hb, NULL);
    g.have_hb = 0;
}

/* end the session (also one still held from an earlier run) and confirm the start values are back: ctune_end while the service
   still holds it, then ctune_return_check, bounded (HELD: end it again) - cpu_tune.h's rules. 1 = the service confirmed every core
   back; else back says why (never silent) */
static int end_session(char *back, size_t bn)
{
    int i, returned;
    double t0;
    if (bn) back[0] = 0;
    for (i = 0; i < END_TRIES && (g_sess->open || (i == 0 && g_sess->pub[0] && !g_sess->returned)); i++) {
        pthread_mutex_lock(&s_mu);
        ctune_end(g_sess);
        pthread_mutex_unlock(&s_mu);
        progress();
        if (g_sess->open) nap(0.5);
    }
    returned = g_sess->returned || !g_sess->pub[0];
    t0 = now_s();
    while (!returned && now_s() - t0 < END_POLL_S) {   /* still returning, held, or not known: ask again, bounded */
        int rc;
        pthread_mutex_lock(&s_mu);
        rc = ctune_return_check(g_sess);
        if (rc == CTUNE_CHECK_HELD) ctune_end(g_sess);
        pthread_mutex_unlock(&s_mu);
        progress();
        returned = g_sess->returned || rc == CTUNE_CHECK_BACK;
        if (!returned) nap(0.5);
    }
    if (!returned) snprintf(back, bn, "the start values are not confirmed back: %s", g_sess->msg[0] ? g_sess->msg : "no answer");
    else if (g_sess->unsaved)
        snprintf(back, bn, "the start values are back, but the service could not save its state (%s)", g_sess->saved_why);
    else if (g_sess->unconfirmed && g.wrote_core0)
        snprintf(back, bn, "Core 0 reads CO 0, which SRS cannot tell apart from an unanswered read on this PC");
    return returned;
}

/* the action in flight became void (a late machine-check error, co_search.h): nothing more of it is written or loaded. Its
   (dropped) verdict settles the decisions; the record says nothing is in flight. 1 = go on with the next action; -1 = end */
static int void_action(void)
{
    g.in_test = 0;
    g.inf.phase = "idle";
    g.inf.core = -1;
    g.inf.value = g.inf.prev = 0;
    g.inf.set = -1;
    if (csr_result(&g.cs, 1, "")) { end_as(COR_REC_SAFETY, "the search's own steps disagree (an SRS fault)"); return -1; }
    rows_update(-1);
    return rec_or_end() ? -1 : 1;
}

/* the heartbeat said the session is over: its words (the service's) end the search, whatever the next request then says */
static int lost_end(void)
{
    char lw[400];
    if (!__atomic_load_n(&g.lost, __ATOMIC_ACQUIRE)) return 0;
    pthread_mutex_lock(&g_mu);
    snprintf(lw, sizeof lw, "%s", g.lost_why);
    pthread_mutex_unlock(&g_mu);
    end_as(COR_REC_STOPPED, "the service ended the session: %s", lw);
    return 1;
}

/* the held values from a read-back of every core */
static void held_from(const cs_read *rb)
{
    int j, k;
    if (!rb || rb->state != COS_OK) return;
    for (j = 0; j < rb->n; j++) if ((k = sess_of_core(rb->core[j])) >= 0) g.held[k] = rb->co[j];
}

/* one write request: the checks of its own, the record, the set and its outcome's rule (co_run.h). 0 = written; 1 = the action
   became void before the request (nothing sent: go on with the next action); -1 = the search ends */
static int write_core(int i, int v, int prev, const char *phase, int set)
{
    static cs_read rb;   /* controller thread only */
    int core = g.cs.c[i].core, k = g.sidx[i], start, rc;
    char code[48], msg[700];
    if (core == g.bad_core && g.bad_value != CS_CO_NONE) {   /* test hook: the guard below must stop it */
        v = g.bad_value;
        if (g.bad_target >= 0) core = g.bad_target;   /* another core than the one this step may write */
        g.bad_core = -1;
    }
    if (k < 0 || k >= g.nsess || g_sess->core[k] != core) {
        end_as(COR_REC_SAFETY, "SRS was about to write Core %d, which is not one of the session's cores; nothing was sent (an SRS fault)", core);
        return -1;
    }
    start = g_sess->start[k];
    if (start > 0 || (v != start && (v < CS_CO_MIN || v > 0 || v < g_sess->floor))) {
        end_as(COR_REC_SAFETY, "SRS was about to write CO %d to Core %d (start value %d), outside the search's limits; nothing was sent "
               "(an SRS fault)", v, core, start);
        return -1;
    }
    if (stopping()) return -1;
    g.inf.phase = phase;
    g.inf.core = core;
    g.inf.value = v;
    g.inf.prev = prev;
    g.inf.set = set;
    set_status("%s Core %d: CO %d%s", !strcmp(phase, "returning") ? "Putting back" : "Writing", core, v,
               !strcmp(phase, "returning") ? " (its start value)" : "");
    if (rec_or_end()) return -1;
    if (core == g.pause_core && v == g.pause_value && g.pause_ms > 0) {   /* test hook: the window between the record and the poll */
        double t0 = now_s();
        g.pause_core = -1;
        while (now_s() - t0 < g.pause_ms / 1000.0 && !stopping()) { progress(); poll_mce(0); nap(0.02); }   /* (the time a real tick polls) */
    }
    if (g.hang) {   /* SRS_TEST_CO_HANG_WRITE: stuck before the request, outside s_mu, with no progress, until Stop */
        g.hang = 0;
        while (!stopping()) nap(0.05);
        return -1;
    }
    poll_mce(0);
    if (g.cs.inflight == 2) return void_action();   /* a late error made this action void: no deeper value without a passed test */
    if (stopping()) return -1;
    pthread_mutex_lock(&s_mu);
    rc = ctune_set(g_sess, core, v, 0, &rb);   /* ignore_smu_tool 0: a program that started since the begin stops the search */
    snprintf(code, sizeof code, "%s", g_sess->code);
    snprintf(msg, sizeof msg, "%s", g_sess->msg[0] ? g_sess->msg : g_sess->code);
    if (rc == CTUNE_OK && core == 0 && g_sess->unconfirmed) {   /* M-1: only when this search wrote core 0 itself */
        pthread_mutex_lock(&g_mu);
        g.st.unconfirmed = 1;
        pthread_mutex_unlock(&g_mu);
    }
    pthread_mutex_unlock(&s_mu);
    progress();
    if (rc == CTUNE_OK && core == 0) g.wrote_core0 = 1;
    if (rc != CTUNE_OK && lost_end()) return -1;
    switch (rc) {
    case CTUNE_OK:
        held_from(&rb);
        if (g.held[k] != v) {   /* (ctune_set already refuses a read-back without the core at the asked value) */
            end_as(COR_REC_SAFETY, "Core %d reads CO %d after it was set to %d", core, g.held[k], v);
            return -1;
        }
        return 0;
    case CTUNE_REFUSED:
        if (!strcmp(code, "outside-limits") || !strcmp(code, "no-such-core"))
            end_as(COR_REC_SAFETY, "the service refused a write SRS should never ask for (%s): %s", code, msg);
        else end_as(COR_REC_STOPPED, "%s", msg);   /* smu-tool-new names the program; smu-tool-locked, state-unwritable, returning ... */
        return -1;
    case CTUNE_NOT_SENT: end_as(COR_REC_STOPPED, "%s", msg); return -1;
    case CTUNE_STOPPED: end_as(COR_REC_SAFETY, "%s", msg); return -1;
    case CTUNE_UNKNOWN:
        end_as(COR_REC_SAFETY, "the service gave no readable answer to a write, so what it did is not known (%s)", msg);
        return -1;
    case CTUNE_LOST: end_as(COR_REC_STOPPED, "the service no longer has the session: %s", msg); return -1;
    default: end_as(COR_REC_SAFETY, "the write gave an answer SRS does not know (%d)", rc); return -1;
    }
}

/* every core to its want: first each core that goes back to its start value (its own step), then the others */
static int apply_want(const csr_action *a)
{
    int pass, i;
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < g.cs.n; i++) {
            int k = g.sidx[i], want = a->want[i], back = want == g.cs.c[i].bios;
            if (g.held[k] == want || back != (pass == 0)) continue;
            int rc = write_core(i, want, g.held[k], back ? "returning" : "applying", a->set);
            if (rc) return rc;   /* 1 = void, -1 = end */
        }
    return 0;
}

/* every core read through the service and compared with what it must hold now: want for a searched core, the start value for
   the others. 0 = as it must be (*test_co = the test core's value); -1 = not (the search ends, SAFETY) */
static int check_co(const csr_action *a, const char *when, int *test_co)
{
    static cs_read r;   /* controller thread only */
    char diff[300] = "";
    int k, nd = 0;
    gtune_cpu_co(&r);
    progress();
    if (r.state != COS_OK) {
        end_as(COR_REC_SAFETY, "the CO could not be read %s the test (%s), so the step is not believed", when, r.why[0] ? r.why : "no reading");
        return -1;
    }
    for (k = 0; k < g.nsess; k++) {
        int core = g_sess->core[k], i = idx_of_core(core), want = i >= 0 ? a->want[i] : g_sess->start[k], got;
        if (!cs_co_of(&r, core, &got)) got = CS_CO_NONE;
        if (i >= 0 && i == a->test_idx && test_co) *test_co = got;
        if (got == want) continue;
        if (nd++ < 6) {
            char x[16], y[16];
            co_text(want, x, sizeof x);
            co_text(got, y, sizeof y);
            snprintf(diff + strlen(diff), sizeof diff - strlen(diff), "%score %d %s -> %s", nd > 1 ? ", " : "", core, x, y);
        }
    }
    if (!nd) return 0;
    if (lost_end()) return -1;   /* the service gave the session up and put the start values back: that is the change */
    end_as(COR_REC_SAFETY, "CO changed %s the test (another SMU program, or the PC slept): %s", strcmp(when, "after") ? "before" : "during",
           diff);
    return -1;
}

/* ======================================================================
 * one test step
 * ====================================================================== */
typedef struct { int i, cpu, set, load, n, unstable; } tick_ctx;

static int step_tick(void *arg, double elapsed_s, double left_s)
{
    tick_ctx *c = arg;
    (void)elapsed_s;
    progress();
    poll_mce(0);
    if (__atomic_load_n(&g.stop, __ATOMIC_ACQUIRE) || __atomic_load_n(&g.lost, __ATOMIC_ACQUIRE))
        __atomic_store_n(&g.tstop, 1, __ATOMIC_RELEASE);
    if (c->unstable && !g.test_failed) { g.test_failed = 1; snprintf(g.test_why, sizeof g.test_why, "wrong result"); }   /* test hook */
    if (g.cs.inflight == 2 && !g.void_step) {   /* a late error restarted the final run: these values no longer hold */
        g.void_step = 1;
        __atomic_store_n(&g.tstop, 1, __ATOMIC_RELEASE);
    }
    if (++c->n % 5 == 1) sample(c->i, c->cpu);
    pthread_mutex_lock(&g_mu);
    g.st.step_left_s = left_s > 0 ? left_s : 0;
    snprintf(g.st.status, sizeof g.st.status, "%sCore %d (CPU %d): CO %d, %s set, %s, %.0f s left",
             g.cs.phase == CSR_PH_FINAL ? "Final run: " : "", g.cs.c[c->i].core, c->cpu, g.inf.value, set_word[c->set == CSR_STANDARD],
             cl_name[c->load], g.st.step_left_s);
    pthread_mutex_unlock(&g_mu);
    return g.test_failed;
}

/* 1 = the test core is unstable at the value read for it (SRS_TEST_CO_UNSTABLE) */
static int unstable_hook(int core, int co)
{
    int j;
    for (j = 0; j < g.nunst; j++) if (g.unst_core[j] == core && co != CS_CO_NONE && co <= g.unst_v[j]) return 1;
    return 0;
}

/* the loads of one step. 0 = a verdict (*pass, g.test_why); 1 = the action became void (no verdict, go on); -1 = no verdict and the
   search ends (Stop, a lost session, a step that could not run) */
static int run_loads(int i, int set, int test_co, int *pass)
{
    const ct_core *tc = &g.all[g.tidx[i]];
    int l;
    tick_ctx tc_;
    *pass = 1;
    g.void_step = 0;
    for (l = 0; l < g.nloads; l++) {
        ctest_req rq;
        ctest_out out;
        memset(&tc_, 0, sizeof tc_);
        tc_.i = i;
        tc_.cpu = tc->cpu[0];
        tc_.set = set;
        tc_.load = g.loads[l];
        tc_.unstable = unstable_hook(tc->index, test_co);
        pthread_mutex_lock(&g_mu);
        g.st.cur_load = g.loads[l];
        pthread_mutex_unlock(&g_mu);
        memset(&rq, 0, sizeof rq);
        rq.cpus = &tc->cpu[0];   /* one thread, its sibling idle (owner Q11) */
        rq.ncpu = 1;
        rq.load = g.loads[l];
        rq.secs = g.secs[set == CSR_STANDARD];
        rq.watchdog_s = g.wd_s;
        rq.stop = &g.tstop;
        rq.tick = step_tick;
        rq.arg = &tc_;
        rq.fault_at_stop = g.fault_at_stop;
        ctest_run(&rq, &out);
        progress();
        if (g.void_step && !stopping() && !g.end_kind) { __atomic_store_n(&g.tstop, 0, __ATOMIC_RELEASE); return 1; }
        if (stopping() || g.end_kind) return -1;   /* Stop, a lost session, a reason to end: no verdict */
        switch (out.verdict) {
        case CTEST_PASS: continue;
        case CTEST_WRONG: *pass = 0; snprintf(g.test_why, sizeof g.test_why, "wrong result"); return 0;
        case CTEST_HANG: *pass = 0; snprintf(g.test_why, sizeof g.test_why, "load stopped responding"); return 0;
        case CTEST_CALLER:
            if (g.test_failed) { *pass = 0; return 0; }   /* a machine-check error on the test core (or the test hook) */
            end_as(COR_REC_SAFETY, "the test step was ended with no reason given (an SRS fault)");
            return -1;
        case CTEST_STOP: return -1;
        case CTEST_NOPIN: end_as(COR_REC_STOPPED, "CPU %d is not available, so Core %d could not be tested", out.cpu, tc->index); return -1;
        case CTEST_NOLOAD: end_as(COR_REC_STOPPED, "the load could not start (out of memory)"); return -1;
        case CTEST_NOTHREAD: end_as(COR_REC_STOPPED, "the load could not start (out of memory or threads)"); return -1;
        case CTEST_BADREQ: end_as(COR_REC_SAFETY, "the test step was set up wrongly (an SRS fault)"); return -1;
        default: end_as(COR_REC_SAFETY, "the test step gave an unknown verdict (%d, an SRS fault)", out.verdict); return -1;
        }
    }
    if (g.test_failed) *pass = 0;   /* an error the last tick saw */
    return 0;
}

/* a CSR_ACT_TEST: 0 = its verdict is in; -1 = the search ends */
static int do_test(const csr_action *a)
{
    int i = a->test_idx, core = g.cs.c[i].core, pass = 1, test_co = CS_CO_NONE, rc;
    g.test_idx = i;
    if ((rc = apply_want(a))) return rc > 0 ? 0 : -1;
    g.inf.phase = "testing";
    g.inf.core = core;
    g.inf.value = a->want[i];
    g.inf.prev = a->want[i];
    g.inf.set = a->set;
    pthread_mutex_lock(&g_mu);
    g.st.cur_core = core;
    g.st.cur_set = a->set;
    snprintf(g.st.status, sizeof g.st.status, "Core %d: CO %d, %s set", core, a->want[i], set_word[a->set == CSR_STANDARD]);
    pthread_mutex_unlock(&g_mu);
    if (rec_or_end()) return -1;
    if (check_co(a, "before", &test_co)) return -1;
    if (core == g.ptest_core && a->want[i] == g.ptest_value && g.ptest_ms > 0) {   /* test hook: the window after the CO read */
        double t0 = now_s();
        g.ptest_core = -1;
        while (now_s() - t0 < g.ptest_ms / 1000.0 && !stopping()) { progress(); poll_mce(0); nap(0.02); }
    }
    poll_mce(0);   /* until here an error tied to the test core is a late one: it makes this action void (co_search.h) */
    if (g.cs.inflight == 2) return void_action() > 0 ? 0 : -1;   /* no load at a value whose action became void */
    g.test_failed = 0;   /* from here an error tied to the test core fails this step (attribute) */
    g.test_why[0] = 0;
    g.in_test = 1;
    rows_update(a->set);
    rc = run_loads(i, a->set, test_co, &pass);
    if (rc > 0) return void_action() > 0 ? 0 : -1;
    if (rc) { g.in_test = 0; return -1; }
    poll_mce(0);
    if (g.test_failed) pass = 0;
    if (check_co(a, "after", NULL)) { g.in_test = 0; return -1; }   /* the verdict is not believed */
    g.in_test = 0;
    if (csr_result(&g.cs, pass, pass ? "" : g.test_why)) { end_as(COR_REC_SAFETY, "the search's own steps disagree (an SRS fault)"); return -1; }
    g.inf.phase = "idle";
    pthread_mutex_lock(&g_mu);
    g.st.cur_core = g.st.cur_load = g.st.cur_set = -1;
    g.st.step_left_s = 0;
    pthread_mutex_unlock(&g_mu);
    rows_update(-1);
    return rec_or_end();
}

static int late_wait_s(void)
{
    char p[300];
    long v;
    int w;
    snprintf(p, sizeof p, "%s/sys/devices/system/machinecheck/machinecheck0/check_interval", co_root());
    if (rd_num(p, &v) || v <= 0 || v > LATE_MAX_S) v = LATE_MAX_S;
    w = (int)v;
    return w < LATE_MIN_S ? LATE_MIN_S : w;
}

/* the CSR_ACT_LATE_WAIT: every found value applied, wait for errors the kernel reports late. 0 = its verdict is in */
static int do_late(const csr_action *a)
{
    double t0, end, t;
    int rc;
    g.test_idx = -1;
    if ((rc = apply_want(a))) return rc > 0 ? 0 : -1;
    g.inf.phase = "late_wait";
    g.inf.core = -1;
    g.inf.value = g.inf.prev = 0;
    g.inf.set = -1;
    if (rec_or_end()) return -1;
    if (check_co(a, "before", NULL)) return -1;
    t0 = now_s();
    end = t0 + late_wait_s();
    pthread_mutex_lock(&g_mu);
    g.st.phase = CSR_PH_LATE;
    g.st.late_left_s = end - t0;
    pthread_mutex_unlock(&g_mu);
    while ((t = now_s()) < end && !stopping() && g.cs.inflight != 2) {   /* (void: a found core failed late, the final run restarts) */
        if (__atomic_load_n(&g.skip, __ATOMIC_ACQUIRE)) {
            double e2 = t0 + 1.0 > t ? t0 + 1.0 : t;   /* at least 1 s, so a report being written completes */
            if (e2 < end) { end = e2; pthread_mutex_lock(&g_mu); g.st.late_skipped = 1; pthread_mutex_unlock(&g_mu); }
        }
        pthread_mutex_lock(&g_mu);
        g.st.late_left_s = end - t > 0 ? end - t : 0;
        snprintf(g.st.status, sizeof g.st.status, "Every core has its found value. Waiting %.0f s more for errors the kernel reports late "
                 "(Skip ends the wait).", g.st.late_left_s);
        pthread_mutex_unlock(&g_mu);
        nap(TICK_S * 2);
        progress();
        poll_mce(0);
    }
    if (stopping()) return -1;
    poll_mce(0);
    poll_mce(1);   /* the open report too: csr_late_error after DONE would change nothing */
    if (check_co(a, "after", NULL)) return -1;
    if (csr_result(&g.cs, 1, "")) {   /* an error tied to a found core already restarted the final run (the action is void) */
        end_as(COR_REC_SAFETY, "the search's own steps disagree (an SRS fault)");
        return -1;
    }
    g.inf.phase = "idle";
    pthread_mutex_lock(&g_mu);
    g.st.late_left_s = 0;
    pthread_mutex_unlock(&g_mu);
    rows_update(-1);
    return rec_or_end();
}

/* ======================================================================
 * begin, the loop, the end
 * ====================================================================== */
/* the session and the decisions' start. 0 = begun; -1 = not (not_started, end_why, ask) */
static int session_begin(void)
{
    int rc, i, n = 0, core[CT_MAX_CORES], bios[CT_MAX_CORES];
    char why[200] = "", back[400] = "";
    int tries;
    for (tries = 0; ; tries++) {
        pthread_mutex_lock(&s_mu);   /* (a retry never re-sends the user's answers: any question is asked afresh) */
        rc = ctune_begin_accept(g_sess, tries ? 0 : g.cfg.ignore_smu_tool, g.cfg.co_floor, tries ? 0 : g.cfg.accept_current);
        pthread_mutex_unlock(&s_mu);
        progress();
        /* I-1: an earlier session of this window is still held ("session-open" / "session-held"): cpu_tune.h says end it first.
           Begin once more ONLY when the service confirmed it back (never over values that may be the earlier session's, as start
           values); else not started, red, with the service's words - the user's next Start is the answer, and shows them first */
        if (rc == CTUNE_REFUSED && !tries && (g_sess->open || g_sess->returning || !strcmp(g_sess->code, "session-open") ||
                                              !strcmp(g_sess->code, "session-held"))) {
            char first[400];
            snprintf(first, sizeof first, "%s", g_sess->msg);
            set_status("Ending an earlier CO session of this window that is still held.");
            if (end_session(back, sizeof back) && !stopping()) {
                if (back[0]) {   /* back, with a note (its state not saved): shown before this search begins, never green */
                    pthread_mutex_lock(&g_mu);
                    snprintf(g.st.earlier, sizeof g.st.earlier, "an earlier CO session of this window: %s", back);
                    pthread_mutex_unlock(&g_mu);
                    back[0] = 0;
                }
                continue;
            }
            if (stopping()) snprintf(g_sess->msg, sizeof g_sess->msg, "stopped before the session began (an earlier CO session of this "
                                     "window was being ended)");
            else {
                snprintf(g_sess->msg, sizeof g_sess->msg, "%s", first);
                if (!back[0]) snprintf(back, sizeof back, "the earlier session is not confirmed ended");
                snprintf(g.earlier_latch, sizeof g.earlier_latch, "an earlier CO session of this window: %s", back);
            }
        }
        break;
    }
    if (rc != CTUNE_OK) {
        pthread_mutex_lock(&g_mu);
        g.st.not_started = 1;
        g.st.ask = g_sess->ask;
        snprintf(g.st.end_why, sizeof g.st.end_why, "%s", g_sess->msg[0] ? g_sess->msg : g_sess->code[0] ? g_sess->code : "the session did not begin");
        if (rc == CTUNE_UNKNOWN)
            snprintf(g.st.back_why, sizeof g.st.back_why, "the service gave no readable answer to the begin; if it began a session, it puts "
                     "the start values back 20 s after the last heartbeat");
        else if (back[0]) snprintf(g.st.back_why, sizeof g.st.back_why, "an earlier CO session of this window: %s", back);
        pthread_mutex_unlock(&g_mu);
        return -1;
    }
    g.nsess = g_sess->n;
    for (i = 0; i < g.nsess; i++) g.held[i] = g_sess->start[i];
    if (g.cfg.ncores == 0) for (i = 0; i < g.nsess && n < CT_MAX_CORES; i++) core[n++] = g_sess->core[i];
    else for (i = 0; i < g.cfg.ncores; i++) core[n++] = g.cfg.cores[i];
    for (i = 0; i < n; i++) {
        int k = sess_of_core(core[i]), t;
        for (t = 0; t < g.nall && g.all[t].index != core[i]; t++) { }
        if (k < 0 || t >= g.nall || g.all[t].ncpu < 1) { snprintf(why, sizeof why, "Core %d is not one the service can change", core[i]); break; }
        g.sidx[i] = k;
        g.tidx[i] = t;
        bios[i] = g_sess->start[k];
    }
    if (!why[0] && csr_init(&g.cs, core, bios, n, g_sess->floor, CSR_CAP, why, sizeof why)) { }
    if (why[0]) {   /* nothing was written: end the session at once (and say so when that is not confirmed) */
        int ok = end_session(back, sizeof back);
        pthread_mutex_lock(&g_mu);
        g.st.not_started = 1;
        snprintf(g.st.end_why, sizeof g.st.end_why, "%s", why);
        if (!ok) snprintf(g.st.back_why, sizeof g.st.back_why, "%s", back);
        pthread_mutex_unlock(&g_mu);
        return -1;
    }
    pthread_mutex_lock(&g_mu);
    g.st.nrows = n;
    for (i = 0; i < n; i++) {
        cor_row *r = &g.st.row[i];
        const ct_core *tc = &g.all[g.tidx[i]];
        int j;
        memset(r, 0, sizeof *r);
        r->core = core[i];
        r->cpus_n = tc->ncpu < CT_MAX_SMT ? tc->ncpu : CT_MAX_SMT;
        for (j = 0; j < r->cpus_n; j++) r->cpus[j] = tc->cpu[j];
        r->max_temp_c = -1;
        r->set = -1;
    }
    snprintf(g.st.tools, sizeof g.st.tools, "%s", g_sess->tools);
    pthread_mutex_unlock(&g_mu);
    rows_update(-1);
    return 0;
}

/* the end, every way: the heartbeat stopped, the session ended (confirmed, or why not), the record, the lock */
static void finish(int began)
{
    int kind, i, returned = 0;
    char back[400] = "", lost[400];
    const char *state;
    hb_stop();
    pthread_mutex_lock(&g_mu);
    snprintf(lost, sizeof lost, "%s", g.lost_why);
    pthread_mutex_unlock(&g_mu);
    if (__atomic_load_n(&g.lost, __ATOMIC_ACQUIRE)) end_as(COR_REC_STOPPED, "the service ended the session: %s", lost);
    else if (__atomic_load_n(&g.stop, __ATOMIC_ACQUIRE)) end_as(COR_REC_STOPPED, "%s", "");
    else if (!g.end_kind) end_as(COR_REC_DONE, "%s", "");
    kind = g.end_kind;
    if (began) {
        set_status("Putting every core back at its start value.");
        g.inf.phase = "ending";   /* M-7: a crash from here on is not tied to the last tested core (Task 11: as nothing in flight) */
        g.inf.core = -1;
        g.inf.value = g.inf.prev = 0;
        g.inf.set = -1;
        if (cor_rec_write("running")) { /* the end goes on: the start values matter more than this record */ }
        if (g.keep_session) snprintf(back, sizeof back, "the session was not ended (test hook SRS_TEST_CO_KEEP_SESSION)");
        else returned = end_session(back, sizeof back);
    }
    if (g.mw) {
        poll_mce(0);
        poll_mce(1);
        mce_close(g.mw);
        g.mw = NULL;
    }
    rows_update(-1);
    pthread_mutex_lock(&g_mu);
    g.st.returned = returned;
    snprintf(g.st.back_why, sizeof g.st.back_why, "%s", back);
    snprintf(g.st.end_why, sizeof g.st.end_why, "%s", g.end_why);
    g.st.safety_stop = kind == COR_REC_SAFETY;
    g.st.stopped = kind == COR_REC_STOPPED || kind == COR_REC_SAFETY;
    if (g.st.stopped) g.st.late_skipped = 1;
    g.st.cur_core = g.st.cur_load = g.st.cur_set = -1;
    g.st.step_left_s = g.st.late_left_s = 0;
    for (i = 0; i < g.st.nrows; i++) g.st.row[i].set = -1;
    if (kind == COR_REC_SAFETY) snprintf(g.st.status, sizeof g.st.status, "Stopped (safety): %s", g.end_why);
    else if (kind == COR_REC_STOPPED) snprintf(g.st.status, sizeof g.st.status, "Stopped%s%s", g.end_why[0] ? ": " : ".", g.end_why);
    else snprintf(g.st.status, sizeof g.st.status, "Finished: %s", g.st.table[0] ? g.st.table : "no core has a found value");
    pthread_mutex_unlock(&g_mu);
    if (began) {
        state = kind == COR_REC_SAFETY ? "safety" : kind == COR_REC_STOPPED ? "stopped" : "done";
        g.inf.phase = "idle";
        g.inf.core = -1;
        g.inf.value = g.inf.prev = 0;
        g.inf.set = -1;
        if (cor_rec_write(state) && rec_fallback(state)) {
            pthread_mutex_lock(&g_mu);
            snprintf(g.st.back_why + strlen(g.st.back_why), sizeof g.st.back_why - strlen(g.st.back_why), "%sthe search record could not be "
                     "written, and the old one could not be cleared either: it may wrongly read as a crash at the next start",
                     g.st.back_why[0] ? "; " : "");
            pthread_mutex_unlock(&g_mu);
        }
    }
    pthread_mutex_lock(&g_mu);
    g.st.rec_kind = began ? kind : COR_REC_NONE;
    g.st.rec_own = 1;
    if (g.lock_fd >= 0) { close(g.lock_fd); g.lock_fd = -1; }   /* after the final record */
    g.st.running = 0;   /* last: cor_tick then joins this thread */
    pthread_mutex_unlock(&g_mu);
}

static void *ctl_main(void *arg)
{
    int began;
    (void)arg;
    set_status("Beginning the session with SRS's GPU service.");
    began = !session_begin();
    if (began) {
        pthread_mutex_lock(&g_mu);
        g.st.began = 1;
        pthread_mutex_unlock(&g_mu);
    } else {
        pthread_mutex_lock(&g_mu);
        g.latch_current = g.st.ask == CTUNE_ASK_CURRENT;   /* M-6: only the next start may answer this question */
        if (!g.earlier_latch[0] && g.st.earlier[0])   /* the note this start showed stays for the next one (csr_init, UNKNOWN ...) */
            snprintf(g.earlier_latch, sizeof g.earlier_latch, "%s", g.st.earlier);
        snprintf(g.st.status, sizeof g.st.status, "Not started: %s", g.st.end_why);
        g.st.rec_kind = COR_REC_NONE;
        if (g.mw) { mce_close(g.mw); g.mw = NULL; }
        if (g.lock_fd >= 0) { close(g.lock_fd); g.lock_fd = -1; }
        g.st.running = 0;
        pthread_mutex_unlock(&g_mu);
        return NULL;
    }
    g.inf.phase = "idle";
    g.inf.core = -1;
    g.inf.set = -1;
    if (!rec_or_end()) {
        progress();
        __atomic_store_n(&g.hb_quit, 0, __ATOMIC_RELEASE);
        if (!pthread_create(&g.hb, NULL, hb_main, NULL)) g.have_hb = 1;
        else end_as(COR_REC_STOPPED, "the heartbeat could not start (out of threads)");
    }
    while (!g.end_kind && !stopping()) {
        csr_action a;
        csr_next(&g.cs, &a);
        if (a.kind == CSR_ACT_DONE) break;
        poll_mce(0);   /* an error that came between actions is charged before the next one begins (co_search.h) */
        csr_next(&g.cs, &a);
        if (a.kind == CSR_ACT_DONE) break;
        if (csr_begin(&g.cs, &a)) { end_as(COR_REC_SAFETY, "the search's own steps disagree (an SRS fault)"); break; }
        rows_update(a.set);
        if (a.kind == CSR_ACT_TEST ? do_test(&a) : do_late(&a)) break;
    }
    finish(1);
    return NULL;
}

/* ======================================================================
 * public
 * ====================================================================== */
/* SRS_TEST_CO_LOADS: the loads named (cl_id, comma list), 0 = no hook */
static unsigned hook_loads(void)
{
    const char *v = testing() ? getenv("SRS_TEST_CO_LOADS") : NULL;
    char b[200], *t, *sv = NULL;
    unsigned m = 0;
    int l;
    if (!v || !*v) return 0;
    snprintf(b, sizeof b, "%s", v);
    for (t = strtok_r(b, ",", &sv); t; t = strtok_r(NULL, ",", &sv))
        for (l = 0; l < CL_N; l++) if (!strcmp(t, cl_id[l])) m |= 1u << l;
    return m;
}

void cor_cfg_default(cor_cfg *c)
{
    int l;
    unsigned h = hook_loads();
    memset(c, 0, sizeof *c);
    c->threads = CC_T_ONE;
    for (l = 0; l < CL_N; l++) if (cl_available(l) && (!h || (h & (1u << l)))) c->loads |= 1u << l;
}

/* the test hooks, read at each start */
static void read_hooks(void)
{
    const char *u = testing() ? getenv("SRS_TEST_CO_UNSTABLE") : NULL, *rl = testing() ? getenv("SRS_TEST_CO_REC_LOG") : NULL;
    g.hb_ms = hook_int("SRS_TEST_CO_HB_MS", 50, 60000, HB_EVERY_MS);
    g.window_ms = hook_int("SRS_TEST_CO_PROGRESS_MS", 100, 600000, PROGRESS_MS);
    g.hang = hook_int("SRS_TEST_CO_HANG_WRITE", 0, 1, 0);
    g.fault_at_stop = hook_int("SRS_TEST_CYCLER_FAULT_AT_STOP", 0, 1, 0);
    g.wd_s = WATCHDOG_S;
    if (testing() && getenv("SRS_TEST_CYCLER_WATCHDOG")) {
        double w = strtod(getenv("SRS_TEST_CYCLER_WATCHDOG"), NULL);
        if (w > 0) g.wd_s = w;
    }
    g.nunst = 0;
    if (u) {
        char b[300], *t, *sv = NULL;
        snprintf(b, sizeof b, "%s", u);
        for (t = strtok_r(b, ",", &sv); t && g.nunst < 16; t = strtok_r(NULL, ",", &sv)) {
            int c, v;
            if (sscanf(t, "%d:%d", &c, &v) == 2) { g.unst_core[g.nunst] = c; g.unst_v[g.nunst] = v; g.nunst++; }
        }
    }
    snprintf(g.reclog, sizeof g.reclog, "%s", rl && rl[0] == '/' ? rl : "");
    g.bad_core = g.pause_core = -1;
    g.bad_value = g.pause_value = CS_CO_NONE;
    g.pause_ms = 0;
    g.bad_target = -1;
    if (testing() && getenv("SRS_TEST_CO_BAD_WANT") &&
        sscanf(getenv("SRS_TEST_CO_BAD_WANT"), "%d:%d:%d", &g.bad_core, &g.bad_value, &g.bad_target) < 2)
        g.bad_core = -1;
    g.ptest_core = -1;
    if (testing() && getenv("SRS_TEST_CO_PAUSE_TEST") &&
        sscanf(getenv("SRS_TEST_CO_PAUSE_TEST"), "%d:%d:%d", &g.ptest_core, &g.ptest_value, &g.ptest_ms) != 3)
        g.ptest_core = -1;
    if (testing() && getenv("SRS_TEST_CO_PAUSE_APPLY") &&
        sscanf(getenv("SRS_TEST_CO_PAUSE_APPLY"), "%d:%d:%d", &g.pause_core, &g.pause_value, &g.pause_ms) != 3)
        g.pause_core = -1;
    g.keep_session = hook_int("SRS_TEST_CO_KEEP_SESSION", 0, 1, 0);
}

int cor_start(const cor_cfg *c, char *why, size_t n)
{
    int i, j, l, fd;
    unsigned loads = 0, h = hook_loads();
    char w[300], mwhy[160] = "";
    if (n) why[0] = 0;
    if (!c) { snprintf(why, n, "No settings."); return -1; }
    if (g.have_th) {
        int running;
        pthread_mutex_lock(&g_mu);
        running = g.st.running;
        pthread_mutex_unlock(&g_mu);
        if (running) { snprintf(why, n, "A CO search is already going."); return -1; }
        pthread_join(g.th, NULL);
        g.have_th = 0;
    }
    if (c->threads != CC_T_ONE) { snprintf(why, n, "A CO search tests one thread per core (its sibling idle)."); return -1; }
    if (c->co_floor && (c->co_floor < CS_CO_MIN || c->co_floor > -1)) { snprintf(why, n, "The lowest CO must be %d to -1.", CS_CO_MIN); return -1; }
    g.nloads = 0;
    for (l = 0; l < CL_N; l++)
        if ((c->loads & (1u << l)) && cl_available(l) && (!h || (h & (1u << l)))) { g.loads[g.nloads++] = l; loads |= 1u << l; }
    if (!g.nloads) { snprintf(why, n, "No load to run: none of the checked loads can run on this CPU."); return -1; }
    g.nall = ct_cores(g.all, CT_MAX_CORES);
    if (g.nall <= 0) { snprintf(why, n, "The CPU cores cannot be read from /sys/devices/system/cpu."); return -1; }
    if (c->ncores < 0 || c->ncores > CT_MAX_CORES) { snprintf(why, n, "Too many cores asked for."); return -1; }
    for (i = 0; i < c->ncores; i++) {
        for (j = 0; j < g.nall && g.all[j].index != c->cores[i]; j++) { }
        if (j == g.nall) { snprintf(why, n, "There is no core %d (this CPU has cores 0 to %d).", c->cores[i], g.nall - 1); return -1; }
        for (j = 0; j < i; j++)
            if (c->cores[j] == c->cores[i]) { snprintf(why, n, "Core %d is asked for twice.", c->cores[i]); return -1; }
    }
    if (c->accept_current && !g.latch_current) {   /* M-6: never dropped silently */
        snprintf(why, n, "\"Keep the current CO values\" answers the question \"the CPU still holds the last session's test values\": "
                 "start once without it; when that question is asked, start again with it.");
        return -1;
    }
    if (!g_sess && !(g_sess = calloc(1, sizeof *g_sess))) { snprintf(why, n, "Out of memory."); return -1; }
    /* the run lock first, then the gate (load_gate.h: a second search fails here; two loads starting at once never both run) */
    if ((fd = rr_lock_take(LOCK_NAME)) < 0) {
        if (errno == EWOULDBLOCK) snprintf(why, n, "A CO search is going in this or another SRS window; wait for it or press Stop on its page.");
        else snprintf(why, n, "The search record cannot be written (%s), so a crash could not be tied to the right core.", strerror(errno));
        return -1;
    }
    if (lg_blocked(LG_CO_SEARCH, w, sizeof w)) {
        close(fd);
        capital(w);
        snprintf(why, n, "%s", w);
        return -1;
    }
    pthread_mutex_lock(&g_mu);
    memset(&g.st, 0, sizeof g.st);
    g.lost_why[0] = 0;
    g.st.running = 1;
    g.st.cur_core = g.st.cur_load = g.st.cur_set = -1;
    g.st.phase = -1;   /* until the session began (began) */
    snprintf(g.st.earlier, sizeof g.st.earlier, "%s", g.earlier_latch);   /* shown from now on, before the session begins */
    g.earlier_latch[0] = 0;
    snprintf(g.st.status, sizeof g.st.status, "Starting.");
    pthread_mutex_unlock(&g_mu);
    g.cfg = *c;
    g.cfg.loads = loads;
    g.cfg.accept_current = c->accept_current;   /* (M-6: only right after that question, checked above) */
    g.latch_current = 0;
    {
        cc_cfg cq;
        memset(&cq, 0, sizeof cq);
        cq.preset = CC_QUICK;
        g.secs[CSR_QUICK] = cc_step_seconds(&cq, g.nloads);
        cq.preset = CC_STANDARD;
        g.secs[CSR_STANDARD] = cc_step_seconds(&cq, g.nloads);
    }
    read_hooks();
    find_k10temp();
    memset(&g.cs, 0, sizeof g.cs);
    memset(&g.inf, 0, sizeof g.inf);
    g.inf.core = -1;
    g.nsess = 0;
    g.test_idx = -1;
    g.in_test = g.test_failed = g.void_step = g.wrote_core0 = 0;
    g.end_kind = 0;
    g.end_why[0] = 0;
    g.lock_fd = fd;
    g.mw = mce_open(mwhy, sizeof mwhy);
    pthread_mutex_lock(&g_mu);
    g.st.errors_checked = g.mw != NULL;
    snprintf(g.st.errors_why, sizeof g.st.errors_why, "%s", g.mw ? "" : mwhy);
    pthread_mutex_unlock(&g_mu);
    __atomic_store_n(&g.stop, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g.tstop, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g.skip, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g.lost, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g.hb_quit, 0, __ATOMIC_RELEASE);
    progress();
    if (pthread_create(&g.th, NULL, ctl_main, NULL)) {
        if (g.mw) { mce_close(g.mw); g.mw = NULL; }
        close(fd);
        g.lock_fd = -1;
        pthread_mutex_lock(&g_mu);
        g.st.running = 0;
        pthread_mutex_unlock(&g_mu);
        snprintf(why, n, "The CO search could not start a thread.");
        return -1;
    }
    g.have_th = 1;
    return 0;
}

void cor_cancel_ask(void)
{
    if (g_sess && !cor_active()) ctune_cancel(g_sess);
}

void cor_stop(void)
{
    if (!g.have_th) return;
    __atomic_store_n(&g.stop, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&g.tstop, 1, __ATOMIC_RELEASE);
}

void cor_stop_wait(void)
{
    cor_stop();
    if (!g.have_th) return;
    pthread_join(g.th, NULL);
    g.have_th = 0;
}

void cor_skip_late_wait(void) { __atomic_store_n(&g.skip, 1, __ATOMIC_RELEASE); }

int cor_tick(cor_status *st)
{
    int running;
    pthread_mutex_lock(&g_mu);
    running = g.st.running;
    if (st) *st = g.st;
    pthread_mutex_unlock(&g_mu);
    if (!running && g.have_th) { pthread_join(g.th, NULL); g.have_th = 0; }
    return running;
}

int cor_active(void)
{
    int r;
    pthread_mutex_lock(&g_mu);
    r = g.st.running;
    pthread_mutex_unlock(&g_mu);
    return r;
}

int cor_running_anywhere(void) { return rr_lock_busy(LOCK_NAME) || cor_active(); }

/* ======================================================================
 * the report
 * ====================================================================== */
static const char *state_word(const cor_row *r, const cor_status *st)
{
    switch (r->state) {
    case CSR_WAIT: return st->running ? "waiting" : "not tested";
    case CSR_BIOS_CHECK: return "BIOS value check";
    case CSR_STEPPING: return "stepping down";
    case CSR_REFINE: return "refining";
    case CSR_CONFIRM: return "confirming at the floor";
    case CSR_BACKING_OFF: return "backing off";
    case CSR_FOUND: return "found";
    case CSR_BIOS_FAIL: return "unstable at BIOS value";
    case CSR_CAP_FAIL: return "unstable at BIOS value";
    case CSR_SKIPPED: return "not searched";
    default: return "?";
    }
}

void cor_render(srs_out *o, const cor_status *st, const cor_cfg *c)
{
    static const int tabs[8] = { 49, 140, 235, 330, 425, 640, 900, 1010 };
    char loads[200] = "";
    int i, l, nl = 0, nfound = 0, nbad = 0, nskip = 0, nnot = 0, caveat;
    for (l = 0; l < CL_N; l++)
        if (c && (c->loads & (1u << l)) && cl_available(l)) {
            snprintf(loads + strlen(loads), sizeof loads - strlen(loads), "%s%s", nl ? ", " : "", cl_name[l]);
            nl++;
        }
    so_b(o, C_VALUE, "CO Search (4.0)");
    so_par(o);
    so_t(o, C_LABEL, "Loads  ");
    so_t(o, C_BLACK, loads[0] ? loads : "-");
    so_t(o, C_GRAY, " - one thread per core, its sibling idle (fixed for the search)");
    so_par(o);
    if (st->tools[0]) { so_f(o, C_ORANGE, "Carried on with %s running (your choice).", st->tools); so_par(o); }
    if (st->co_changed[0]) { so_t(o, C_ORANGE, st->co_changed); so_par(o); }
    if (st->earlier[0]) {
        so_f(o, C_RED, "Before this search: %s. Check that every core reads its BIOS CO value (restart the PC if not).", st->earlier);
        so_par(o);
    }
    so_t(o, C_GRAY, st->status);
    so_par(o);
    so_par(o);
    so_tabs(o, tabs, 8);
    so_row(o, 9, (const char *const[]){ "Core", "CPUs", "BIOS CO", "Testing", "Found", "State", "Notes", "Errors (MCE)", "Top clock / temp" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < st->nrows; i++) {
        const cor_row *r = &st->row[i];
        char cc[9][120];
        int col = C_BLACK, j;
        snprintf(cc[0], sizeof cc[0], "%d", r->core);
        cc[1][0] = 0;
        for (j = 0; j < r->cpus_n; j++) snprintf(cc[1] + strlen(cc[1]), sizeof cc[1] - strlen(cc[1]), "%s%d", j ? "," : "", r->cpus[j]);
        co_text(r->bios, cc[2], sizeof cc[2]);
        if (r->now_testing != CS_CO_NONE) {
            co_text(r->now_testing, cc[3], sizeof cc[3]);
            if (r->set >= 0) snprintf(cc[3] + strlen(cc[3]), sizeof cc[3] - strlen(cc[3]), " (%s)", set_word[r->set == CSR_STANDARD]);
        } else snprintf(cc[3], sizeof cc[3], "-");
        co_text(r->found, cc[4], sizeof cc[4]);
        snprintf(cc[5], sizeof cc[5], "%s", state_word(r, st));
        cc[6][0] = 0;
        switch (r->state) {
        case CSR_FOUND:
            nfound++;
            col = C_GREEN;
            if (r->note == CSR_NOTE_AT_BIOS) snprintf(cc[6], sizeof cc[6], "kept at your BIOS value");
            else if (r->note == CSR_NOTE_FLOOR || r->note == CSR_NOTE_AT_FLOOR) snprintf(cc[6], sizeof cc[6], "at the lowest CO allowed");
            else if (r->note == CSR_NOTE_RAISED_FINAL) snprintf(cc[6], sizeof cc[6], "raised in the final run");
            break;
        case CSR_BIOS_FAIL: case CSR_CAP_FAIL: nbad++; col = C_RED; snprintf(cc[6], sizeof cc[6], "%s", r->why); break;
        case CSR_SKIPPED: nskip++; col = C_GRAY; snprintf(cc[6], sizeof cc[6], "%s", r->why); break;
        default: nnot++; col = st->running ? C_ORANGE : C_GRAY; if (r->why[0]) snprintf(cc[6], sizeof cc[6], "last failure: %s", r->why); break;
        }
        if (!st->errors_checked) snprintf(cc[7], sizeof cc[7], "not checked");
        else snprintf(cc[7], sizeof cc[7], "%d", r->mce);
        if (r->top_mhz > 0 && r->max_temp_c >= 0) snprintf(cc[8], sizeof cc[8], "%d MHz / %d\xC2\xB0" "C", r->top_mhz, r->max_temp_c);
        else if (r->top_mhz > 0) snprintf(cc[8], sizeof cc[8], "%d MHz", r->top_mhz);
        else snprintf(cc[8], sizeof cc[8], "-");
        so_row(o, 9, (const char *const[]){ cc[0], cc[1], cc[2], cc[3], cc[4], cc[5], cc[6], cc[7], cc[8] },
               (const int[]){ C_VALUE, C_GRAY, C_GRAY, C_BLACK, col == C_GREEN ? C_GREEN : C_BLACK, col, col == C_RED ? C_RED : C_GRAY,
                              r->mce ? C_RED : C_BLACK, C_TEAL });
    }
    so_par(o);
    if (st->table[0]) {
        so_t(o, C_LABEL, "For your BIOS  ");
        so_m(o, C_VALUE, st->table);
        so_par(o);
        so_t(o, C_GRAY, "Each value passed its tests with a margin: after a failure SRS went back 2 counts (never above the core's BIOS "
                        "value) and tested that value again with the Standard set, then all found values together.");
        so_par(o);
    }
    if (st->errors_checked) {
        so_f(o, st->shared_mce ? C_ORANGE : C_GRAY, "Errors not tied to a core (shared parts such as the L3 cache or the memory controller): %d",
             st->shared_mce);
        so_par(o);
        if (st->other_mce) { so_f(o, C_ORANGE, "Errors on cores not in this search: %d", st->other_mce); so_par(o); }
    } else {
        so_f(o, C_ORANGE, "Machine-check %s", st->errors_why[0] ? st->errors_why : "errors not checked");
        so_par(o);
    }
    if (st->back_why[0]) { so_t(o, st->returned ? C_ORANGE : C_RED, st->back_why); so_par(o); }
    caveat = !st->errors_checked || st->log_lost || st->shared_mce || st->other_mce || st->late_unjudged || st->late_skipped ||
             st->crashes_untied || st->not_confirmed || st->unconfirmed || !st->returned || st->back_why[0] || st->earlier[0] || nnot || nskip;
    so_t(o, C_LABEL, "Verdict  ");
    if (st->running && !st->began) so_t(o, C_BLACK, "not yet - beginning the session with SRS's GPU service.");
    else if (st->running) so_t(o, C_BLACK, st->phase == CSR_PH_LATE ? "not yet - waiting for errors the kernel reports late." : "not yet - the search is going.");
    else if (st->not_started) so_f(o, st->back_why[0] && !st->ask ? C_RED : C_ORANGE, "not started: %s", st->end_why);
    else if (st->safety_stop) so_f(o, C_RED, "stopped (safety): %s. Look at the cause, then start over: a safety stop is not resumed.", st->end_why);
    else if (st->stopped) so_f(o, C_ORANGE, "stopped%s%s. Resume goes on with the step that was cut short.", st->end_why[0] ? ": " : "", st->end_why);
    else if (st->not_confirmed)
        so_t(o, C_ORANGE, "not confirmed: the PC went down twice while every core had its new value; raise the values or test them with the "
                          "Core Cycler.");
    else if (nbad) so_f(o, C_RED, "%d core%s unstable at your BIOS value - raise %s.", nbad, nbad == 1 ? " is" : "s are", nbad == 1 ? "it" : "them");
    else if (!nfound) so_t(o, C_BLACK, "no core has a found value.");
    else so_t(o, caveat ? C_ORANGE : C_GREEN, "every searched core has a found value.");
    if (!st->running && !st->not_started) {
        if (!st->errors_checked) so_t(o, C_GRAY, " Machine-check errors were not checked, so the result is less certain.");
        if (st->log_lost) so_t(o, C_ORANGE, " Some kernel log lines were lost - errors may have been missed.");
        if (st->shared_mce || st->other_mce || st->late_unjudged) so_t(o, C_ORANGE, " Some machine-check errors could not be tied to a searched core's test.");
        if (st->late_skipped && !st->stopped) so_t(o, C_GRAY, " The wait for late errors was cut short.");
        if (st->crashes_untied) so_t(o, C_ORANGE, " The PC went down during the search while no core was under test.");
        if (st->unconfirmed) so_t(o, C_ORANGE, " Core 0 reads CO 0, which SRS cannot tell apart from an unanswered read on this PC.");
        if (!st->returned) so_t(o, C_RED, " The start values are not confirmed back.");
        if (nskip) so_f(o, C_GRAY, " %d core%s not searched.", nskip, nskip == 1 ? " was" : "s were");
    }
    so_par(o);
}

/* the colour of the verdict's sentence: cor_render into a sink that keeps the colour of the first piece after "Verdict  " */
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
int cor_verdict_color(const cor_status *st)
{
    vc_ctx v = { 0, C_BLACK };
    srs_out o;
    memset(&o, 0, sizeof o);
    o.text = vc_text;
    o.tab = vc_none;
    o.par = vc_none;
    o.tabs = vc_tabs;
    o.ctx = &v;
    cor_render(&o, st, NULL);
    return v.color;
}

int cor_save_summary(const cor_status *st, const cor_cfg *c, char *path, size_t n)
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
    strftime(name, sizeof name, "co-search-%Y%m%d-%H%M%S.txt", &tm);
    snprintf(path, n, "%s/%s", d, name);
    if (!(f = fopen(path, "w"))) return -1;
    so_text_init(&o, f);
    cor_render(&o, st, c);
    if (o.col) fputc('\n', f);
    return fclose(f) ? -1 : 0;
}
