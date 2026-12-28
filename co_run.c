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
#include "tjson.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOCK_NAME "co-search.lock"
#define REC_NAME "co-search-run.json"
#define REC_ASIDE "co-search-run.cleared.json"   /* (Task 11) Start over keeps the last record here */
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
struct rec_s;   /* (Task 11) a search record as read back (below) */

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
    int crash_core, crash_value;   /* (Task 11) SRS_TEST_CO_CRASH: the controller _exit(77)s at that step (crash_phase[0] = 0: none) */
    char crash_phase[16];
    /* ---- (Task 11) Resume ---- */
    int resuming;               /* this run is a Resume of the record in rs (read under the run lock by cor_resume; the controller frees it) */
    struct rec_s *rs;
    int rs_strict;              /* the start values must read exactly the record's (same boot): a difference refuses, never co_changed */
    int resume_ignore;          /* cor_resume_ignore_smu_tool: the user's Continue for the next cor_resume only ... */
    char resume_answered[96];   /* ... for exactly these programs */
    char resume_ask[96];        /* the programs the last Resume refusal about an SMU program named */
    int ab_core, ab_value, ab_n;   /* the step SRS itself went down on (same boot), and how often: a second time charges it (3.2 (c)) */
    char end_code[48];          /* the service's code of the refusal that stopped the search (smu-tool-new: Resume asks) */
    int crashes_late;           /* untied crashes with every core at its new value (final run, late wait, the end after it): 2 = not confirmed */
    int latch_resume_current;   /* (review I-3) the last Resume ended not started with the "not reset" / damaged-record question */
    struct consent_s {          /* (fix round 2) that question: the record it was about and what the service named */
        int have, damaged, n, core[CT_MAX_CORES], co[CT_MAX_CORES];
        char svc_id[17], boot_id[64], btime[32];
    } q_latch, q_start, consent;   /* q_latch: the question a Resume asked; q_start: the one a Start asked (fix round 3); consent: the
                                      user's Continue on one of them, for this run's begin only. latch_*, q_* and resume_accept: g_mu */
    int resume_accept;          /* cor_resume_accept_current: the user's Continue on that question, for the next cor_resume only */
    char hold_begin[300];       /* SRS_TEST_CO_HOLD_BEGIN: a Resume waits before its begin until FILE.go exists (FILE.ready says it waits) */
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

/* (Task 11) a search record as read back (rec_load below) */
typedef struct rec_s {
    int kind, own;                  /* COR_REC_*; own = LIVE in this process */
    char state[16], boot_id[64], btime[32], svc_id[17], end_kind[16], end_code[48];
    cor_cfg cfg;
    int nstart, start_core[CT_MAX_CORES], start_v[CT_MAX_CORES];
    char inflight[400];             /* the in-flight object's own text (cor_charge_of) */
    char if_phase[16];
    int if_core, if_value, if_prev;
    csr_state cs;
    char tools[160], end_why[400], co_changed[300], errors_why[160], back_why[400];
    int crashes_untied, not_confirmed, shared_mce, other_mce, late_unjudged, errors_checked, log_lost, late_skipped, unconfirmed, returned, aborts;
    int ab_core, ab_value, ab_n, crashes_late;
    int nrows, row_core[CT_MAX_CORES], row_mce[CT_MAX_CORES], row_top[CT_MAX_CORES], row_temp[CT_MAX_CORES];
} rec_t;

/* ======================================================================
 * the search record: ~/.local/state/srs/co-search-run.json (Task 11 reads it and adds the crash rules)
 * ====================================================================== */
/* this PC's machine-id (/etc/machine-id, else /var/lib/dbus/machine-id; with SRS_TESTING=1 and a made-up root, ROOT/etc/machine-id
   only): the record names it, so a home folder copied from another PC is never read as this PC's crash. "" = not readable */
static void machine_id(char *b, size_t n)
{
    const char *r = co_root();
    char p[300];
    FILE *f;
    size_t i, o = 0;
    b[0] = 0;
    if (r[0]) snprintf(p, sizeof p, "%s/etc/machine-id", r);
    else snprintf(p, sizeof p, "/etc/machine-id");
    if (!(f = fopen(p, "r")) && !r[0]) f = fopen("/var/lib/dbus/machine-id", "r");
    if (!f) return;
    if (!fgets(p, sizeof p, f)) p[0] = 0;
    fclose(f);
    for (i = 0; p[i] && o + 1 < n && o < 64; i++) if (isxdigit((unsigned char)p[i])) b[o++] = p[i];   /* hex only */
    b[o] = 0;
}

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
    fprintf(f, ",\"pid\":%d,\"uid\":%u,\"machine_id\":", (int)getpid(), (unsigned)getuid());
    {
        char mid[80];
        machine_id(mid, sizeof mid);
        j_str(f, mid);
    }
    fprintf(f, ",\"boot_id\":");
    j_str(f, uuid);
    fprintf(f, ",\"btime\":");
    j_str(f, bt);
    fprintf(f, ",\"svc_id\":");
    j_str(f, !g.nsess && g.rs ? g.rs->svc_id : g_sess ? g_sess->pub : "");   /* (a Resume that never began: the record's own) */
    fprintf(f, ",\"cfg\":{\"loads\":%u,\"threads\":%d,\"ncores\":%d,\"cores\":[", g.cfg.loads, g.cfg.threads, g.cfg.ncores);
    for (i = 0; i < g.cfg.ncores && i < CT_MAX_CORES; i++) fprintf(f, "%s%d", i ? "," : "", g.cfg.cores[i]);
    fprintf(f, "],\"co_floor\":%d},\"start\":[", g.cfg.co_floor);
    if (!g.nsess && g.rs) for (i = 0; i < g.rs->nstart; i++) fprintf(f, "%s[%d,%d]", i ? "," : "", g.rs->start_core[i], g.rs->start_v[i]);
    else for (i = 0; i < g.nsess; i++) fprintf(f, "%s[%d,%d]", i ? "," : "", g_sess->core[i], g_sess->start[i]);
    fprintf(f, "],\"inflight\":{\"phase\":");
    j_str(f, g.inf.phase ? g.inf.phase : "idle");
    fprintf(f, ",\"core\":%d,\"value\":%d,\"prev\":%d,\"set\":%d},\"csr\":%s", g.inf.core, g.inf.value, g.inf.prev, g.inf.set, cj);
    free(cj);
    fprintf(f, ",\"tools\":");
    j_str(f, snap.tools);
    fprintf(f, ",\"end_why\":");
    j_str(f, g.end_why);
    fprintf(f, ",\"end_kind\":");
    j_str(f, g.end_kind == COR_REC_SAFETY ? "safety" : g.end_kind == COR_REC_STOPPED ? "stopped" : g.end_kind == COR_REC_DONE ? "done" : "");
    fprintf(f, ",\"end_code\":");
    j_str(f, g.end_code);
    fprintf(f, ",\"returned\":%d,\"back_why\":", snap.returned);
    j_str(f, snap.back_why);
    fprintf(f, ",\"aborts\":%d,\"abort\":{\"core\":%d,\"value\":%d,\"n\":%d},\"crashes_late\":%d", snap.aborts, g.ab_core, g.ab_value, g.ab_n,
            g.crashes_late);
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

/* (Task 11) the test hook SRS_TEST_CO_CRASH="CORE:VALUE[:PHASE]" (SRS_TESTING=1 only): the process ends at once (_exit(77), a stand-in
   for the PC going down) when CORE reaches VALUE in PHASE, after that step's record: applying / returning (before the request),
   testing (the default; before the CO read), late_wait (any CORE:VALUE). "writing" is crash_writing below */
static void crash_at(const char *phase, int core, int value)
{
    if (!g.crash_phase[0] || strcmp(g.crash_phase, phase)) return;
    if (strcmp(phase, "late_wait") && (core != g.crash_core || value != g.crash_value)) return;
    _exit(77);
}
static void *crash_later(void *arg) { (void)arg; nap(0.3); _exit(77); return NULL; }
/* "writing": 0.3 s after the request went out, while the service is in the middle of the set (with the made-up SMU's
   smu-set-pause-ms fault the service has written its record "writing" and holds the set) */
static void crash_writing(int core, int value)
{
    pthread_t t;
    if (strcmp(g.crash_phase, "writing") || core != g.crash_core || value != g.crash_value) return;
    g.crash_phase[0] = 0;
    if (!pthread_create(&t, NULL, crash_later, NULL)) pthread_detach(t);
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
 * (Task 11) reading the record back: fail-closed. Only a missing file is "no record"; anything else that is not exactly a record of
 * this format, this user and this PC, with decisions csr_from_json accepts and an in-flight step naming one of its cores, is refused
 * with a why - never read as a crash of a core
 * ====================================================================== */

static int in_co(int v) { return v >= CS_CO_MIN && v <= CS_CO_MAX; }
static void rows_fill(const csr_state *cs, const rec_t *r, cor_status *o);   /* (below) */

/* an integer value at v (no fraction, no exponent, at most 9 digits), followed by , } or ]; 0 = anything else (null too) */
static int jint_at(const char *v, int *out)
{
    const char *p;
    long x = 0;
    int neg = 0, d = 0;
    if (!v) return 0;
    p = tj_ws(v);
    if (*p == '-') { neg = 1; p++; }
    for (; *p >= '0' && *p <= '9'; p++) { if (++d > 9) return 0; x = x * 10 + (*p - '0'); }
    if (!d) return 0;
    p = tj_ws(p);
    if (*p != ',' && *p != '}' && *p != ']') return 0;
    *out = (int)(neg ? -x : x);
    return 1;
}
static int jint(const char *obj, const char *key, int *out) { return jint_at(tj_key(obj, key), out); }
/* an optional counter: missing = 0; present but not a whole number >= 0: -1 */
static int jcount(const char *obj, const char *key, int *out)
{
    const char *v = tj_key(obj, key);
    *out = 0;
    if (!v) return 0;
    return jint_at(v, out) && *out >= 0 ? 0 : -1;
}
static int is_obj_at(const char *v) { const char *e; return v && *tj_ws(v) == '{' && (e = tj_skip(v, 0)) != NULL; }
/* the text of the value at v into b (n bytes); 0 = it does not fit or is broken */
static int value_text(const char *v, char *b, size_t n)
{
    const char *p = v ? tj_ws(v) : NULL, *e = p ? tj_skip(p, 0) : NULL;
    if (!e || (size_t)(e - p) >= n) return 0;
    memcpy(b, p, (size_t)(e - p));
    b[e - p] = 0;
    return 1;
}
static int idx_in(const csr_state *s, int core)
{
    int i;
    for (i = 0; s && i < s->n; i++) if (s->c[i].core == core) return i;
    return -1;
}

static int rec_parse(rec_t *r, const char *buf, char *why, size_t wn)
{
    const char *e, *v, *x;
    char mid[80], rmid[80], *cj;
    int i, k, uid, mark;
#define BAD(...) do { snprintf(why, wn, __VA_ARGS__); return -1; } while (0)
    if (*tj_ws(buf) != '{' || !(e = tj_skip(buf, 0)) || *tj_ws(e)) BAD("its JSON is damaged (cut short or edited)");
    if (!jint(buf, "srs_co_search", &mark) || mark != 1) BAD("it is not a CO search record of this SRS");
    if (!tj_text(tj_key(buf, "state"), r->state, sizeof r->state) ||
        (strcmp(r->state, "running") && strcmp(r->state, "done") && strcmp(r->state, "stopped") && strcmp(r->state, "safety")))
        BAD("its state is not one SRS writes");
    if (!jint(buf, "uid", &uid) || uid < 0 || (unsigned)uid != (unsigned)getuid()) BAD("it was written by another user");
    machine_id(mid, sizeof mid);
    if (!tj_text(tj_key(buf, "machine_id"), rmid, sizeof rmid) || strcmp(rmid, mid)) BAD("it was written on another PC (machine-id)");
    if (!tj_text(tj_key(buf, "boot_id"), r->boot_id, sizeof r->boot_id) || !tj_text(tj_key(buf, "btime"), r->btime, sizeof r->btime))
        BAD("it does not say which boot wrote it");
    if (!tj_text(tj_key(buf, "svc_id"), r->svc_id, sizeof r->svc_id)) BAD("it does not name its session");
    /* the settings */
    v = tj_key(buf, "cfg");
    if (!is_obj_at(v)) BAD("its settings are missing");
    memset(&r->cfg, 0, sizeof r->cfg);
    if (!jint(v, "loads", &k) || k < 0) BAD("its loads are not readable");
    r->cfg.loads = (unsigned)k;
    if (!jint(v, "threads", &r->cfg.threads) || r->cfg.threads != CC_T_ONE) BAD("its thread setting is not one a CO search uses");
    if (!jint(v, "ncores", &r->cfg.ncores) || r->cfg.ncores < 0 || r->cfg.ncores > CT_MAX_CORES) BAD("its core list is not readable");
    x = tj_key(v, "cores");
    for (i = 0; i < r->cfg.ncores; i++) {
        int j;
        if (!jint_at(tj_at(x, i), &r->cfg.cores[i]) || r->cfg.cores[i] < 0 || r->cfg.cores[i] >= CT_MAX_CORES) BAD("its core list is not readable");
        for (j = 0; j < i; j++) if (r->cfg.cores[j] == r->cfg.cores[i]) BAD("its core list names a core twice");
    }
    if (!jint(v, "co_floor", &r->cfg.co_floor) || (r->cfg.co_floor && (r->cfg.co_floor < CS_CO_MIN || r->cfg.co_floor > -1)))
        BAD("its lowest CO is not readable");
    /* the start values */
    v = tj_key(buf, "start");
    if (!v || *tj_ws(v) != '[') BAD("its start values are missing");
    for (r->nstart = 0; (x = tj_at(v, r->nstart)); r->nstart++) {
        if (r->nstart >= CT_MAX_CORES || !jint_at(tj_at(x, 0), &r->start_core[r->nstart]) || !jint_at(tj_at(x, 1), &r->start_v[r->nstart]) ||
            r->start_core[r->nstart] < 0 || r->start_core[r->nstart] >= CT_MAX_CORES || !in_co(r->start_v[r->nstart]))
            BAD("its start values are not readable");
    }
    /* the decisions */
    v = tj_key(buf, "csr");
    if (!v || !(e = tj_skip(tj_ws(v), 0)) || !(cj = strndup(tj_ws(v), (size_t)(e - tj_ws(v))))) BAD("its search state is missing");
    k = csr_from_json(cj, &r->cs, why, wn);
    free(cj);
    if (k) return -1;   /* (csr_from_json's own words: "the CO search record is damaged (...)") */
    /* the step in flight */
    v = tj_key(buf, "inflight");
    if (!is_obj_at(v) || !value_text(v, r->inflight, sizeof r->inflight)) BAD("its step in flight is missing");
    if (!tj_text(tj_key(v, "phase"), r->if_phase, sizeof r->if_phase) || !jint(v, "core", &r->if_core) || !jint(v, "value", &r->if_value) ||
        !jint(v, "prev", &r->if_prev))
        BAD("its step in flight is not readable");
    if (!strcmp(r->if_phase, "applying") || !strcmp(r->if_phase, "returning") || !strcmp(r->if_phase, "testing") ||
        (!strcmp(r->if_phase, "idle") && r->if_core >= 0)) {
        if (idx_in(&r->cs, r->if_core) < 0) BAD("its step in flight names Core %d, which is not one of the search's cores", r->if_core);
        if (!in_co(r->if_value) || !in_co(r->if_prev)) BAD("its step in flight names a CO SRS never writes");
    } else if (strcmp(r->if_phase, "idle") && strcmp(r->if_phase, "late_wait") && strcmp(r->if_phase, "ending"))
        BAD("its step in flight (\"%s\") is not one SRS writes", r->if_phase);
    /* the rest: words and counters */
    tj_text(tj_key(buf, "tools"), r->tools, sizeof r->tools);
    tj_text(tj_key(buf, "end_why"), r->end_why, sizeof r->end_why);
    tj_text(tj_key(buf, "end_kind"), r->end_kind, sizeof r->end_kind);
    tj_text(tj_key(buf, "end_code"), r->end_code, sizeof r->end_code);
    tj_text(tj_key(buf, "co_changed"), r->co_changed, sizeof r->co_changed);
    tj_text(tj_key(buf, "errors_why"), r->errors_why, sizeof r->errors_why);
    tj_text(tj_key(buf, "back_why"), r->back_why, sizeof r->back_why);
    if (jcount(buf, "crashes_untied", &r->crashes_untied) || jcount(buf, "not_confirmed", &r->not_confirmed) ||
        jcount(buf, "shared_mce", &r->shared_mce) || jcount(buf, "other_mce", &r->other_mce) || jcount(buf, "late_unjudged", &r->late_unjudged) ||
        jcount(buf, "errors_checked", &r->errors_checked) || jcount(buf, "log_lost", &r->log_lost) ||
        jcount(buf, "late_skipped", &r->late_skipped) || jcount(buf, "unconfirmed", &r->unconfirmed) || jcount(buf, "returned", &r->returned) ||
        jcount(buf, "aborts", &r->aborts) || jcount(buf, "crashes_late", &r->crashes_late))
        BAD("a counter in it is not readable");
    r->ab_core = -1;
    r->ab_value = CS_CO_NONE;
    if ((v = tj_key(buf, "abort")) && (!jint(v, "core", &r->ab_core) || !jint(v, "value", &r->ab_value) || jcount(v, "n", &r->ab_n)))
        BAD("its abort count is not readable");
    v = tj_key(buf, "rows");
    for (r->nrows = 0; v && r->nrows < CT_MAX_CORES && (x = tj_at(v, r->nrows)); r->nrows++) {
        i = r->nrows;
        if (!jint(x, "core", &r->row_core[i])) BAD("its rows are not readable");
        if (jcount(x, "mce", &r->row_mce[i]) || jcount(x, "top_mhz", &r->row_top[i])) BAD("its rows are not readable");
        if (!jint(x, "max_temp_c", &r->row_temp[i])) r->row_temp[i] = -1;
    }
#undef BAD
    return 0;
}

/* the record on the disk. 1 = read (r->kind), 0 = there is none, -1 = there is one that cannot be used (why). run_locked = the caller
   holds the run lock (cor_resume); otherwise it is read under a shared hold of the lock (a run holding it = LIVE) */
static int rec_load(rec_t *r, int run_locked, char *why, size_t wn)
{
    char path[600], *buf = NULL;
    struct stat sb;
    int fd, sfd = -1, live = 0, own = 0, rc = -1;
    size_t got = 0;
    memset(r, 0, sizeof *r);
    if (wn) why[0] = 0;
    if (!run_locked) {
        own = cor_active();
        if (own) live = 1;
        else sfd = rr_lock_share(LOCK_NAME, &live);
    }
    fd = open(rr_state_path(path, sizeof path, REC_NAME, 0), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        int e = errno;
        if (e == ENOENT) rc = 0;
        else if (e == ELOOP) snprintf(why, wn, "it is a symbolic link, which SRS never follows");
        else snprintf(why, wn, "it cannot be opened (%s)", strerror(e));
        goto out;
    }
    if (fstat(fd, &sb) || !S_ISREG(sb.st_mode)) { snprintf(why, wn, "it is not a plain file"); goto out; }
    if (sb.st_uid != getuid()) { snprintf(why, wn, "the file belongs to another user"); goto out; }
    if (sb.st_mode & 022) { snprintf(why, wn, "other users could change it (mode %03o)", (unsigned)(sb.st_mode & 0777)); goto out; }
    if (sb.st_size <= 0 || sb.st_size > (1 << 20)) { snprintf(why, wn, "it is empty or too large"); goto out; }
    if (!(buf = malloc((size_t)sb.st_size + 1))) { snprintf(why, wn, "SRS ran out of memory"); goto out; }
    while (got < (size_t)sb.st_size) {
        ssize_t n = read(fd, buf + got, (size_t)sb.st_size - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += (size_t)n;
    }
    if (got != (size_t)sb.st_size) { snprintf(why, wn, "it could not be read whole"); goto out; }
    buf[got] = 0;
    if (memchr(buf, 0, got)) { snprintf(why, wn, "its JSON is damaged (cut short or edited)"); goto out; }
    if (rec_parse(r, buf, why, wn)) goto out;
    if (!strcmp(r->state, "done")) r->kind = COR_REC_DONE;
    else if (!strcmp(r->state, "stopped")) r->kind = COR_REC_STOPPED;
    else if (!strcmp(r->state, "safety")) r->kind = COR_REC_SAFETY;
    else if (live) r->kind = COR_REC_LIVE;   /* its owner is alive: another window (or this one), never a crash */
    else if (!strcmp(r->if_phase, "ending") && !strcmp(r->end_kind, "safety")) r->kind = COR_REC_SAFETY;   /* the end of a safety stop */
    else switch (rr_boot_kind(r->boot_id, r->btime)) {
        case RR_SAME: r->kind = COR_REC_ABORTED; break;
        case RR_OTHER: r->kind = COR_REC_CRASH; break;
        default: r->kind = COR_REC_UNSURE; break;
        }
    r->own = r->kind == COR_REC_LIVE && own;
    rc = 1;
out:
    if (fd >= 0) close(fd);
    if (sfd >= 0) { flock(sfd, LOCK_UN); close(sfd); }
    free(buf);
    if (rc < 0 && !why[0]) snprintf(why, wn, "it cannot be read");
    return rc;
}

/* ======================================================================
 * (Task 11) the charge (pure) and the earlier-boot words
 * ====================================================================== */
static cor_earlier_fn g_earlier_fn;   /* chain D's words (IR-7); set once from the caller's thread */

/* A's sentence a, then the hook's words: the ONE place an earlier-boot sentence gets D's words */
static void earlier_words(const char *earlier_json, const char *a, char *b, size_t n)
{
    char w[300] = "";
    cor_earlier_fn fn = __atomic_load_n(&g_earlier_fn, __ATOMIC_ACQUIRE);
    if (!n) return;
    snprintf(b, n, "%s", a);
    if (fn && earlier_json) { fn(earlier_json, w, sizeof w); w[sizeof w - 1] = 0; }
    if (w[0]) snprintf(b + strlen(b), n - strlen(b), " When the PC went down: %s.", w);
    if (earlier_json && tj_true(tj_key(earlier_json, "srs_raw_cut")))   /* never a silent drop of D's words */
        snprintf(b + strlen(b), n - strlen(b), " (The service's record of that boot was too long for SRS to read whole: some words about it may be "
                 "missing.)");
}

void cor_earlier_hook(cor_earlier_fn fn) { __atomic_store_n(&g_earlier_fn, fn, __ATOMIC_RELEASE); }

void cor_earlier_text(const char *earlier_json, char *b, size_t n)
{
    char a[300], ph[16] = "";
    int core, co;
    if (earlier_json && jint(earlier_json, "core", &core) && jint(earlier_json, "co", &co)) {
        tj_text(tj_key(earlier_json, "phase"), ph, sizeof ph);
        snprintf(a, sizeof a, "The PC went down before SRS put the start values back (the service's record: core %d at CO %d, %s).", core, co,
                 ph[0] ? ph : "phase not given");
    } else snprintf(a, sizeof a, "The PC went down before SRS put the start values back (the service's record names no write).");
    earlier_words(earlier_json, a, b, n);
}

const char *cor_earlier_for(const char *svc_earlier_json, const char *svc_id)
{
    char id[40];
    if (!svc_earlier_json || !svc_id || !svc_id[0] || !tj_text(tj_key(svc_earlier_json, "id"), id, sizeof id)) return NULL;
    return strcmp(id, svc_id) ? NULL : svc_earlier_json;
}

void cor_charge_of(const csr_state *s, const char *inflight_json, const char *svc_earlier_json, cor_charge *out)
{
    char ph[16] = "", sph[16] = "";
    const char *e;
    int core = -1, v = CS_CO_NONE, prev = CS_CO_NONE, idx, final, scs, sco, sure;
    memset(out, 0, sizeof *out);   /* (counted = 0) */
    out->core_idx = -1;
    out->value = CS_CO_NONE;
    out->kind = COR_CH_BAD;
#define BADW(...) do { snprintf(out->text, sizeof out->text, __VA_ARGS__); return; } while (0)
    if (!s || s->n < 1 || s->n > CT_MAX_CORES) BADW("The search's own state cannot be read: Resume is refused; Start over.");
    if (!inflight_json || *tj_ws(inflight_json) != '{' || !(e = tj_skip(tj_ws(inflight_json), 0)) || *tj_ws(e) ||
        !tj_text(tj_key(inflight_json, "phase"), ph, sizeof ph))
        BADW("The step in flight in the search record cannot be read: Resume is refused; Start over.");
    if (!strcmp(ph, "ending") || !strcmp(ph, "late_wait") || (!strcmp(ph, "idle") && jint(inflight_json, "core", &core) && core < 0)) {
        int late = s->phase == CSR_PH_FINAL || s->phase == CSR_PH_LATE || s->phase == CSR_PH_DONE;
        out->kind = COR_CH_UNTIED;
        snprintf(out->text, sizeof out->text, "The search stopped: the PC went down while no core was under test (%s), so it is not tied to a core "
                 "and the result can never be green. %s", !strcmp(ph, "late_wait") ? "every core had its new value" :
                 !strcmp(ph, "ending") ? "the start values were being put back" : "between steps",
                 late ? "Resume repeats the final run; a second time ends the search \"not confirmed\"." : "Resume goes on with the step that was cut short.");
        return;
    }
    if (strcmp(ph, "applying") && strcmp(ph, "returning") && strcmp(ph, "testing") && strcmp(ph, "idle"))
        BADW("The step in flight in the search record (\"%s\") is not one SRS writes: Resume is refused; Start over.", ph);
    if (!jint(inflight_json, "core", &core) || (idx = idx_in(s, core)) < 0)
        BADW("The step in flight names a core that is not one of the search's: Resume is refused; Start over.");
    if (!jint(inflight_json, "value", &v) || !in_co(v) ||
        ((!strcmp(ph, "applying") || !strcmp(ph, "returning")) && (!jint(inflight_json, "prev", &prev) || !in_co(prev))))
        BADW("The step in flight names a CO SRS never writes: Resume is refused; Start over.");
#undef BADW
    out->core_idx = idx;
    final = s->phase == CSR_PH_FINAL || s->phase == CSR_PH_LATE || s->phase == CSR_PH_DONE;
    if (final && (!strcmp(ph, "applying") || !strcmp(ph, "returning"))) {
        /* (review I-1) the final run writes every FOUND core in turn while the others may already hold their new values: the core being
           written is not the one to blame. Not tied to a core (counts toward "not confirmed"; Resume repeats the final run) */
        out->kind = COR_CH_UNTIED;
        out->core_idx = -1;
        out->value = CS_CO_NONE;
        snprintf(out->text, sizeof out->text, "The search stopped: the PC went down while the final run's values were being written (core %d, %d over "
                 "%d), so it is not tied to a core and the result can never be green. Resume repeats the final run; a second time ends the search "
                 "\"not confirmed\".", core, v, prev);
        return;
    }
    if (!strcmp(ph, "returning")) {
        out->kind = COR_CH_LATE;
        out->value = prev;
        snprintf(out->text, sizeof out->text, "The search stopped: the PC went down while core %d was going back from %d to its start value %d. Its last "
                 "tested value is backed off 2, never above its BIOS value (a value that already failed stays failed).", core, prev, v);
        return;
    }
    out->kind = COR_CH_CORE;
    if (strcmp(ph, "applying")) {   /* testing, or idle after a verdict with the value still on the core */
        out->value = v;
        if (final) snprintf(out->text, sizeof out->text, "The search stopped: core %d at CO %d crashed the PC in the final run. Its value is raised "
                            "by 2, never above its BIOS value.", core, v);
        else snprintf(out->text, sizeof out->text, "The search stopped: core %d at CO %d crashed the PC. Core %d is marked failed at %d.", core, v, core, v);
        if (!strcmp(ph, "idle")) {   /* (fix round 2) after its verdict, between steps: also not tied to a value under test - never green */
            out->counted = 1;
            snprintf(out->text + strlen(out->text), sizeof out->text - strlen(out->text), " (Between steps: the result can never be green.)");
        }
    } else {
        /* applying v over prev: what reached the core? Only the service's record for this session can say */
        sure = 0;
        if (svc_earlier_json && is_obj_at(svc_earlier_json) && tj_text(tj_key(svc_earlier_json, "phase"), sph, sizeof sph)) {
            if (jint(svc_earlier_json, "core", &scs) && jint(svc_earlier_json, "co", &sco) && scs == core && sco == v)
                sure = !strcmp(sph, "applied") ? 1 : 0;   /* that very write: applied = on the core; writing (or else) = maybe */
            else sure = -1;                              /* its last write is another core or value, or none: this one never reached it */
        }
        if (sure > 0) out->value = v;
        else if (sure < 0) out->value = prev;   /* (in the per-core part only the core under test differs from its BIOS value: prev was on it) */
        else out->value = v > prev ? v : prev;   /* F9: the less negative of the two */
        if (sure > 0) snprintf(out->text, sizeof out->text, "The search stopped: core %d at CO %d crashed the PC. ", core, v);
        else if (sure < 0)
            snprintf(out->text, sizeof out->text, "The search stopped: core %d at CO %d crashed the PC (the write of %d had not reached it). ", core, prev, v);
        else
            snprintf(out->text, sizeof out->text, "The search stopped: core %d crashed the PC while %d was being applied over %d; SRS counts it against %d, "
                     "the less negative of the two. ", core, v, prev, out->value);
        snprintf(out->text + strlen(out->text), sizeof out->text - strlen(out->text), "Core %d is marked failed at %d.", core, out->value);
        if (sure < 0) {   /* (fix round 2, I-1 per-core part) its previous value was on it, but no value under test: also never green */
            out->counted = 1;
            snprintf(out->text + strlen(out->text), sizeof out->text - strlen(out->text), " (The new value had not reached it: the result can never be green.)");
        }
    }
    /* (review I-2) a charge at or above the core's BIOS value (after its BIOS check): every core held its BIOS value as far as SRS can tell, so
       nothing the search changed is to blame. The core stays at its BIOS value (FOUND), and the crash counts as not tied to a core value */
    if (out->value >= s->c[idx].bios) out->counted = 1;   /* (I-2) at or above its BIOS value, in any phase: counted, never green */
    if (!final && out->value >= s->c[idx].bios && s->c[idx].state != CSR_WAIT && s->c[idx].state != CSR_BIOS_CHECK)
        snprintf(out->text, sizeof out->text, "The search stopped: the PC went down with core %d at its BIOS value (CO %d)%s. Core %d stays at its BIOS "
                 "value; a crash that cannot be tied to a core value the search changed means the result can never be green.", core, s->c[idx].bios,
                 strcmp(ph, "applying") ? "" : " - the next value had not been confirmed on it", core);
}

int cor_charge_apply(csr_state *s, const cor_charge *ch)
{
    csr_core *c;
    char before[sizeof c->why];
    int st, fd;
    if (!s || !ch || s->n < 1 || s->n > CT_MAX_CORES) return -1;
    if (ch->kind == COR_CH_UNTIED) return 1;
    if ((ch->kind != COR_CH_CORE && ch->kind != COR_CH_LATE) || ch->core_idx < 0 || ch->core_idx >= s->n) return -1;
    c = &s->c[ch->core_idx];
    if (ch->kind == COR_CH_CORE) { csr_crash(s, ch->core_idx, ch->value, NULL); return 0; }
    /* LATE: the core was going back to its start value. A FOUND core leaving a value deeper than its found value: that value already
       failed and was charged by its verdict (its last tested value + 2, capped, is where it is): no change */
    if (c->state == CSR_FOUND && ch->value != CS_CO_NONE && ch->value < c->found) return 0;
    st = c->state;
    fd = c->found;
    memcpy(before, c->why, sizeof before);
    csr_late_error(s, ch->core_idx);
    if (c->state != st || c->found != fd || memcmp(before, c->why, sizeof before))
        snprintf(c->why, sizeof c->why, "crashed the PC while going back to its start value");
    return 0;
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
    else if (g_sess->unconfirmed && g.wrote_core0) {
        /* owner ruling 2026-12-07: core-0-at-0 = not confirmed back. The service says "returned" with its V3 note; a read of 0 on core 0 cannot be told
           from no answer, so the client never calls it confirmed: exit 3, red, and the record carries returned 0 for every window of this boot */
        returned = 0;
        snprintf(back, bn, "%s", CTU_CORE0_WORDS);
    } else if (g_sess->unsaved)
        snprintf(back, bn, "the start values are back, but the service could not save its state (%s)", g_sess->saved_why);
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
    crash_at(phase, core, v);   /* (test hook) */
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
    crash_writing(core, v);   /* (test hook) */
    pthread_mutex_lock(&s_mu);
    rc = ctune_set(g_sess, core, v, 0, &rb);   /* ignore_smu_tool 0: a program that started since the begin stops the search */
    snprintf(code, sizeof code, "%s", g_sess->code);
    snprintf(msg, sizeof msg, "%s", g_sess->msg[0] ? g_sess->msg : g_sess->code);
    if (rc == CTUNE_OK && core == 0 && g_sess->unconfirmed) {   /* M-1: only when this search wrote core 0 itself */
        pthread_mutex_lock(&g_mu);
        g.st.unconfirmed = 1;
        pthread_mutex_unlock(&g_mu);
    }
    /* round 3: Core 0 counts as written when the set was SENT and moved it off its start value - also one that timed out or got no answer (the
       service may have written it) - but never a set that was refused, not sent or met no session (the service did not write it either) */
    if (core == 0 && k >= 0 && v != g_sess->start[k] && rc != CTUNE_REFUSED && rc != CTUNE_NOT_SENT && rc != CTUNE_LOST) g.wrote_core0 = 1;
    pthread_mutex_unlock(&s_mu);
    progress();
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
        if (!g.end_kind) snprintf(g.end_code, sizeof g.end_code, "%s", code);   /* (Task 11) smu-tool-new: Resume asks the user */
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
    crash_at("testing", core, a->want[i]);   /* (test hook) */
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
    if (core == g.ab_core && a->want[i] == g.ab_value) g.ab_n = 0;   /* (Task 11) that step has its verdict: an abort there is counted anew */
    g.inf.phase = "idle";
    pthread_mutex_lock(&g_mu);
    g.st.cur_core = g.st.cur_load = g.st.cur_set = -1;
    g.st.step_left_s = 0;
    pthread_mutex_unlock(&g_mu);
    rows_update(-1);
    if (rec_or_end()) return -1;
    crash_at("idle", core, a->want[i]);   /* (test hook) */
    return 0;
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
    crash_at("late_wait", -1, 0);   /* (test hook) */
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
 * (Task 11) Resume, in the controller: the service read, the checks, the charge - all before the session begins
 * ====================================================================== */
/* the service's earlier_boot as JSON: its own text when cpu_tune kept it, else A's members */
static void earlier_json_of(const ctune_svc *v, char *b, size_t n)
{
    char id[17], ph[12];
    size_t i;
    int cut;
    b[0] = 0;
    if (!v->prev) return;
    if (v->prev_raw[0] && strlen(v->prev_raw) < n) { snprintf(b, n, "%s", v->prev_raw); return; }
    cut = v->prev_raw_cut || v->prev_raw[0];   /* (fix round 2) never cut silently: too long for b is flagged as cut too */
    /* (below) A's members rebuilt; when the service's own object was too long to keep, say so (D's words may be missing) */
    for (i = 0; i < sizeof id - 1 && v->prev_id[i]; i++) id[i] = isalnum((unsigned char)v->prev_id[i]) ? v->prev_id[i] : '_';
    id[i] = 0;
    for (i = 0; i < sizeof ph - 1 && v->prev_phase[i]; i++) ph[i] = isalnum((unsigned char)v->prev_phase[i]) ? v->prev_phase[i] : '_';
    ph[i] = 0;
    if (v->prev_core >= 0) snprintf(b, n, "{\"id\":\"%s\",\"core\":%d,\"co\":%d,\"phase\":\"%s\",\"srs_raw_cut\":%s}", id, v->prev_core, v->prev_co, ph,
                                     cut ? "true" : "false");
    else snprintf(b, n, "{\"id\":\"%s\",\"core\":null,\"co\":null,\"phase\":\"%s\",\"srs_raw_cut\":%s}", id, ph, cut ? "true" : "false");
}

static void not_started_why(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void not_started_why(const char *fmt, ...)
{
    va_list ap;
    pthread_mutex_lock(&g_mu);
    g.st.not_started = 1;
    va_start(ap, fmt);
    vsnprintf(g.st.end_why, sizeof g.st.end_why, fmt, ap);
    va_end(ap);
    pthread_mutex_unlock(&g_mu);
}

#define RESTART_WORDS "restart the PC to get the BIOS values back, then Resume"

/* the same-boot safety net (ABORTED, UNSURE without an earlier boot, a Stop whose return was not confirmed): the old session's return
   confirmed by the service (waits up to 30 s while it still holds it), then every core reads the record's start value. 0 = so;
   -1 = not (not_started with RESTART_WORDS: a safety net, not a choice) */
static int back_check(const rec_t *r)
{
    static cs_read rd;   /* controller thread only */
    ctune_svc *v = calloc(1, sizeof *v);
    double t0 = now_s(), wait_s = hook_int("SRS_TEST_CO_RETURN_WAIT_MS", 100, 120000, 30000) / 1000.0;
    char cause[300] = "";
    int i;
    if (!v) { not_started_why("SRS ran out of memory"); return -1; }
    set_status("Checking that the service put the start values of the interrupted search back.");
    for (;;) {
        progress();
        if (stopping()) { free(v); not_started_why("stopped before the session began"); return -1; }
        if (ctune_status(v)) { snprintf(cause, sizeof cause, "SRS cannot read the service's status: %s", v->msg); break; }
        if (r->svc_id[0] && v->last_have && !strcmp(v->last_id, r->svc_id)) {
            if (!v->last_ok) snprintf(cause, sizeof cause, "the service could not put them back: %s", v->last_why[0] ? v->last_why : "no reason given");
            break;
        }
        if (r->svc_id[0] && v->sess_open && !strcmp(v->sess_id, r->svc_id)) {
            if (now_s() - t0 >= wait_s) { snprintf(cause, sizeof cause, "the service still holds the earlier session after %.0f s", wait_s); break; }
            nap(0.25);
            continue;
        }
        break;   /* the service no longer knows that session: the CO read decides */
    }
    free(v);
    if (!cause[0]) {
        gtune_cpu_co(&rd);
        progress();
        if (rd.state != COS_OK) snprintf(cause, sizeof cause, "the CO cannot be read (%s)", rd.why[0] ? rd.why : "no reading");
        for (i = 0; !cause[0] && i < r->nstart; i++) {
            int got;
            if (!cs_co_of(&rd, r->start_core[i], &got)) snprintf(cause, sizeof cause, "core %d's CO cannot be read", r->start_core[i]);
            else if (got != r->start_v[i])
                snprintf(cause, sizeof cause, "core %d reads CO %d, its start value was %d", r->start_core[i], got, r->start_v[i]);
        }
    }
    if (!cause[0]) return 0;
    not_started_why("the start values of the interrupted search are not confirmed back (%s): " RESTART_WORDS, cause);
    return -1;
}

/* the final run again (an untied crash): FINAL from its first FOUND core (none: the late wait) */
static void repeat_final(csr_state *s)
{
    int i;
    if (s->phase != CSR_PH_LATE && s->phase != CSR_PH_DONE && s->phase != CSR_PH_FINAL) return;
    for (i = 0; i < s->n && s->c[i].state != CSR_FOUND; i++) { }
    if (i < s->n) { s->phase = CSR_PH_FINAL; s->cur = i; s->final_round++; }
    else { s->phase = CSR_PH_LATE; s->cur = -1; }
}

/* the decisions through their own record and back: a state SRS changed by hand must still be one csr_from_json accepts. 0 = so */
static int cs_roundtrip(csr_state *s)
{
    char *j = csr_json(s), w[160];
    int rc = j ? csr_from_json(j, s, w, sizeof w) : -1;
    free(j);
    return rc;
}

/* the Resume's checks and the charge (controller, before the begin). 0 = begin; 1 = the search ends here (not confirmed, no session);
   -1 = not started (end_why) */
static int resume_prepare(void)
{
    rec_t *r = g.rs;
    ctune_svc *sv = calloc(1, sizeof *sv);
    char ej[sizeof ((ctune_svc *)0)->prev_raw + 200] = "", text[400] = "";
    const char *earlier = NULL;
    int crash_rules, abort_rules, untied = 0, noop = 0, counted = 0, late, k;
    if (!sv) { not_started_why("SRS ran out of memory"); return -1; }
    set_status("Reading the service's state for the interrupted search.");
    if (!ctune_status(sv) && sv->prev) {
        earlier_json_of(sv, ej, sizeof ej);
        earlier = cor_earlier_for(ej, r->svc_id);   /* only the service's record of THIS search's session counts */
    }
    free(sv);
    progress();
    crash_rules = r->kind == COR_REC_CRASH || (r->kind == COR_REC_UNSURE && earlier);
    abort_rules = r->kind == COR_REC_ABORTED || (r->kind == COR_REC_UNSURE && !earlier);
    /* the same boot: the start values must be back exactly (never begin over values that may be the search's own) */
    g.rs_strict = abort_rules || (r->kind == COR_REC_STOPPED && !r->returned && !earlier && rr_boot_kind(r->boot_id, r->btime) != RR_OTHER);
    if (g.rs_strict && back_check(r)) return -1;
    pthread_mutex_lock(&g_mu);
    if (r->kind == COR_REC_STOPPED && earlier) cor_earlier_text(earlier, g.st.earlier_boot, sizeof g.st.earlier_boot);
    if (r->kind == COR_REC_UNSURE) g.st.aborts++;   /* D2: SRS could not tell whether the PC restarted - never green */
    pthread_mutex_unlock(&g_mu);
    late = g.cs.phase == CSR_PH_FINAL || g.cs.phase == CSR_PH_LATE || g.cs.phase == CSR_PH_DONE;   /* every core at its new value */
    if (crash_rules) {
        cor_charge ch;
        char *before = csr_json(&g.cs), *after;
        cor_charge_of(&g.cs, r->inflight, earlier, &ch);
        counted = ch.kind == COR_CH_CORE && ch.counted;   /* (I-2 at the BIOS value; never reached; idle after a verdict): never green */
        if ((k = cor_charge_apply(&g.cs, &ch)) < 0) { free(before); not_started_why("%s", ch.text); return -1; }
        earlier_words(earlier, ch.text, text, sizeof text);
        untied = k == 1;
        after = csr_json(&g.cs);
        /* a charge that changed nothing (its value had already failed and was charged) leaves the crash otherwise unseen: never green */
        noop = !untied && (!before || !after || !strcmp(before, after));
        free(before);
        free(after);
    } else if (abort_rules) {
        int tied = !strcmp(r->if_phase, "applying") || !strcmp(r->if_phase, "returning") || !strcmp(r->if_phase, "testing") ||
                   (!strcmp(r->if_phase, "idle") && r->if_core >= 0);
        pthread_mutex_lock(&g_mu);
        if (r->kind == COR_REC_ABORTED) g.st.aborts++;
        pthread_mutex_unlock(&g_mu);
        if (tied && r->if_core == g.ab_core && r->if_value == g.ab_value && g.ab_n >= 1) {   /* a second abort on this step: charged (3.2 (c)) */
            cor_charge ch;
            cor_charge_of(&g.cs, r->inflight, NULL, &ch);
            counted = ch.kind == COR_CH_CORE && ch.counted;
            noop = ch.kind == COR_CH_UNTIED;   /* (counted, never green; an abort of SRS is not a crash of the PC: not toward "not confirmed") */
            if (cor_charge_apply(&g.cs, &ch) < 0) { not_started_why("%s", ch.text); return -1; }
            snprintf(text, sizeof text, "SRS stopped twice on the same step (core %d at CO %d), so SRS treats it as a crash: %s", r->if_core, r->if_value, ch.text);
            g.ab_n = 0;
        } else if (tied) {
            g.ab_n = r->if_core == g.ab_core && r->if_value == g.ab_value ? g.ab_n + 1 : 1;
            g.ab_core = r->if_core;
            g.ab_value = r->if_value;
            snprintf(text, sizeof text, "SRS ended while core %d was at CO %d, without Stop being pressed (%s): that step is tested again.", r->if_core,
                     r->if_value, r->kind == COR_REC_UNSURE ? "SRS cannot tell whether the PC restarted" : "the PC did not restart");
        }
    }
    pthread_mutex_lock(&g_mu);
    if (text[0]) snprintf(g.st.crash_text, sizeof g.st.crash_text, "%s", text);
    if (untied || noop || counted) g.st.crashes_untied++;   /* never green (3.2 S1): no core, a value already failed, or at its BIOS value */
    if (untied && late && ++g.crashes_late >= 2) g.st.not_confirmed = 1;   /* twice with every core at its new value (R-l) */
    k = g.st.not_confirmed;
    pthread_mutex_unlock(&g_mu);
    if (untied && late && !k) repeat_final(&g.cs);   /* (an untied crash during the per-core part: the cut step is tested again) */
    if (cs_roundtrip(&g.cs)) { not_started_why("the search's own steps disagree after the charge (an SRS fault)"); return -1; }
    rows_update(-1);
    return k ? 1 : 0;
}

/* after the begin: every searched core in the new session, the floor no looser than the record's, the start values against the
   record's (strict: a difference ends it; else co_changed and cores still to test take the new value). "" = so; else why */
static void resume_attach(char *why, size_t wn)
{
    rec_t *r = g.rs;
    char ch[300] = "";
    int i, k, t, j, nch = 0;
    why[0] = 0;
    if (g_sess->floor > g.cs.floor) {
        snprintf(why, wn, "the lowest CO allowed is now %d, it was %d when the search began: Start over", g_sess->floor, g.cs.floor);
        return;
    }
    for (k = 0; k < g.nsess; k++) {
        int core = g_sess->core[k], ns = g_sess->start[k], rs_ = CS_CO_NONE;
        for (j = 0; j < r->nstart; j++) if (r->start_core[j] == core) rs_ = r->start_v[j];
        if ((i = idx_of_core(core)) >= 0 && rs_ == CS_CO_NONE) { snprintf(why, wn, "the record has no start value for core %d", core); return; }
        if (rs_ == CS_CO_NONE || rs_ == ns) continue;
        if (g.rs_strict) {
            snprintf(why, wn, "the start values of the interrupted search are not confirmed back (core %d reads CO %d, its start value was %d): "
                     RESTART_WORDS, core, ns, rs_);
            return;
        }
        if (nch++ < 8) snprintf(ch + strlen(ch), sizeof ch - strlen(ch), "%score %d %d -> %d", nch > 1 ? ", " : "", core, rs_, ns);
        if (i >= 0 && (g.cs.c[i].state == CSR_WAIT || g.cs.c[i].state == CSR_BIOS_CHECK)) {   /* still to test: the new start value */
            g.cs.c[i].bios = ns;
            if (g.cs.c[i].state == CSR_BIOS_CHECK) g.cs.c[i].value = ns;
        }
    }
    for (i = 0; i < g.cs.n; i++) {
        k = sess_of_core(g.cs.c[i].core);
        for (t = 0; t < g.nall && g.all[t].index != g.cs.c[i].core; t++) { }
        if (k < 0 || t >= g.nall || g.all[t].ncpu < 1) { snprintf(why, wn, "Core %d is not one the service can change", g.cs.c[i].core); return; }
        g.sidx[i] = k;
        g.tidx[i] = t;
    }
    if (cs_roundtrip(&g.cs)) { snprintf(why, wn, "the new start values do not fit the search's state: Start over"); return; }
    if (nch) {
        pthread_mutex_lock(&g_mu);
        snprintf(g.st.co_changed + strlen(g.st.co_changed), sizeof g.st.co_changed - strlen(g.st.co_changed),
                 "%sCO changed since the search began: %s. Finished cores keep their results; cores still to test start from the new value.",
                 g.st.co_changed[0] ? " " : "", ch);
        pthread_mutex_unlock(&g_mu);
    }
}

/* a second untied crash: the search ends "not confirmed" at once (orange, CLI exit 1) - no session, nothing written */
static void finish_unconfirmed(void)
{
    g.end_kind = COR_REC_DONE;
    snprintf(g.end_why, sizeof g.end_why, "not confirmed: the PC went down twice while every core had its new value; raise the values or test "
             "them with the Core Cycler");
    g.cs.phase = CSR_PH_DONE;   /* (only reached from FINAL / LATE / DONE: every core is final, a valid DONE state) */
    g.cs.cur = -1;
    if (cs_roundtrip(&g.cs)) { g.end_kind = COR_REC_SAFETY; snprintf(g.end_why, sizeof g.end_why, "the search's own steps disagree (an SRS fault)"); }
    pthread_mutex_lock(&g_mu);
    rows_fill(&g.cs, g.rs, &g.st);
    g.st.returned = 1;   /* nothing was written by this Resume: nothing to put back */
    g.st.late_skipped = 0;
    snprintf(g.st.status, sizeof g.st.status, "Finished, not confirmed: %s", g.st.table[0] ? g.st.table : "no core has a found value");
    pthread_mutex_unlock(&g_mu);
    g.inf.phase = "idle";
    g.inf.core = -1;
    g.inf.value = g.inf.prev = 0;
    g.inf.set = -1;
    if (cor_rec_write(g.end_kind == COR_REC_SAFETY ? "safety" : "done") && rec_fallback(g.end_kind == COR_REC_SAFETY ? "safety" : "done")) {
        pthread_mutex_lock(&g_mu);
        snprintf(g.st.back_why, sizeof g.st.back_why, "the search record could not be written, and the old one could not be cleared either");
        pthread_mutex_unlock(&g_mu);
    }
}

/* ======================================================================
 * begin, the loop, the end
 * ====================================================================== */
/* the service's question now is the one the user answered at the last Resume (g.consent): the same not_reset cores and values, and the
   same record_damaged */
static int consent_matches(void)
{
    int i;
    if (g_sess->record_damaged != g.consent.damaged || g_sess->not_reset_n != g.consent.n) return 0;
    for (i = 0; i < g.consent.n; i++)
        if (g_sess->not_reset_core[i] != g.consent.core[i] || g_sess->not_reset_co[i] != g.consent.co[i]) return 0;
    return 1;
}

/* the session and the decisions' start. 0 = begun; -1 = not (not_started, end_why, ask) */
static int session_begin(void)
{
    int rc, i, n = 0, core[CT_MAX_CORES], bios[CT_MAX_CORES];
    char why[200] = "", back[400] = "";
    int tries;
    for (tries = 0; ; tries++) {
        pthread_mutex_lock(&s_mu);   /* (a retry never re-sends the user's answers: any question is asked afresh) */
        rc = ctune_begin_accept(g_sess, tries || !g.cfg.ignore_smu_tool ? NULL : g.cfg.answered_tools, g.cfg.co_floor, 0);
        /* (fix round 2 / 3) a Start's or a Resume's Continue on "the CPU still holds the last session's test values" / "the record was damaged": sent only
           when the service asks EXACTLY the question the user answered (same cores, same values, same damaged flag); else asked anew */
        if (rc == CTUNE_REFUSED && !tries && g.consent.have && g_sess->ask == CTUNE_ASK_CURRENT && consent_matches()) {
            rc = ctune_begin_accept(g_sess, g.cfg.ignore_smu_tool ? g.cfg.answered_tools : NULL, g.cfg.co_floor, 1);
            if (rc == CTUNE_OK) {   /* M-10: the start values were taken as found, not proven to be the BIOS values: never green */
                pthread_mutex_lock(&g_mu);
                g.st.accepted_current = 1;
                pthread_mutex_unlock(&g_mu);
            }
        }
        g.consent.have = 0;   /* used, or forfeited: once */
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
        snprintf(g.st.ask_tools, sizeof g.st.ask_tools, "%s", g_sess->ask == CTUNE_ASK_SMU_TOOL ? g_sess->ask_tools : "");
        snprintf(g.st.end_why, sizeof g.st.end_why, "%s", g_sess->msg[0] ? g_sess->msg : g_sess->code[0] ? g_sess->code : "the session did not begin");
        if (rc == CTUNE_UNKNOWN)
            snprintf(g.st.back_why, sizeof g.st.back_why, "the service gave no readable answer to the request to begin a session; if it did begin one, it puts the start values back 20 s after the last heartbeat");
        else if (back[0]) snprintf(g.st.back_why, sizeof g.st.back_why, "an earlier CO session of this window: %s", back);
        pthread_mutex_unlock(&g_mu);
        return -1;
    }
    g.nsess = g_sess->n;
    for (i = 0; i < g.nsess; i++) g.held[i] = g_sess->start[i];
    if (g.resuming) {   /* (Task 11) the decisions come from the record (charged already): attach them to the new session */
        resume_attach(why, sizeof why);
        n = g.cs.n;
        for (i = 0; i < n; i++) core[i] = g.cs.c[i].core;
    } else {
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
    }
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
        if (g.resuming && g.rs)   /* (Task 11) what the interrupted search saw on this core */
            for (j = 0; j < g.rs->nrows; j++)
                if (g.rs->row_core[j] == core[i]) { r->mce = g.rs->row_mce[j]; r->top_mhz = g.rs->row_top[j]; r->max_temp_c = g.rs->row_temp[j]; }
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
    else if (began && !returned)   /* M-3: no values to type into the BIOS while the CO values are in doubt */
        snprintf(g.st.status, sizeof g.st.status, "Finished, but the start values are NOT confirmed back: check every core's CO before using any value from this search.");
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
    int began, pr = 0;
    (void)arg;
    if (g.resuming) pr = resume_prepare();   /* (Task 11) the checks and the charge, before any begin */
    if (pr > 0) {   /* a second untied crash: the search ends "not confirmed", no session */
        finish_unconfirmed();
        pthread_mutex_lock(&g_mu);
        g.st.rec_kind = COR_REC_DONE;
        g.st.rec_own = 1;
        if (g.mw) { mce_close(g.mw); g.mw = NULL; }
        if (g.lock_fd >= 0) { close(g.lock_fd); g.lock_fd = -1; }
        free(g.rs);
        g.rs = NULL;
        g.st.running = 0;
        pthread_mutex_unlock(&g_mu);
        return NULL;
    }
    if (!pr && g.hold_begin[0]) {   /* test hook SRS_TEST_CO_HOLD_BEGIN: between a Start's or Resume's checks and its begin (a program can start in between) */
        char f[320];
        FILE *x;
        double t0 = now_s();
        snprintf(f, sizeof f, "%s.ready", g.hold_begin);
        if ((x = fopen(f, "w"))) fclose(x);
        snprintf(f, sizeof f, "%s.go", g.hold_begin);
        while (access(f, F_OK) && now_s() - t0 < 20 && !stopping()) { progress(); nap(0.02); }
    }
    set_status("Beginning the session with SRS's GPU service.");
    began = pr < 0 ? 0 : !session_begin();
    if (began) {
        pthread_mutex_lock(&g_mu);
        g.st.began = 1;
        pthread_mutex_unlock(&g_mu);
    } else {
        pthread_mutex_lock(&g_mu);
        g.latch_current = !g.resuming && g.st.ask == CTUNE_ASK_CURRENT;   /* M-6 (fix round 3): only a Start's own question, for the next Start */
        memset(&g.q_start, 0, sizeof g.q_start);
        if (g.latch_current) {   /* (fix round 3) that question: what the service named */
            int i;
            g.q_start.have = 1;
            g.q_start.damaged = g_sess->record_damaged;
            g.q_start.n = g_sess->not_reset_n < CT_MAX_CORES ? g_sess->not_reset_n : CT_MAX_CORES;
            for (i = 0; i < g.q_start.n; i++) { g.q_start.core[i] = g_sess->not_reset_core[i]; g.q_start.co[i] = g_sess->not_reset_co[i]; }
        }
        g.latch_resume_current = g.resuming && g.rs && g.st.ask == CTUNE_ASK_CURRENT;   /* (I-3) ... and the next Resume */
        memset(&g.q_latch, 0, sizeof g.q_latch);
        if (g.latch_resume_current) {   /* (fix round 2) the question, bound to its record and to what the service named */
            int i;
            g.q_latch.have = 1;
            g.q_latch.damaged = g_sess->record_damaged;
            g.q_latch.n = g_sess->not_reset_n < CT_MAX_CORES ? g_sess->not_reset_n : CT_MAX_CORES;
            for (i = 0; i < g.q_latch.n; i++) { g.q_latch.core[i] = g_sess->not_reset_core[i]; g.q_latch.co[i] = g_sess->not_reset_co[i]; }
            snprintf(g.q_latch.svc_id, sizeof g.q_latch.svc_id, "%s", g.rs->svc_id);
            snprintf(g.q_latch.boot_id, sizeof g.q_latch.boot_id, "%s", g.rs->boot_id);
            snprintf(g.q_latch.btime, sizeof g.q_latch.btime, "%s", g.rs->btime);
        }
        if (!g.earlier_latch[0] && g.st.earlier[0])   /* the note this start showed stays for the next one (csr_init, UNKNOWN ...) */
            snprintf(g.earlier_latch, sizeof g.earlier_latch, "%s", g.st.earlier);
        snprintf(g.st.status, sizeof g.st.status, "Not started: %s", g.st.end_why);
        g.st.rec_kind = COR_REC_NONE;   /* (a Resume not started: the record on the disk is left as it was) */
        if (g.mw) { mce_close(g.mw); g.mw = NULL; }
        if (g.lock_fd >= 0) { close(g.lock_fd); g.lock_fd = -1; }
        free(g.rs);
        g.rs = NULL;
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
    pthread_mutex_lock(&g_mu);
    free(g.rs);   /* (before finish lets the caller start the next run) */
    g.rs = NULL;
    pthread_mutex_unlock(&g_mu);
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
    g.crash_phase[0] = 0;
    {
        const char *hb = testing() ? getenv("SRS_TEST_CO_HOLD_BEGIN") : NULL;
        snprintf(g.hold_begin, sizeof g.hold_begin, "%s", hb && hb[0] == '/' && strlen(hb) < 280 ? hb : "");
    }
    if (testing() && getenv("SRS_TEST_CO_CRASH")) {
        char ph[16] = "testing";
        int k = sscanf(getenv("SRS_TEST_CO_CRASH"), "%d:%d:%15s", &g.crash_core, &g.crash_value, ph);
        if (k >= 2 && (!strcmp(ph, "applying") || !strcmp(ph, "writing") || !strcmp(ph, "testing") || !strcmp(ph, "returning") ||
                       !strcmp(ph, "late_wait") || !strcmp(ph, "idle")))
            snprintf(g.crash_phase, sizeof g.crash_phase, "%s", ph);
    }
}

/* a finished controller is collected; -1 = one is still going */
static int collect(char *why, size_t n)
{
    if (g.have_th) {
        int running;
        pthread_mutex_lock(&g_mu);
        running = g.st.running;
        pthread_mutex_unlock(&g_mu);
        if (running) { snprintf(why, n, "A CO search is already running."); return -1; }
        pthread_join(g.th, NULL);
        g.have_th = 0;
    }
    return 0;
}

/* the settings a search may run with (the loads this CPU can run, its cores): 0, or -1 + why */
static int cfg_check(const cor_cfg *c, unsigned *loads, char *why, size_t n)
{
    int i, j, l;
    unsigned h = hook_loads();
    *loads = 0;
    if (c->threads != CC_T_ONE) { snprintf(why, n, "A CO search tests one thread per core (its sibling idle)."); return -1; }
    if (c->co_floor && (c->co_floor < CS_CO_MIN || c->co_floor > -1)) { snprintf(why, n, "The lowest CO must be %d to -1.", CS_CO_MIN); return -1; }
    g.nloads = 0;
    for (l = 0; l < CL_N; l++)
        if ((c->loads & (1u << l)) && cl_available(l) && (!h || (h & (1u << l)))) { g.loads[g.nloads++] = l; *loads |= 1u << l; }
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
    return 0;
}

/* the run lock first, then the gate (load_gate.h: a second search fails here; two loads starting at once never both run). The fd, or
   -1 + why */
static int lock_and_gate(char *why, size_t n)
{
    char w[300];
    int fd;
    if ((fd = rr_lock_take(LOCK_NAME)) < 0) {
        if (errno == EWOULDBLOCK) snprintf(why, n, "A CO search is running in this or another SRS window; wait for it or press Stop on its page.");
        else snprintf(why, n, "The search record cannot be written (%s), so a crash could not be tied to the right core.", strerror(errno));
        return -1;
    }
    if (lg_blocked(LG_CO_SEARCH, w, sizeof w)) {
        close(fd);
        capital(w);
        snprintf(why, n, "%s", w);
        return -1;
    }
    return fd;
}

/* the run's state and the controller (fd: the run lock, held; r: the record of a Resume, or NULL). 0, or -1 + why */
static int launch(int fd, const cor_cfg *c, unsigned loads, rec_t *r, char *why, size_t n)
{
    char mwhy[160] = "";
    pthread_mutex_lock(&g_mu);
    memset(&g.st, 0, sizeof g.st);
    g.lost_why[0] = 0;
    g.st.running = 1;
    g.st.cur_core = g.st.cur_load = g.st.cur_set = -1;
    g.st.phase = -1;   /* until the session began (began) */
    snprintf(g.st.earlier, sizeof g.st.earlier, "%s", g.earlier_latch);   /* shown from now on, before the session begins */
    g.earlier_latch[0] = 0;
    snprintf(g.st.status, sizeof g.st.status, r ? "Resuming." : "Starting.");
    if (r) {   /* (Task 11) what the interrupted search had: its words and counters go on */
        snprintf(g.st.co_changed, sizeof g.st.co_changed, "%s", r->co_changed);
        g.st.crashes_untied = r->crashes_untied;
        g.st.not_confirmed = r->not_confirmed;
        g.st.shared_mce = r->shared_mce;
        g.st.other_mce = r->other_mce;
        g.st.late_unjudged = r->late_unjudged;
        g.st.log_lost = r->log_lost;
        g.st.unconfirmed = r->unconfirmed;
        g.st.aborts = r->aborts;
    }
    pthread_mutex_unlock(&g_mu);
    g.cfg = *c;
    g.cfg.loads = loads;
    pthread_mutex_lock(&g_mu);   /* (fix round 3) every question and answer ends here: this run's own question latches anew */
    g.latch_current = 0;
    g.latch_resume_current = 0;
    g.resume_accept = 0;
    memset(&g.q_latch, 0, sizeof g.q_latch);
    memset(&g.q_start, 0, sizeof g.q_start);
    pthread_mutex_unlock(&g_mu);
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
    g.end_code[0] = 0;
    g.resuming = r != NULL;
    g.rs = r;
    g.rs_strict = 0;
    g.ab_core = r ? r->ab_core : -1;
    g.ab_value = r ? r->ab_value : CS_CO_NONE;
    g.ab_n = r ? r->ab_n : 0;
    g.crashes_late = r ? r->crashes_late : 0;
    if (r) g.cs = r->cs;
    g.lock_fd = fd;
    g.mw = mce_open(mwhy, sizeof mwhy);
    pthread_mutex_lock(&g_mu);
    g.st.errors_checked = g.mw != NULL && (!r || r->errors_checked);   /* (a Resume: errors not checked before stay so) */
    snprintf(g.st.errors_why, sizeof g.st.errors_why, "%s", !g.mw ? mwhy : r && !r->errors_checked ? r->errors_why : "");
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
        g.rs = NULL;
        g.resuming = 0;
        pthread_mutex_lock(&g_mu);
        g.st.running = 0;
        pthread_mutex_unlock(&g_mu);
        snprintf(why, n, "The CO search could not start a thread.");
        return -1;
    }
    g.have_th = 1;
    return 0;
}

int cor_start(const cor_cfg *c, char *why, size_t n)
{
    int fd, asked;
    unsigned loads = 0;
    if (n) why[0] = 0;
    if (!c) { snprintf(why, n, "No settings."); return -1; }
    if (collect(why, n) || cfg_check(c, &loads, why, n)) return -1;
    pthread_mutex_lock(&g_mu);
    asked = g.latch_current && g.q_start.have;
    if (c->accept_current && asked) g.consent = g.q_start;   /* (fix round 3) sent only if the service asks exactly this question again */
    else memset(&g.consent, 0, sizeof g.consent);
    pthread_mutex_unlock(&g_mu);
    if (c->accept_current && !asked) {   /* M-6: never dropped silently; a Resume's question never counts for a Start (fix round 3) */
        snprintf(why, n, "\"Keep the current CO values\" answers the question \"the CPU still holds the last session's test values\": "
                 "start once without it; when that question is asked, start again with it.");
        return -1;
    }
    if (!g_sess && !(g_sess = calloc(1, sizeof *g_sess))) { snprintf(why, n, "Out of memory."); return -1; }
    if ((fd = lock_and_gate(why, n)) < 0) { memset(&g.consent, 0, sizeof g.consent); return -1; }
    {   /* M-1: the record again, under the run lock, as Resume does: another window may have stopped (or safety-stopped) a search since this
           front end read "no record". Its record is the only evidence of that search; a Start never writes over it unseen */
        rec_t *r = calloc(1, sizeof *r);
        char w[300] = "";
        int rc = r ? rec_load(r, 1, w, sizeof w) : -1;
        int fine = r && (rc == 0 || (rc > 0 && r->kind == COR_REC_DONE));
        free(r);
        if (!fine) {
            if (!r) snprintf(why, n, "Out of memory.");
            else snprintf(why, n, "An unfinished or unusable CO search record is there now (another window may have stopped a search): look at the "
                          "CO Search page, then Resume or Start over.%s%s", w[0] ? " " : "", w);
            memset(&g.consent, 0, sizeof g.consent);
            close(fd);
            return -1;
        }
    }
    {
        cor_cfg c2 = *c;
        c2.accept_current = 0;   /* (the Continue goes through g.consent: only on the same question) */
        return launch(fd, &c2, loads, NULL, why, n);
    }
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
    int i, l, nl = 0, nfound = 0, nbad = 0, nskip = 0, nnot = 0, caveat,
        cut = !st->running && (st->rec_kind == COR_REC_LIVE || st->rec_kind == COR_REC_CRASH || st->rec_kind == COR_REC_ABORTED ||
                               st->rec_kind == COR_REC_UNSURE);
    for (l = 0; l < CL_N; l++)
        if (c && (c->loads & (1u << l)) && cl_available(l)) {
            snprintf(loads + strlen(loads), sizeof loads - strlen(loads), "%s%s", nl ? ", " : "", cl_name[l]);
            nl++;
        }
    so_b(o, C_VALUE, "CO Search");
    so_par(o);
    so_t(o, C_LABEL, "Loads  ");
    so_t(o, C_BLACK, loads[0] ? loads : "-");
    so_t(o, C_GRAY, " - one thread per core, its sibling idle (fixed for the search)");
    so_par(o);
    if (st->tools[0]) {
        so_f(o, C_ORANGE, "Carried on with %s running (your choice). Another SMU program was running: %s, so the result is less certain (never green).",
             st->tools, st->tools);
        so_par(o);
    }
    if (st->accepted_current) {
        so_t(o, C_ORANGE, "The start values were taken as found, not proven to be the BIOS values (you chose Continue on the last session's test "
                          "values), so the result is less certain (never green).");
        so_par(o);
    }
    if (st->co_changed[0]) { so_t(o, C_ORANGE, st->co_changed); so_par(o); }
    if (st->crash_text[0]) { so_t(o, C_ORANGE, st->crash_text); so_par(o); }   /* (Task 11) the charge, or the abort's words */
    if (st->earlier_boot[0]) { so_t(o, C_ORANGE, st->earlier_boot); so_par(o); }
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
    if (st->table[0] && st->began && !st->returned && !st->running) {   /* M-3: as the window, which shows no result then */
        so_t(o, C_RED, "No values to type into the BIOS: the start values are not confirmed back. Check every core's CO first (restart the PC if they differ).");
        so_par(o);
    } else if (st->table[0]) {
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
             st->crashes_untied || st->not_confirmed || st->unconfirmed || !st->returned || st->back_why[0] || st->earlier[0] || nnot || nskip ||
             st->aborts || st->earlier_boot[0] || st->tools[0] || st->accepted_current;
    so_t(o, C_LABEL, "Verdict  ");
    if (st->running && !st->began) so_t(o, C_BLACK, "not yet - beginning the session with SRS's GPU service.");
    else if (st->running) so_t(o, C_BLACK, st->phase == CSR_PH_LATE ? "not yet - waiting for errors the kernel reports late." : "not yet - the search is still running.");
    else if (cut && st->rec_kind == COR_REC_LIVE) so_t(o, C_BLACK, "not yet - a CO search is running in this or another SRS window.");
    else if (cut)   /* (Task 11) a record cor_record_get read: cut short, never a pass */
        so_f(o, st->rec_kind == COR_REC_CRASH ? C_RED : C_ORANGE, "not finished - the search was cut short (%s). Resume takes this into account as described above and continues; Start over begins a new search.", st->rec_kind == COR_REC_CRASH ? "the PC went down" : st->rec_kind == COR_REC_ABORTED ?
             "SRS ended without Stop being pressed" : "SRS cannot tell whether the PC restarted");
    else if (st->not_started) so_f(o, st->back_why[0] && !st->ask ? C_RED : C_ORANGE, "not started: %s", st->end_why);
    else if (st->safety_stop) so_f(o, C_RED, "stopped (safety): %s. Look at the cause, then start over: a safety stop is not resumed.", st->end_why);
    else if (st->stopped) so_f(o, C_ORANGE, "stopped%s%s. Resume goes on with the step that was cut short.", st->end_why[0] ? ": " : "", st->end_why);
    else if (st->not_confirmed)
        so_t(o, C_ORANGE, "not confirmed: the PC went down twice while every core had its new value; raise the values or test them with the "
                          "Core Cycler.");
    else if (nbad) so_f(o, C_RED, "%d core%s unstable at your BIOS value - raise %s.", nbad, nbad == 1 ? " is" : "s are", nbad == 1 ? "it" : "them");
    else if (!nfound) so_t(o, C_BLACK, "no core has a found value.");
    else so_t(o, caveat ? (st->began && !st->returned ? C_RED : C_ORANGE) : C_GREEN, "every searched core has a found value.");   /* start values not confirmed back: red */
    if (!st->running && !st->not_started && !cut) {
        if (!st->errors_checked) so_t(o, C_GRAY, " Machine-check errors were not checked, so the result is less certain.");
        if (st->log_lost) so_t(o, C_ORANGE, " Some kernel log lines were lost - errors may have been missed.");
        if (st->shared_mce || st->other_mce || st->late_unjudged) so_t(o, C_ORANGE, " Some machine-check errors could not be tied to a searched core's test.");
        if (st->late_skipped && !st->stopped) so_t(o, C_GRAY, " The wait for late errors was cut short.");
        if (st->crashes_untied) so_t(o, C_ORANGE, " A crash happened that could not be tied to a core value (no core under test, a value already "
                                                  "marked failed, values being written in the final run, or a core at its BIOS value).");
        if (st->aborts) so_t(o, C_ORANGE, " SRS itself ended during the search without Stop being pressed (or could not tell whether the PC restarted); the step it was on was tested again.");
        if (st->earlier_boot[0]) so_t(o, C_ORANGE, " The PC went down once before SRS put the start values back.");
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

/* ======================================================================
 * (Task 11) the record for the front ends, Resume, Start over
 * ====================================================================== */
/* the rows of a record (no search running): the decisions, and what the interrupted search saw on each core */
static void rows_fill(const csr_state *cs, const rec_t *r, cor_status *o)
{
    ct_core all[CT_MAX_CORES];
    int nall = ct_cores(all, CT_MAX_CORES), i, j, t;
    o->nrows = cs->n;
    for (i = 0; i < cs->n; i++) {
        const csr_core *c = &cs->c[i];
        cor_row *w = &o->row[i];
        int searching = c->state >= CSR_BIOS_CHECK && c->state <= CSR_BACKING_OFF;
        memset(w, 0, sizeof *w);
        w->core = c->core;
        for (t = 0; t < nall && all[t].index != c->core; t++) { }
        if (t < nall) {
            w->cpus_n = all[t].ncpu < CT_MAX_SMT ? all[t].ncpu : CT_MAX_SMT;
            for (j = 0; j < w->cpus_n; j++) w->cpus[j] = all[t].cpu[j];
        }
        w->bios = c->bios;
        w->state = c->state;
        w->now_testing = searching ? (c->state == CSR_BIOS_CHECK ? c->bios : c->value) : CS_CO_NONE;
        w->best = c->best_quick;
        w->found = c->state == CSR_FOUND ? c->found : CS_CO_NONE;
        w->note = c->note;
        w->set = -1;
        w->max_temp_c = -1;
        memcpy(w->why, c->why, sizeof w->why);
        w->why[sizeof w->why - 1] = 0;
        for (j = 0; r && j < r->nrows; j++)
            if (r->row_core[j] == c->core) { w->mce = r->row_mce[j]; w->top_mhz = r->row_top[j]; w->max_temp_c = r->row_temp[j]; }
    }
    o->phase = cs->phase;
    o->final_round = cs->final_round;
    csr_table(cs, o->table, sizeof o->table);
}

int cor_record_get(cor_status *st, cor_cfg *cfg, int *crashed)
{
    static cor_status scratch;   /* st NULL (the caller's thread) */
    cor_status *o = st ? st : &scratch;
    rec_t *r = calloc(1, sizeof *r);
    ctune_svc *sv = NULL;
    char why[300] = "", ej[sizeof ((ctune_svc *)0)->prev_raw + 200] = "";
    const char *earlier = NULL;
    int rc;
    memset(o, 0, sizeof *o);
    o->cur_core = o->cur_load = o->cur_set = -1;
    o->rec_kind = COR_REC_NONE;
    if (crashed) *crashed = 0;
    if (cfg) memset(cfg, 0, sizeof *cfg);
    if (!r) { snprintf(o->status, sizeof o->status, "The CO search record cannot be used: SRS ran out of memory."); return -1; }
    rc = rec_load(r, 0, why, sizeof why);
    if (rc <= 0) {
        if (rc < 0) snprintf(o->status, sizeof o->status, "The CO search record cannot be used: %s. Start over (it is not read as a crash of a core).", why);
        else snprintf(o->status, sizeof o->status, "No CO search record.");
        free(r);
        return rc;
    }
    rows_fill(&r->cs, r, o);
    o->rec_kind = r->kind;
    o->rec_own = r->own;
    o->rec_same_boot = rr_boot_kind(r->boot_id, r->btime) == RR_SAME;
    o->began = 1;
    o->returned = r->returned;
    o->stopped = r->kind == COR_REC_STOPPED || r->kind == COR_REC_SAFETY;
    o->safety_stop = r->kind == COR_REC_SAFETY;
    snprintf(o->tools, sizeof o->tools, "%s", r->tools);
    snprintf(o->co_changed, sizeof o->co_changed, "%s", r->co_changed);
    snprintf(o->end_why, sizeof o->end_why, "%s", r->end_why);
    snprintf(o->back_why, sizeof o->back_why, "%s", r->back_why);
    snprintf(o->errors_why, sizeof o->errors_why, "%s", r->errors_why);
    o->crashes_untied = r->crashes_untied;
    o->not_confirmed = r->not_confirmed;
    o->shared_mce = r->shared_mce;
    o->other_mce = r->other_mce;
    o->late_unjudged = r->late_unjudged;
    o->errors_checked = r->errors_checked;
    o->log_lost = r->log_lost;
    o->late_skipped = r->late_skipped;
    o->unconfirmed = r->unconfirmed;
    o->aborts = r->aborts;
    if (cfg) *cfg = r->cfg;
    if ((r->kind == COR_REC_CRASH || r->kind == COR_REC_UNSURE || r->kind == COR_REC_STOPPED) && (sv = calloc(1, sizeof *sv)) && !ctune_status(sv) &&
        sv->prev) {
        earlier_json_of(sv, ej, sizeof ej);
        earlier = cor_earlier_for(ej, r->svc_id);
    }
    free(sv);
    switch (r->kind) {
    case COR_REC_LIVE:
        snprintf(o->status, sizeof o->status, r->own ? "A CO search is running." : "A CO search is running in another SRS window.");
        break;
    case COR_REC_CRASH: case COR_REC_UNSURE:
        if (r->kind == COR_REC_CRASH || earlier) {
            cor_charge ch;
            cor_charge_of(&r->cs, r->inflight, earlier, &ch);
            if (ch.kind == COR_CH_BAD) {   /* (rec_load checks the same: never read as a crash of a core) */
                snprintf(o->status, sizeof o->status, "The CO search record cannot be used: %s", ch.text);
                o->rec_kind = COR_REC_NONE;
                free(r);
                return -1;
            }
            earlier_words(earlier, ch.text, o->crash_text, sizeof o->crash_text);
            snprintf(o->status, sizeof o->status, "The last CO search ended when the PC went down%s. Resume counts the crash as described, then continues.",
                     r->kind == COR_REC_UNSURE ? " (SRS cannot tell for sure whether the PC restarted, but the service saw it)" : "");
            break;
        }
        /* fall through - UNSURE without the service's earlier boot follows the ABORTED rules */
    case COR_REC_ABORTED: {
        int tied = !strcmp(r->if_phase, "applying") || !strcmp(r->if_phase, "returning") || !strcmp(r->if_phase, "testing") ||
                   (!strcmp(r->if_phase, "idle") && r->if_core >= 0);
        if (tied && r->if_core == r->ab_core && r->if_value == r->ab_value && r->ab_n >= 1)
            snprintf(o->crash_text, sizeof o->crash_text, "SRS stopped on this step once before (core %d at CO %d): if you Resume, core %d is marked failed "
                     "at %d.", r->if_core, r->if_value, r->if_core, r->if_value);
        else if (tied)
            snprintf(o->crash_text, sizeof o->crash_text, "SRS ended while core %d was at CO %d, without Stop being pressed. Resume first checks that the start values "
                     "are back, then tests that step again.", r->if_core, r->if_value);
        snprintf(o->status, sizeof o->status, "The last CO search ended without Stop being pressed (%s). Resume first checks that the start values are back.",
                 r->kind == COR_REC_UNSURE ? "SRS cannot tell whether the PC restarted" : "the PC did not restart");
        break;
    }
    case COR_REC_STOPPED:
        if (earlier) cor_earlier_text(earlier, o->earlier_boot, sizeof o->earlier_boot);
        snprintf(o->status, sizeof o->status, "The last CO search was stopped%s%s. Resume goes on with the step that was cut short.",
                 r->end_why[0] ? ": " : "", r->end_why);
        break;
    case COR_REC_SAFETY:
        snprintf(o->status, sizeof o->status, "The last CO search ended in a safety stop%s%s. A safety stop is not resumed: look at the cause, then Start "
                 "over.", r->end_why[0] ? ": " : "", r->end_why);
        break;
    default:
        snprintf(o->status, sizeof o->status, "The last CO search finished%s.", r->not_confirmed ? ", not confirmed" : "");
        break;
    }
    if (crashed) *crashed = r->kind == COR_REC_CRASH || r->kind == COR_REC_ABORTED || r->kind == COR_REC_UNSURE;
    free(r);
    return 1;
}

/* test hook SRS_TEST_CO_HOLD_READ: FILE.ready, then wait (up to 20 s) for FILE.go */
static void hold_read(void)
{
    const char *h = testing() ? getenv("SRS_TEST_CO_HOLD_READ") : NULL;
    char f[340];
    FILE *x;
    double t0 = now_s();
    if (!h || h[0] != '/' || strlen(h) > 300) return;
    snprintf(f, sizeof f, "%s.ready", h);
    if ((x = fopen(f, "w"))) fclose(x);
    snprintf(f, sizeof f, "%s.go", h);
    while (access(f, F_OK) && now_s() - t0 < 20) nap(0.02);
}

static int resume_run(char *why, size_t n)
{
    rec_t *r;
    char w[300] = "";
    unsigned loads = 0;
    int fd, rc, ign, acc;
    char answered[96];
    if (n) why[0] = 0;
    if (collect(why, n)) return -1;
    if (!g_sess && !(g_sess = calloc(1, sizeof *g_sess))) { snprintf(why, n, "Out of memory."); return -1; }
    if ((fd = lock_and_gate(why, n)) < 0) return -1;   /* the run lock FIRST, then the record under it (check-then-act) */
    if (!(r = calloc(1, sizeof *r))) { close(fd); snprintf(why, n, "Out of memory."); return -1; }
    hold_read();   /* (test hook) */
    rc = rec_load(r, 1, w, sizeof w);
    if (rc == 0) snprintf(why, n, "There is no stopped or interrupted CO search to resume.");
    else if (rc < 0) snprintf(why, n, "The CO search record cannot be used: %s. Start over.", w);
    else if (r->kind == COR_REC_SAFETY)
        snprintf(why, n, "A safety stop is not resumed: look at the cause, then Start over.%s%s", r->end_why[0] ? " It stopped: " : "", r->end_why);
    else if (r->kind == COR_REC_DONE) snprintf(why, n, "The last CO search finished: there is nothing to resume.");
    else if (r->kind == COR_REC_LIVE) snprintf(why, n, "A CO search is running in this or another SRS window; wait for it or press Stop on its page.");
    else if (!strcmp(r->end_code, "smu-tool-new") && !g.resume_ignore) {   /* R-g: the user decides, Resume never answers it */
        char run[160] = "", boot[300] = "";
        ctune_tools(run, sizeof run, boot, sizeof boot);
        snprintf(g.resume_ask, sizeof g.resume_ask, "%s", run);
        if (run[0])
            snprintf(why, n, "The search stopped because another program that sends SMU commands started: %s is running now. The driver's command "
                     "buffer (smu_args) has no lock between programs, so commands from the two programs could mix and change the wrong value. Close it, or "
                     "choose Continue to resume with it running (your choice, written in the report).", run);
    }
    if (!why[0]) cfg_check(&r->cfg, &loads, why, n);
    if (why[0]) { free(r); close(fd); return -1; }
    ign = g.resume_ignore;
    snprintf(answered, sizeof answered, "%s", g.resume_answered);
    /* (I-3, fix round 2) only right after that question at the last Resume, and only for the same record */
    pthread_mutex_lock(&g_mu);
    acc = g.resume_accept && g.latch_resume_current && g.q_latch.have && !strcmp(g.q_latch.svc_id, r->svc_id) &&
          !strcmp(g.q_latch.boot_id, r->boot_id) && !strcmp(g.q_latch.btime, r->btime);
    memset(&g.consent, 0, sizeof g.consent);
    if (acc) g.consent = g.q_latch;   /* sent by the begin only for exactly that question (consent_matches) */
    pthread_mutex_unlock(&g_mu);
    g.resume_ignore = 0;   /* used by this Resume only */
    g.resume_answered[0] = 0;
    {
        cor_cfg c = r->cfg;
        c.ignore_smu_tool = ign;
        snprintf(c.answered_tools, sizeof c.answered_tools, "%s", answered);
        c.accept_current = 0;   /* (the Continue goes through g.consent: only on the same question) */
        return launch(fd, &c, loads, r, why, n);   /* (launch owns r from here: the controller frees it) */
    }
}

int cor_resume(char *why, size_t n)
{
    int rc = resume_run(why, n);
    if (!rc && testing() && getenv("SRS_TEST_CO_RESUME_WAIT_END")) {   /* test hook: the controller ends before the lines below run */
        double t0 = now_s();
        while (cor_active() && now_s() - t0 < 60) nap(0.02);
    }
    if (rc) {   /* (fix round 2 / 3) a Resume refused before it began clears the answer and its question. One that launched does not touch
                   them: launch cleared them, and the controller may latch its own question meanwhile (g_mu) */
        pthread_mutex_lock(&g_mu);
        g.resume_accept = 0;
        g.latch_resume_current = 0;
        memset(&g.q_latch, 0, sizeof g.q_latch);
        memset(&g.consent, 0, sizeof g.consent);
        pthread_mutex_unlock(&g_mu);
    }
    return rc;
}

int cor_resume_accept_current(int yes)
{
    int rc = 0;
    pthread_mutex_lock(&g_mu);
    if (!yes) g.resume_accept = 0;
    else if (!g.latch_resume_current) rc = -1;   /* not asked: never sent (the service's question is the only way to it) */
    else g.resume_accept = 1;
    pthread_mutex_unlock(&g_mu);
    return rc;
}

int cor_resume_ignore_smu_tool(const char *answered)
{
    int was = g.resume_ignore;
    g.resume_ignore = answered && answered[0] ? 1 : 0;
    snprintf(g.resume_answered, sizeof g.resume_answered, "%s", answered ? answered : "");
    return was;
}

void cor_resume_ask_tools(char *out, size_t n)
{
    snprintf(out, n, "%s", g.resume_ask);
}

void cor_record_clear(void)
{
    char path[600];
    int fd;
    pthread_mutex_lock(&g_mu);
    g.resume_accept = 0;   /* (fix round 2) no answer outlives its record */
    g.latch_resume_current = 0;
    memset(&g.q_latch, 0, sizeof g.q_latch);
    pthread_mutex_unlock(&g_mu);
    if (cor_active() || (fd = rr_lock_take(LOCK_NAME)) < 0) return;   /* never another window's live record */
    {   /* (review M-3) kept aside, not removed: the only evidence of a session that may not be back */
        char aside[600];
        struct stat sb, ob;
        rr_state_path(path, sizeof path, REC_NAME, 0);
        rr_state_path(aside, sizeof aside, REC_ASIDE, 0);
        if (!stat(path, &sb)) {
            if (!stat(aside, &ob)) {   /* M-8: an earlier set-aside record is never replaced: it keeps the date and time of its last change in its name */
                char stamp[40], nm[120], older[600];
                struct tm tm;
                time_t t = ob.st_mtime;
                int k;
                localtime_r(&t, &tm);
                strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
                for (k = 1; k < 100; k++) {
                    if (k == 1) snprintf(nm, sizeof nm, "co-search-run.cleared-%s.json", stamp);
                    else snprintf(nm, sizeof nm, "co-search-run.cleared-%s-%d.json", stamp, k);
                    rr_state_path(older, sizeof older, nm, 0);
                    if (access(older, F_OK)) break;
                }
                if (rename(aside, older)) { /* cannot be kept: the new one then replaces it, as before */ }
            }
            if (rename(path, aside) && errno != ENOENT) { /* left in place: the next search's first record replaces it */ }
        }
    }
    close(fd);
}
