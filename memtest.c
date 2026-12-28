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
#include "live_note.h"   /* 4.0 chain D: srs_live_kind() */
#include "run_record.h"
#include "sec.h"
#include "srs.h"
#include "tjson.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/utsname.h>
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

/* chain D's one-line note about live CPU settings (cpu_tune.c, IR-13). D merges last, so the symbol is weak here: until then
   it is NULL, no line appears and nothing changes */
const char *ctune_live_note(void) __attribute__((weak));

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
    int start_cyc, start_row, late_only;   /* Resume: where the controller begins (0, 0, 0 for a start) */
    long long gap_from_us; int gap_kind;   /* Resume: read the kernel log from here for the time SRS was down (gap_kind MT_REC_ABORTED only) */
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
    long swap_pre_kb;                      /* VmSwap seen before READY: counted at READY only if the area was not all locked */
    int own_swap_noted;                    /* the "SRS's own memory went to swap" log line was written */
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
    mtest_edac edac; int edac_pre;   /* edac_pre: the baseline came from the record (a Resume on the same boot) */
    mtest_guard_st guard;
    double t1, t5;
    int ran;                               /* run_entry ran a step (not a skip) */
    long long kern_seen_us;                /* the kernel log has been read up to about here (the record carries it: Resume reads on from there) */
    int mem_unread_base;                   /* Resume: MemAvailable misses of the run before it */
    int psi_noted;                         /* the "PSI cannot be read" log line was written (once per run) */
    int gap_row;                           /* Resume: the row the log lines from the time SRS was down belong to (-1 = none) */
    int err_dirty;                         /* errors arrived since the last record write */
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
 * the run record (spec 13): memtest-run.json, written with rr_write_synced, its own file (the Core Cycler's, the CO
 * search's and SRS Burner's records are others).
 *
 * The writer takes g_mu itself and formats from g (no copy of the large arrays); the file is written without the lock.
 * Numbers that can pass 1e9 or 2^53 (counts, offsets, values, the hash) are plain integers read back with strtoll /
 * strtoull, never through tj_num (an int, |v| <= 1e9). The embedded profile text is escaped and decoded here, byte for
 * byte (tj_text would turn CR, LF and tab into spaces and \uXXXX into '?').
 * ====================================================================== */
#define REC_MAX_BYTES (8 << 20)   /* the reader's cap: more than the writer's worst case (a 256 KiB profile, every byte \u00xx) */

static void engine_id(char *b, size_t n) { snprintf(b, n, "%s/%d", SRS_VERSION, MTK_VER); }

static void j_strn(FILE *f, const char *s, size_t n)
{
    size_t i;
    fputc('"', f);
    for (i = 0; s && i < n; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
        else if (ch < 0x20) fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}
static void j_str(FILE *f, const char *s) { j_strn(f, s, s ? strlen(s) : 0); }

/* the string value at v, decoded exactly: malloc'd, *len bytes (NUL-terminated too); NULL = not a string / out of memory */
static char *j_decode(const char *v, size_t *len)
{
    const char *p;
    char *out;
    size_t o = 0, cap;
    if (!v) return NULL;
    v = tj_ws(v);
    if (*v != '"') return NULL;
    for (p = v + 1; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++;
    cap = (size_t)(p - v) + 1;
    if (!(out = malloc(cap))) return NULL;
    for (p = v + 1; *p && *p != '"'; p++) {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
            case 'n': out[o++] = '\n'; break;
            case 'r': out[o++] = '\r'; break;
            case 't': out[o++] = '\t'; break;
            case 'b': out[o++] = '\b'; break;
            case 'f': out[o++] = '\f'; break;
            case 'u': {
                unsigned cp = 0;
                int k;
                for (k = 1; k <= 4; k++) {
                    char h = p[k];
                    if (h >= '0' && h <= '9') cp = cp * 16 + (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp = cp * 16 + (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp = cp * 16 + (unsigned)(h - 'A' + 10);
                    else break;
                }
                if (k == 5) p += 4;   /* else: a broken escape, the 'u' alone is kept below */
                else { out[o++] = 'u'; break; }
                if (cp < 0x80) out[o++] = (char)cp;
                else if (cp < 0x800) { out[o++] = (char)(0xC0 | cp >> 6); out[o++] = (char)(0x80 | (cp & 0x3F)); }
                else if (cp >= 0xD800 && cp < 0xE000) out[o++] = '?';
                else { out[o++] = (char)(0xE0 | cp >> 12); out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[o++] = (char)(0x80 | (cp & 0x3F)); }
                break;
            }
            default: out[o++] = *p; break;
            }
        } else out[o++] = *p;
    }
    out[o] = 0;
    if (len) *len = o;
    return out;
}

static long long jl(const char *obj, const char *key, long long d)
{
    const char *v = tj_key(obj, key);
    char *e;
    long long x;
    if (!v) return d;
    v = tj_ws(v);
    x = strtoll(v, &e, 10);
    return e == v ? d : x;
}
static unsigned long long jul(const char *obj, const char *key, unsigned long long d)
{
    const char *v = tj_key(obj, key);
    char *e;
    unsigned long long x;
    if (!v) return d;
    v = tj_ws(v);
    if (*v < '0' || *v > '9') return d;
    x = strtoull(v, &e, 10);
    return e == v ? d : x;
}
static long long jclamp(const char *obj, const char *key, long long d, long long lo, long long hi)
{
    long long v = jl(obj, key, d);
    return v < lo ? lo : v > hi ? hi : v;
}
static void jtxt(const char *obj, const char *key, char *out, size_t n)
{
    if (!tj_text(tj_key(obj, key), out, n) && n) out[0] = 0;
}

/* An identity of this PC for the record (never printed): FNV-1a of /etc/machine-id with an SRS-only salt. 0 = not readable. A
   record on a shared or synced state folder is another PC's result, never this one's. */
static unsigned long long machine_hash(void)
{
    char p[300], id[128];
    FILE *f;
    unsigned long long h = 1469598103934665603ULL;
    const char *salt = "srs-memtest:", *q;
    snprintf(p, sizeof p, "%s/etc/machine-id", mt_root());
    if (!(f = fopen(p, "r"))) return 0;
    if (!fgets(id, sizeof id, f)) { fclose(f); return 0; }
    fclose(f);
    id[strcspn(id, "\r\n")] = 0;
    if (!id[0]) return 0;
    for (q = salt; *q; q++) { h ^= (unsigned char)*q; h *= 1099511628211ULL; }
    for (q = id; *q; q++) { h ^= (unsigned char)*q; h *= 1099511628211ULL; }
    return h ? h : 1;
}

/* the record's text (malloc'd, NULL = out of memory), from g under its lock */
static char *record_body(const char *state)
{
    char *buf = NULL, uuid[64], bt[32], eng[40];
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    const mtest_status *st;
    int i, b, k, step, first;
    if (!f) return NULL;
    rr_boot_ident(uuid, sizeof uuid, bt, sizeof bt);
    engine_id(eng, sizeof eng);
    pthread_mutex_lock(&g_mu);
    st = &g.st;
    step = st->cur_seq >= 0 && st->cur_seq < st->nrows ? st->row[st->cur_seq].step : -1;
    fprintf(f, "{\"srs_memtest\":1,\"format\":1,\"state\":");
    j_str(f, state);
    fprintf(f, ",\"pid\":%d,\"boot_id\":", (int)getpid());
    j_str(f, uuid);
    fprintf(f, ",\"btime\":");
    j_str(f, bt);
    fprintf(f, ",\"engine\":");
    j_str(f, eng);
    fprintf(f, ",\"machine\":%llu,\"uid\":%d,\"kern_us\":%lld", machine_hash(), (int)geteuid(), c.kern_seen_us > 2000000 ? c.kern_seen_us - 2000000 : 0);
    fprintf(f, ",\"ram_mib\":%ld,\"dimms\":%d,\"cpu\":", st->ram_mib, st->dimms);
    j_str(f, st->cpu);
    fprintf(f, ",\"end_why\":");
    j_str(f, st->end_why);
    /* the profile, embedded in full */
    fprintf(f, ",\"profile\":{\"name\":");
    j_str(f, g.prof.name);
    fprintf(f, ",\"source\":");
    j_str(f, g.prof.source);
    fprintf(f, ",\"kind\":%d,\"hash\":%llu,\"text\":", g.prof.kind, g.prof.hash);
    j_strn(f, g.prof.text, g.prof.text ? g.prof.textlen : 0);
    fprintf(f, "},\"opts\":{\"cycles\":%d,\"time_pct\":%d,\"workers\":%d,\"total_mib\":%ld,\"per_worker_mib\":%ld,\"headroom_mib\":%ld,"
               "\"stop_on_error\":%d,\"no_lock\":%d,\"leave_one\":%d,\"skip_late\":%d}",
            g.opt.cycles, g.opt.time_pct, g.opt.workers, g.opt.total_mib, g.opt.per_worker_mib, g.opt.headroom_mib, g.opt.stop_on_error,
            g.opt.no_lock, g.opt.leave_one, g.opt.skip_late);
    /* position */
    fprintf(f, ",\"phase\":%d,\"cycle\":%d,\"cycles\":%d,\"seq\":%d,\"step\":%d,\"pass\":%lld,\"last_seq\":%d,\"elapsed_ms\":%lld",
            st->phase, st->cycle, st->cycles, st->cur_seq, step, st->pass, st->last_seq, (long long)(st->elapsed_s * 1000.0));
    /* sizing */
    fprintf(f, ",\"workers\":%d,\"per_mib\":%ld,\"total_mib\":%ld,\"start_mib\":%ld,\"locked_mib\":%ld,\"huge_pct\":%d,\"lock_partial\":%d,"
               "\"swapped_seen\":%d,\"pin_failed\":%d,\"llc_bytes\":%llu,\"llc_fallback\":%d,\"start_locked_mib\":%ld",
            st->workers, st->per_mib, st->total_mib, st->start_mib, st->locked_mib, st->huge_pct, st->lock_partial, st->swapped_seen,
            st->pin_failed, st->llc_bytes, st->llc_fallback, st->start_locked_mib);
    fprintf(f, ",\"size_line\":");
    j_str(f, st->size_line);
    fprintf(f, ",\"shrink_line\":");
    j_str(f, st->shrink_line);
    fprintf(f, ",\"resume_line\":");
    j_str(f, st->resume_line);
    fprintf(f, ",\"timings\":");
    j_str(f, st->timings);
    fprintf(f, ",\"timings_changed\":");
    j_str(f, st->timings_changed);
    fprintf(f, ",\"profile_note\":");
    j_str(f, st->profile_note);
    fprintf(f, ",\"live_note\":");
    j_str(f, st->live_note);
    /* totals */
    fprintf(f, ",\"errors\":%lld,\"read_errs\":%lld,\"stored_errs\":%lld,\"distinct\":%lld,\"first_err_ms\":%lld,\"listed\":%d,\"same_bit\":%d,\"bit\":[",
            st->errors, st->read_errs, st->stored_errs, st->distinct_offsets, st->first_err_s < 0 ? -1LL : (long long)(st->first_err_s * 1000.0),
            st->errors_listed, st->same_bit);
    for (b = 0; b < 64; b++) fprintf(f, "%s%llu", b ? "," : "", st->bit[b]);
    fprintf(f, "]");
    /* the kernel's side: machine checks by class, EDAC baseline and deltas */
    fprintf(f, ",\"mce\":[%d,%d,%d,%d],\"mce_line\":", st->mce[0], st->mce[1], st->mce[2], st->mce[3]);
    j_str(f, st->mce_line);
    fprintf(f, ",\"gap_kern\":%d,\"gap_edac\":%d,\"uncompared\":%d", st->gap_kern, st->gap_edac, st->uncompared);
    fprintf(f, ",\"memfail\":%d,\"sigbus\":%d,\"edac_present\":%d,\"edac_rise\":%d,\"edac_lost\":%d,\"edac_unwatched\":%d,\"edac_line\":", st->memfail,
            st->sigbus, st->edac_present, st->edac_rise, st->edac_lost, st->edac_unwatched);
    j_str(f, st->edac_line);
    fprintf(f, ",\"edac\":{\"present\":%d,\"total\":%d,\"mods\":[", c.edac.present, c.edac.total);
    for (i = 0; i < c.edac.n && i < MTEST_EDAC_MAX; i++) {
        fprintf(f, "%s{\"label\":", i ? "," : "");
        j_str(f, c.edac.label[i]);
        fprintf(f, ",\"ce0\":%ld,\"ue0\":%ld,\"ce\":%ld,\"ue\":%ld}", c.edac.ce0[i], c.edac.ue0[i], c.edac.ce[i], c.edac.ue[i]);
    }
    fprintf(f, "]}");
    /* the flags and counters */
    fprintf(f, ",\"errors_checked\":%d,\"log_lost\":%d,\"late_skipped\":%d,\"skipped_steps\":%d,\"stop_first_error\":%d,\"stopped\":%d,"
               "\"oom_killed\":%d,\"child_sig\":%d,\"hangs\":%d,\"crashes_untied\":%d,\"stops_untied\":%d,\"mem_unreadable\":%d,"
               "\"nonresident\":%d,\"dimm_temp_max_c\":%d,\"resumed\":%d",
            st->errors_checked, st->log_lost, st->late_skipped, st->skipped_steps, st->stop_first_error, st->stopped, st->oom_killed,
            st->child_sig, st->hangs, st->crashes_untied, st->stops_untied, st->mem_unreadable, st->nonresident, st->dimm_temp_max_c,
            st->resumed);
    /* per row: state, error totals, aborts, and per cycle the counts of the last MTEST_CYCLES_KEPT cycles only */
    first = g.cyc_begun > MTEST_CYCLES_KEPT ? g.cyc_begun - MTEST_CYCLES_KEPT : 0;
    fprintf(f, ",\"cyc_begun\":%d,\"rows\":[", g.cyc_begun);
    for (i = 0; i < st->nrows; i++) {
        const mtest_row *r = &st->row[i];
        fprintf(f, "%s\n{\"seq\":%d,\"step\":%d,\"test\":%d,\"state\":%d,\"aborts\":%d,\"unsure\":%d,\"rounded_up\":%d,\"errors\":%lld,"
                   "\"read_errs\":%lld,\"stored_errs\":%lld,\"why\":", i ? "," : "", r->seq, r->step, r->test, r->state, r->aborts, r->unsure,
                r->rounded_up, r->errors, r->read_errs, r->stored_errs);
        j_str(f, r->why);
        fprintf(f, ",\"cyc\":[");
        for (k = first; k < g.cyc_begun; k++) fprintf(f, "%s%lld", k > first ? "," : "", g.cyc[i][k % MTEST_CYCLES_KEPT]);
        fprintf(f, "]}");
    }
    /* the first 256 error records */
    fprintf(f, "],\"errs\":[");
    for (i = 0; i < g.nerr && i < MTEST_REC_ERRS; i++) {
        const mtest_err *e = &g.err[i];
        fprintf(f, "%s\n{\"step\":%d,\"seq\":%d,\"cycle\":%d,\"pass\":%d,\"worker\":%d,\"cpu\":%d,\"kind\":%d,\"test\":%d,\"offset\":%llu,"
                   "\"vaddr\":%llu,\"read\":%llu,\"expect\":%llu}", i ? "," : "", e->step, e->seq, e->cycle, e->pass, e->worker, e->cpu, e->kind,
                e->test, e->offset, e->vaddr, e->read, e->expect);
    }
    fprintf(f, "]}\n");
    pthread_mutex_unlock(&g_mu);
    if (fclose(f) || !buf) { free(buf); return NULL; }
    return buf;
}

static int record_write(const char *state, char *err, size_t en)
{
    char path[600], *buf = record_body(state);
    int rc;
    if (!buf) { if (err) snprintf(err, en, "out of memory"); return -1; }
    rc = rr_write_synced(rr_state_path(path, sizeof path, REC_NAME, 1), buf);
    if (rc == -1 && err) snprintf(err, en, "%s", strerror(errno));
    free(buf);
    return rc == -1 ? -1 : 0;   /* -2: in place, only the folder sync failed */
}

static double rec_t_last;   /* controller thread: when the record was last written */

static int record_now(const char *state)
{
    rec_t_last = now_s();
    return record_write(state, NULL, 0);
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
    rr_state_path(path, sizeof path, REC_NAME, 0);
    if ((buf = record_body(state)) && (fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC | O_NOFOLLOW)) >= 0) {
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
    if (p->lock && !o->no_lock && !getrlimit(RLIMIT_MEMLOCK, &rl) && rl.rlim_cur != RLIM_INFINITY &&
        rl.rlim_cur < (rlim_t)sz->total_mib << 20)   /* mlock is limited by the soft limit (nothing here raises it) */
        WARN("The area can't be fully locked: the lock limit is %lu MB and the test needs %ld MB. Linux may move parts of it to swap; "
             "those parts aren't tested. Raise the lock limit (/etc/security/limits.d) or close programs.",
             (unsigned long)(rl.rlim_cur >> 20), sz->total_mib);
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
    if (t_us > 0 && t_us < c.run_us && c.gap_row >= 0) return c.gap_row;   /* a line from the time SRS was down: the step that was cut */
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
    c.kern_seen_us = kern_now_us();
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
    g.st.locked_mib = (long)m->u.shrunk.locked_mib;   /* the areas kept (F1: never the start's lock over the reduced area) */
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
    /* the first error of each step is on the disk at once; after that at most once a second while errors arrive (pump) */
    if (!ce.step_err_seen) { ce.step_err_seen = 1; if (record_now("running") < 0) record_fail_end(); }
    else c.err_dirty = 1;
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
    long swap_pre = 0;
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
        g.st.locked_mib = (long)m->u.ready.locked_mib;
        if (!g.st.start_mib) { g.st.start_mib = g.st.total_mib; g.st.start_locked_mib = g.st.locked_mib; }
        g.st.lock_partial = g.st.lock_partial || m->u.ready.lock_partial || g.st.locked_mib < g.st.total_mib;   /* worst of the run so far */
        /* VmSwap during the set-up: each granule is locked before its first touch, so with the whole area locked those
           pages were SRS's own (stacks, heap, library data), not the area's; otherwise they may have been the area's */
        if (ce.swap_pre_kb > 0 && g.st.lock_partial && !g.st.swapped_seen) { g.st.swapped_seen = 1; swap_pre = ce.swap_pre_kb; }
        ce.swap_pre_kb = 0;
        g.st.huge_pct = m->u.ready.huge_pct;
        if (m->u.ready.pin_failed > g.st.pin_failed) g.st.pin_failed = m->u.ready.pin_failed;
        if (g.st.resumed && g.st.start_mib > 0 && g.st.total_mib < g.st.start_mib && !g.st.resume_line[0]) {
            char a[32], b[32];
            size_text(a, sizeof a, g.st.total_mib);
            size_text(b, sizeof b, g.st.start_mib);
            snprintf(g.st.resume_line, sizeof g.st.resume_line, "continued with %s (the run started with %s)", a, b);
        }
        g.st.llc_bytes = m->u.ready.llc_bytes;
        if (m->u.ready.llc_fallback) g.st.llc_fallback = 1;
        pthread_mutex_unlock(&g_mu);
        if (m->u.ready.why[0]) mlog("%s", m->u.ready.why);
        if (swap_pre > 0) mlog("Linux moved %ld KB of the memory test's memory to swap during setup. The test area is not fully locked in RAM, so that part of it may not be tested", swap_pre);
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
            unsigned long long lo = 0; int have = 0;
            for (i = 0; i < ce.n; i++)
                if (ce.wd.st[i] != MTW_OFF && ce.wd.st[i] != MTW_GONE) { if (!have || ce.done[i] < lo) lo = ce.done[i]; have = 1; }
            pthread_mutex_lock(&g_mu);
            if (any) g.st.cur_pct = pct;
            g.st.pass = (long long)lo;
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
                g.st.locked_mib -= (long)m->u.sigbus.locked_mib;   /* the lock goes with the area */
                if (g.st.locked_mib < 0) g.st.locked_mib = 0;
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
/* chain D's note about live CPU settings (IR-13): the last non-empty value is kept (the session may end during the run) */
static void note_sample(void)
{
    const char *t;
    if (!ctune_live_note) return;   /* weak: D has not merged */
    t = ctune_live_note();
    if (!t || !t[0]) return;
    pthread_mutex_lock(&g_mu);
    snprintf(g.st.live_note, sizeof g.st.live_note, "%s", t);
    pthread_mutex_unlock(&g_mu);
}

/* F2 (owner's run 2026-12-07 06:47): VmSwap is the whole engine process. Its stacks, heap and library data are not locked
   and go to swap when the desktop is short of memory; locked pages cannot. So VmSwap counts as the area's only while the
   kernel does not confirm the whole live area locked: the READY lock was full (lock_partial 0, worst of the run) and VmLck
   covers every area still tested (while a give-back is pending, the areas it keeps: the engine may have dropped the others
   already). VmLck short or missing, a partial lock, NOLOCK or no lock at all: counted, as before (fail-closed). Before
   READY the amount waits for READY's lock state (take_record). The engine's mincore count at a step end stays as it is. */
static void swap_sample(long swap_kb, long lck_kb)
{
    long need_kb = 0;
    int w, keep, own;
    if (!ce.ready) { if (swap_kb > ce.swap_pre_kb) ce.swap_pre_kb = swap_kb; return; }
    keep = ce.shrink_pending ? ce.shrink_keep : ce.n;
    for (w = 0; w < keep && w < MTEST_MAX_WORKERS; w++) if (ce.live[w]) need_kb += ce.per_mib * 1024;
    pthread_mutex_lock(&g_mu);
    own = !g.st.lock_partial && lck_kb >= need_kb;
    if (own || g.st.swapped_seen) {
        pthread_mutex_unlock(&g_mu);
        if (own && !ce.own_swap_noted) {
            ce.own_swap_noted = 1;
            mlog("Linux moved %ld KB of SRS's own working memory to swap. This does not affect the result: all of the memory being tested is locked in RAM", swap_kb);
        }
        return;
    }
    g.st.swapped_seen = 1;
    pthread_mutex_unlock(&g_mu);
    mlog("Linux moved %ld KB of the test area to swap, because the area is not fully locked in RAM. That part is not tested", swap_kb);
}

static void sample_1s(void)
{
    long avail, swap = 0, lck = 0;
    double psi = 0;
    int temp, act;
    if (ce.up && ce.ready && !ce.dead && !ce.shrink_pending && !stopping()) {
        avail = mtest_memavail_mib();
        if (mtest_psi_full10(&psi)) {
            psi = 0;
            if (!c.psi_noted) { c.psi_noted = 1; mlog("Memory pressure (PSI) cannot be read on this kernel, so the desktop safety net works without it. Free memory is still watched."); }
        }
        act = mtest_guard(&c.guard, avail, psi, ce.per_mib);
        pthread_mutex_lock(&g_mu);
        g.st.mem_unreadable = c.mem_unread_base + c.guard.unreadable_seen;   /* a Resume adds to what the run had */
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
    if (ce.up && ce.pid > 0 && !mtest_child_mem(ce.pid, &swap, &lck, NULL) && swap > 0) swap_sample(swap, lck);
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
    if (t - c.t5 >= 5.0) { c.t5 = t; edac_check(); note_sample(); }
    if (c.err_dirty && ce.stepping && t - rec_t_last >= 1.0) {   /* errors keep arriving: the record follows, at most once a second */
        c.err_dirty = 0;
        if (record_now("running") < 0) record_fail_end();
    }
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
            if (!strncmp(ce.fail_why, "stopped to protect the desktop", 30)) snprintf(w2, sizeof w2, "%s", ce.fail_why);   /* the floor (I-1): orange, as the guard's */
            else snprintf(w2, sizeof w2, "the test could not start: %s", ce.fail_why);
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
    if (prev != MTR_FAIL && prev != MTR_CRASH) g.st.row[ri].state = MTR_RUN;   /* a failed or crashed row stays so, in every cycle */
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
    c.ran = 1;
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
    ce.step_err_seen = 0;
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

/* "tRFC 500 -> 560": the timings of a Resume against those of the start. Both lines are "CL30 tRCD38 tRP38 tRAS96 tRFC 560
   (DDR5-6000)": a field is its name and number (a name alone is joined with the number after it); "" when nothing differs */
typedef struct { char name[16], val[24]; } tfield;
static int timings_fields(const char *line, tfield *f, int max)
{
    char t[200], *tok, *save = NULL, pend[16] = "";
    int n = 0;
    snprintf(t, sizeof t, "%s", line);
    for (tok = strtok_r(t, " ", &save); tok && n < max; tok = strtok_r(NULL, " ", &save)) {
        size_t nl = strcspn(tok, "0123456789");
        if (tok[0] == '(') {
            snprintf(f[n].name, sizeof f[n].name, "speed");
            snprintf(f[n].val, sizeof f[n].val, "%.*s", (int)strcspn(tok + 1, ")"), tok + 1);
            n++;
        } else if (tok[nl] == 0) snprintf(pend, sizeof pend, "%.15s", tok);   /* a name; its number is the next token */
        else if (nl == 0 && pend[0]) { snprintf(f[n].name, sizeof f[n].name, "%s", pend); snprintf(f[n].val, sizeof f[n].val, "%.23s", tok); pend[0] = 0; n++; }
        else { snprintf(f[n].name, sizeof f[n].name, "%.*s", (int)(nl < 15 ? nl : 15), tok); snprintf(f[n].val, sizeof f[n].val, "%.23s", tok + nl); n++; }
    }
    return n;
}

static void timings_diff(const char *old, const char *now, char *out, size_t n)
{
    tfield a[16], b[16];
    int na, nb, i, j, k = 0;
    char list[200] = "";
    out[0] = 0;
    if (!old[0] || !now[0] || !strcmp(old, now)) return;
    na = timings_fields(old, a, 16);
    nb = timings_fields(now, b, 16);
    for (i = 0; i < na; i++)
        for (j = 0; j < nb; j++)
            if (!strcmp(a[i].name, b[j].name) && strcmp(a[i].val, b[j].val)) {
                snprintf(list + strlen(list), sizeof list - strlen(list), "%s%s %s -> %s", k ? ", " : "", a[i].name, a[i].val, b[j].val);
                k++;
            }
    if (k) snprintf(out, n, "timings changed since the run began: %s", list);
    else snprintf(out, n, "timings changed since the run began (%s -> %s)", old, now);
}

/* A Resume on the same boot: the kernel log for the time SRS was down (from the record's last read to now). Everything
   in it is read at once; the ring must reach back to that time (its oldest line is not newer), else the lines in between
   are gone and the run says so. Test hook (SRS_TESTING=1): SRS_TEST_MEMTEST_GAPKMSG=<file>, else SRS_TEST_CYCLER_KMSG. */
static void gap_read(void)
{
    const char *h = testing() ? getenv("SRS_TEST_MEMTEST_GAPKMSG") : NULL, *t = testing() ? getenv("SRS_TEST_CYCLER_KMSG") : NULL;
    const char *path = h ? h : t ? t : "/dev/kmsg";
    size_t cap = 8u << 20, n = 0, fl = 0;
    char *buf, *filt, rec[8192 + 2], *l, *save = NULL;
    long long from = g.gap_from_us, first = -1, ts = 0;
    int fd, keep = 0, nmf = 0, wrapped = 0;
    mtest_mce_sample s;
    if (from <= 0 || (fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0) goto lost;
    buf = malloc(cap + 1);
    filt = malloc(cap + 1);
    if (!buf || !filt) { free(buf); free(filt); close(fd); goto lost; }
    for (;;) {
        ssize_t k = read(fd, rec, 8192);
        if (k < 0 && errno == EPIPE) continue;   /* a record was overwritten while we read: the next one follows */
        if (k <= 0 || n + (size_t)k + 2 > cap) break;
        memcpy(buf + n, rec, (size_t)k);
        n += (size_t)k;
        if (buf[n - 1] != '\n') buf[n++] = '\n';
    }
    close(fd);
    buf[n] = 0;
    memset(&s, 0, sizeof s);
    for (l = strtok_r(buf, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        if (*l >= '0' && *l <= '9') {   /* a record's first line: pri,seq,ts,flags;text */
            const char *a = strchr(l, ','), *b = a ? strchr(a + 1, ',') : NULL;
            if (b) { ts = strtoll(b + 1, NULL, 10); if (first < 0) first = ts; keep = ts >= from; }
            else keep = 0;
            if (keep && strstr(l, "Memory failure: 0x") && nmf < 32) {
                const char *m = strstr(l, "Memory failure: 0x");
                s.pfn[nmf] = strtoull(m + 16, NULL, 16);
                s.t_us[nmf++] = ts;
            }
        }
        if (keep && fl + strlen(l) + 2 < cap) fl += (size_t)snprintf(filt + fl, cap - fl, "%s\n", l);
    }
    free(buf);
    wrapped = first < 0 || first > from;   /* an empty ring proves nothing; a ring that starts after the record lost the lines between */
    if (fl) s.nev = mce_parse_text(filt, s.ev, (int)(sizeof s.ev / sizeof *s.ev));
    s.nmf = nmf;
    free(filt);
    if (s.nev || s.nmf) take_mce(&s);
    if (!wrapped) return;
lost:
    pthread_mutex_lock(&g_mu);
    g.st.gap_kern = 1;
    pthread_mutex_unlock(&g_mu);
    mlog("Machine checks were not watched while SRS was down: the kernel log for that time could not be read back");
}

static void *ctl_main(void *arg)
{
    sigset_t sp, old;
    char mwhy[160] = "", tl[200] = "", tchg[240] = "";
    int cyc0, ri, completed = 0, nrows, resumed;
    struct timespec zero = { 0, 0 };
    (void)arg;
    sigemptyset(&sp);
    sigaddset(&sp, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &sp, &old);   /* a dead engine gives EPIPE here, never a SIGPIPE that ends SRS */
    /* 3. the kernel log and the EDAC baseline */
    c.mw = mce_open(mwhy, sizeof mwhy);
    c.run_us = kern_now_us();
    if (g.gap_kind == MT_REC_ABORTED) gap_read();
    c.kern_seen_us = c.run_us;
    if (!c.edac_pre) mtest_edac_read(&c.edac, 1);   /* a Resume on the same boot goes on from the run's own baseline */
    else mtest_edac_read(&c.edac, 0);
    mtest_timings_line(tl, sizeof tl);
    pthread_mutex_lock(&g_mu);
    resumed = g.st.resumed;
    /* a Resume merges worst-of: what the run had already found or could not check stays */
    g.st.errors_checked = c.mw != NULL && (!resumed || g.st.errors_checked);
    g.st.edac_present = c.edac.present || (resumed && g.st.edac_present);
    if (c.edac.total > c.edac.n && c.edac.total - c.edac.n > g.st.edac_unwatched) g.st.edac_unwatched = c.edac.total - c.edac.n;
    if (!(resumed && (g.st.edac_rise || g.st.edac_lost)))
        snprintf(g.st.edac_line, sizeof g.st.edac_line, "%s", c.edac.present ? "EDAC: no change" : "EDAC: not present (memory without ECC)");
    if (resumed && g.st.timings[0]) {
        timings_diff(g.st.timings, tl, g.st.timings_changed, sizeof g.st.timings_changed);
        snprintf(tchg, sizeof tchg, "%s", g.st.timings_changed);
    } else snprintf(g.st.timings, sizeof g.st.timings, "%s", tl);
    if (!strncmp(g.st.mce_line, "the error came from CPU core", 28)) snprintf(c.core_line, sizeof c.core_line, "%s", g.st.mce_line);
    nrows = g.st.nrows;
    pthread_mutex_unlock(&g_mu);
    if (tchg[0]) mlog("%s", tchg);
    note_sample();
    if (!c.mw) mlog("Machine-check errors cannot be checked: %s", mwhy[0] ? mwhy : "the kernel log cannot be read");
    edac_lost_note();   /* a counter already unreadable at the start */
    if (g.st.edac_unwatched) mlog("EDAC: %d of %d modules are watched; %d are not", c.edac.n, c.edac.total, g.st.edac_unwatched);
    c.t1 = c.t5 = now_s();
    sample_1s();
    if (g.st.dimm_temp_c > 70) mlog("The DIMMs are at %d C at the start (above 70 C)", g.st.dimm_temp_c);
    /* 4. the engine (a Resume with only the wait for late errors left needs none) */
    if (g.late_only) completed = 1;
    else if (!eng_up(0)) {
        /* 5. the sequence (a Resume begins at its own cycle and entry; the counts of that cycle so far are kept) */
        for (cyc0 = g.start_cyc; !stopping() && (g.cycles == 0 || cyc0 < g.cycles); cyc0++) {
            int resumed_cycle = cyc0 == g.start_cyc && g.st.resumed, r0 = resumed_cycle ? g.start_row : 0;
            pthread_mutex_lock(&g_mu);
            g.st.cycle = cyc0 + 1;
            g.cyc_begun = cyc0 + 1;
            if (!resumed_cycle) {
                for (ri = 0; ri < nrows; ri++) g.cyc[ri][cyc0 % MTEST_CYCLES_KEPT] = 0;
                g.st.last_seq = -1;
            }
            pthread_mutex_unlock(&g_mu);
            mlog("Cycle %d%s", cyc0 + 1, g.cycles ? "" : " (until Stop)");
            for (ri = r0; ri < nrows && !stopping(); ri++) {
                c.ran = 0;
                if (run_entry(ri, cyc0)) break;
                pthread_mutex_lock(&g_mu);
                g.st.last_seq = ri;   /* this entry is done: a record from now on says "between steps" */
                pthread_mutex_unlock(&g_mu);
                if (c.ran && !stopping() && record_now("running") < 0) { record_fail_end(); break; }
            }
            if (stopping()) break;
            if (g.cycles && cyc0 + 1 == g.cycles) completed = 1;
        }
    }
    /* 6. let the engine go, then wait for late errors */
    if (ce.pid > 0) eng_down();
    if (completed && !stopping()) late_wait();
    finish(completed);
    while (sigtimedwait(&sp, NULL, &zero) > 0) { }   /* drop a SIGPIPE that may be pending on this thread */
    return NULL;
}

/* ======================================================================
 * reading the record, Resume's plan
 * ====================================================================== */
typedef struct {
    mtest_status st;                       /* as written (raw: nothing applied) */
    mtest_opts opt;
    char engine[40];
    long long kern_us;                     /* the kernel log was read up to here when the record was written */
    int kind;                              /* MT_REC_* */
    int nerr; mtest_err err[MTEST_REC_ERRS];
    int cyc_begun; long long cyc[MTEST_MAX_ROWS][MTEST_CYCLES_KEPT];   /* the ring, as g.cyc */
    mtest_edac edac;
    int pkind; char pname[160], psrc[512]; unsigned long long phash; char *ptext; size_t plen;
} rec_t;

static void rec_free(rec_t *r) { if (r) { free(r->ptext); r->ptext = NULL; } }

/* the record's text; *owner = the file's owner (a symlink is never followed, as the writer never does) */
static char *slurp_record(uid_t *owner)
{
    char path[600], *buf;
    struct stat sb;
    FILE *f;
    int fd;
    size_t n;
    rr_state_path(path, sizeof path, REC_NAME, 0);
    if ((fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC)) < 0) return NULL;
    if (fstat(fd, &sb) || !S_ISREG(sb.st_mode) || sb.st_size <= 0 || sb.st_size > REC_MAX_BYTES || !(f = fdopen(fd, "r"))) { close(fd); return NULL; }
    *owner = sb.st_uid;
    buf = malloc((size_t)sb.st_size + 1);
    n = buf ? fread(buf, 1, (size_t)sb.st_size, f) : 0;
    fclose(f);
    if (buf) buf[n] = 0;
    return buf;
}

/* a record that is not a result of this PC's: damaged, or another PC's or user's. It is shown as that, never as a pass */
static void rec_special(rec_t *r, int kind, const char *why)
{
    mtest_status *st = &r->st;
    r->kind = kind;
    st->rec_kind = kind;
    st->phase = 3;
    st->running = 0;
    st->cur_seq = -1;
    st->last_seq = -1;
    st->errors_checked = 1;
    snprintf(st->status, sizeof st->status, "%s", why);
}

#define DAMAGED_WHY "The run record is damaged (it is cut off or does not match its profile): it is not shown as a result and can't be resumed. Start the test again."
#define FOREIGN_WHY "The run record in this folder was written by another PC or user: it is not shown as this PC's result and can't be resumed."

/* the record as it is on the disk. 1 = there is one (format 1), filled; 0 = none, or not one this SRS wrote. run_locked = the
   caller holds memtest.lock itself (Resume); otherwise the record is read under a shared hold on it, so no run can start
   between "nobody holds the lock" and the reading */
static int record_load(rec_t *r, int run_locked)
{
    char state[32], ruuid[64] = "", rbt[32] = "", *buf;
    const char *rows, *errs, *mods, *pv;
    int i, k, own, live = 0, sfd = -1;
    uid_t owner = 0;
    mtest_status *st = &r->st;
    memset(r, 0, sizeof *r);
    pthread_mutex_lock(&g_mu);
    own = g.have_lock;
    pthread_mutex_unlock(&g_mu);
    if (!run_locked) {
        if (own) live = 1;
        else sfd = rr_lock_share(LOCK_NAME, &live);
    }
    buf = slurp_record(&owner);
    if (sfd >= 0) { flock(sfd, LOCK_UN); close(sfd); }
    if (!buf) return 0;
    {   /* the whole document must be well formed: a cut-off record would otherwise load with the rows it lost missing */
        const char *e = tj_skip(tj_ws(buf), 0);
        if (!e || *tj_ws(e)) { free(buf); rec_special(r, MT_REC_DAMAGED, DAMAGED_WHY); return 1; }
    }
    if (jl(buf, "srs_memtest", 0) != 1 || jl(buf, "format", 0) != 1 || !tj_text(tj_key(buf, "state"), state, sizeof state)) { free(buf); return 0; }
    if (!strcmp(state, "done")) k = MT_REC_DONE;
    else if (!strcmp(state, "stopped")) k = MT_REC_STOPPED;
    else if (!strcmp(state, "running")) {
        jtxt(buf, "boot_id", ruuid, sizeof ruuid);
        jtxt(buf, "btime", rbt, sizeof rbt);
        switch (live ? -1 : rr_boot_kind(ruuid, rbt)) {   /* live: its owner is alive, not a crash */
        case -1: k = MT_REC_LIVE; break;
        case RR_SAME: k = MT_REC_ABORTED; break;
        case RR_OTHER: k = MT_REC_CRASH; break;
        default: k = MT_REC_UNSURE; break;
        }
    } else { free(buf); return 0; }
    {   /* another PC's or user's record (a shared or synced state folder, a file left by sudo): never this PC's result */
        unsigned long long mine = machine_hash(), theirs = jul(buf, "machine", 0);
        long long ruid = jl(buf, "uid", -1);
        if ((mine && theirs && mine != theirs) || (ruid >= 0 && ruid != (long long)geteuid()) || owner != geteuid()) {
            free(buf);
            rec_special(r, MT_REC_FOREIGN, FOREIGN_WHY);
            return 1;
        }
    }
    r->kind = k;
    jtxt(buf, "engine", r->engine, sizeof r->engine);
    jtxt(buf, "cpu", st->cpu, sizeof st->cpu);
    st->ram_mib = (long)jl(buf, "ram_mib", -1);
    st->dimms = (int)jl(buf, "dimms", -1);
    pv = tj_key(buf, "profile");
    r->pkind = (int)jclamp(pv, "kind", MTK_SRS, 0, 2);
    r->phash = jul(pv, "hash", 0);
    jtxt(pv, "name", r->pname, sizeof r->pname);
    jtxt(pv, "source", r->psrc, sizeof r->psrc);
    r->ptext = j_decode(tj_key(pv, "text"), &r->plen);
    pv = tj_key(buf, "opts");
    r->opt.cycles = (int)jclamp(pv, "cycles", -1, -1, 9999);
    r->opt.time_pct = (int)jclamp(pv, "time_pct", -1, -1, 10000);
    r->opt.workers = (int)jclamp(pv, "workers", -1, -1, MTEST_MAX_WORKERS);
    r->opt.total_mib = (long)jclamp(pv, "total_mib", 0, 0, 1L << 30);
    r->opt.per_worker_mib = (long)jclamp(pv, "per_worker_mib", 0, 0, 1L << 30);
    r->opt.headroom_mib = (long)jclamp(pv, "headroom_mib", 0, 0, 1L << 30);
    r->opt.stop_on_error = jl(pv, "stop_on_error", 0) != 0;
    r->opt.no_lock = jl(pv, "no_lock", 0) != 0;
    r->opt.leave_one = jl(pv, "leave_one", 0) != 0;
    r->opt.skip_late = jl(pv, "skip_late", 0) != 0;
    snprintf(st->profile_name, sizeof st->profile_name, "%s", r->pname);
    snprintf(st->profile_src, sizeof st->profile_src, "%s", r->psrc);
    st->profile_kind = r->pkind;
    st->phase = (int)jclamp(buf, "phase", 0, 0, 3);
    st->cycle = (int)jclamp(buf, "cycle", 0, 0, 9999);
    st->cycles = (int)jclamp(buf, "cycles", 0, 0, 9999);
    st->cur_seq = (int)jclamp(buf, "seq", -1, -1, MTEST_MAX_ROWS);
    st->last_seq = (int)jclamp(buf, "last_seq", -1, -1, MTEST_MAX_ROWS);
    st->pass = jl(buf, "pass", 0);
    st->elapsed_ms = jl(buf, "elapsed_ms", 0);
    st->elapsed_s = (double)st->elapsed_ms / 1000.0;
    st->workers = (int)jclamp(buf, "workers", 0, 0, MTEST_MAX_WORKERS);
    st->per_mib = (long)jl(buf, "per_mib", 0);
    st->total_mib = (long)jl(buf, "total_mib", 0);
    st->start_mib = (long)jl(buf, "start_mib", 0);
    st->locked_mib = (long)jl(buf, "locked_mib", 0);
    st->start_locked_mib = (long)jl(buf, "start_locked_mib", 0);
    if (st->locked_mib > st->total_mib) {   /* a 3.99.2 record after a give-back (F1): its figure was the start's lock */
        if (!st->start_locked_mib) st->start_locked_mib = st->locked_mib;
        st->locked_mib = st->total_mib;     /* at most the area; lock_partial still says when it was not all locked */
    }
    st->huge_pct = (int)jl(buf, "huge_pct", 0);
    st->lock_partial = jl(buf, "lock_partial", 0) != 0;
    st->swapped_seen = jl(buf, "swapped_seen", 0) != 0;
    st->pin_failed = (int)jl(buf, "pin_failed", 0);
    st->llc_bytes = jul(buf, "llc_bytes", 0);
    st->llc_fallback = jl(buf, "llc_fallback", 0) != 0;
    jtxt(buf, "size_line", st->size_line, sizeof st->size_line);
    jtxt(buf, "shrink_line", st->shrink_line, sizeof st->shrink_line);
    jtxt(buf, "resume_line", st->resume_line, sizeof st->resume_line);
    jtxt(buf, "timings", st->timings, sizeof st->timings);
    jtxt(buf, "timings_changed", st->timings_changed, sizeof st->timings_changed);
    jtxt(buf, "profile_note", st->profile_note, sizeof st->profile_note);
    jtxt(buf, "live_note", st->live_note, sizeof st->live_note);
    jtxt(buf, "end_why", st->end_why, sizeof st->end_why);
    st->errors = jl(buf, "errors", 0);
    st->read_errs = jl(buf, "read_errs", 0);
    st->stored_errs = jl(buf, "stored_errs", 0);
    st->distinct_offsets = jl(buf, "distinct", 0);
    st->first_err_s = jl(buf, "first_err_ms", -1) < 0 ? -1 : (double)jl(buf, "first_err_ms", -1) / 1000.0;
    st->errors_listed = (int)jl(buf, "listed", 0);
    st->same_bit = jl(buf, "same_bit", 0) != 0;
    mods = tj_key(buf, "bit");
    for (i = 0; i < 64; i++) {
        const char *e = tj_at(mods, i);
        char *x;
        if (!e) break;
        e = tj_ws(e);
        st->bit[i] = strtoull(e, &x, 10);
    }
    mods = tj_key(buf, "mce");
    for (i = 0; i < 4; i++) { int v; st->mce[i] = tj_num(tj_at(mods, i), &v) ? v : 0; }
    jtxt(buf, "mce_line", st->mce_line, sizeof st->mce_line);
    st->memfail = (int)jl(buf, "memfail", 0);
    st->sigbus = (int)jl(buf, "sigbus", 0);
    st->edac_present = jl(buf, "edac_present", 0) != 0;
    st->edac_rise = jl(buf, "edac_rise", 0) != 0;
    st->edac_lost = jl(buf, "edac_lost", 0) != 0;
    st->edac_unwatched = (int)jl(buf, "edac_unwatched", 0);
    jtxt(buf, "edac_line", st->edac_line, sizeof st->edac_line);
    pv = tj_key(buf, "edac");
    r->edac.present = jl(pv, "present", 0) != 0;
    r->edac.total = (int)jclamp(pv, "total", 0, 0, 1 << 20);
    mods = tj_key(pv, "mods");
    for (i = 0; i < MTEST_EDAC_MAX; i++) {
        const char *m = tj_at(mods, i);
        if (!m) break;
        jtxt(m, "label", r->edac.label[i], sizeof r->edac.label[i]);
        r->edac.ce0[i] = (long)jl(m, "ce0", 0); r->edac.ue0[i] = (long)jl(m, "ue0", 0);
        r->edac.ce[i] = (long)jl(m, "ce", 0); r->edac.ue[i] = (long)jl(m, "ue", 0);
    }
    r->edac.n = i;
    st->errors_checked = jl(buf, "errors_checked", 0) != 0;
    st->log_lost = jl(buf, "log_lost", 0) != 0;
    st->late_skipped = jl(buf, "late_skipped", 0) != 0;
    st->skipped_steps = (int)jl(buf, "skipped_steps", 0);
    st->stop_first_error = jl(buf, "stop_first_error", 0) != 0;
    st->stopped = jl(buf, "stopped", 0) != 0;
    st->oom_killed = jl(buf, "oom_killed", 0) != 0;
    st->child_sig = (int)jl(buf, "child_sig", 0);
    st->hangs = (int)jl(buf, "hangs", 0);
    st->crashes_untied = (int)jclamp(buf, "crashes_untied", 0, 0, 1 << 20);
    st->stops_untied = (int)jclamp(buf, "stops_untied", 0, 0, 1 << 20);
    st->mem_unreadable = (int)jl(buf, "mem_unreadable", 0);
    st->gap_kern = jl(buf, "gap_kern", 0) != 0;
    st->gap_edac = jl(buf, "gap_edac", 0) != 0;
    st->uncompared = jl(buf, "uncompared", 0) != 0;
    r->kern_us = jl(buf, "kern_us", 0);
    st->nonresident = (int)jl(buf, "nonresident", 0);
    st->dimm_temp_max_c = (int)jl(buf, "dimm_temp_max_c", -1);
    st->resumed = jl(buf, "resumed", 0) != 0;
    st->dimm_temp_c = -1;
    st->rec_kind = k;
    st->rec_own = k == MT_REC_LIVE && own;
    r->cyc_begun = (int)jclamp(buf, "cyc_begun", 0, 0, 9999);
    rows = tj_key(buf, "rows");
    for (i = 0; i < MTEST_MAX_ROWS; i++) {
        const char *w = tj_at(rows, i), *cy;
        mtest_row *row = &st->row[i];
        int first, n, j;
        if (!w) break;
        row->seq = i;
        row->step = (int)jclamp(w, "step", 0, 0, MTP_MAX_STEPS);
        row->test = (int)jclamp(w, "test", MT_NONE, MT_NONE, MT_NTESTS - 1);
        row->state = (int)jclamp(w, "state", MTR_WAIT, MTR_WAIT, MTR_CRASH);
        row->aborts = (int)jclamp(w, "aborts", 0, 0, 1 << 20);
        row->unsure = jl(w, "unsure", 0) != 0;
        row->rounded_up = jl(w, "rounded_up", 0) != 0;
        row->errors = jl(w, "errors", 0);
        row->read_errs = jl(w, "read_errs", 0);
        row->stored_errs = jl(w, "stored_errs", 0);
        jtxt(w, "why", row->why, sizeof row->why);
        cy = tj_key(w, "cyc");
        first = r->cyc_begun > MTEST_CYCLES_KEPT ? r->cyc_begun - MTEST_CYCLES_KEPT : 0;
        n = r->cyc_begun - first;
        for (j = 0; j < n; j++) {
            const char *e = tj_at(cy, j);
            char *x;
            if (!e) break;
            e = tj_ws(e);
            r->cyc[i][(first + j) % MTEST_CYCLES_KEPT] = strtoll(e, &x, 10);
        }
    }
    st->nrows = i;
    errs = tj_key(buf, "errs");
    for (i = 0; i < MTEST_REC_ERRS; i++) {
        const char *w = tj_at(errs, i);
        mtest_err *e = &r->err[i];
        if (!w) break;
        e->step = (int)jl(w, "step", 0); e->seq = (int)jl(w, "seq", 0); e->cycle = (int)jl(w, "cycle", 0); e->pass = (int)jl(w, "pass", 0);
        e->worker = (int)jl(w, "worker", 0); e->cpu = (int)jl(w, "cpu", 0); e->kind = (int)jl(w, "kind", 0); e->test = (int)jl(w, "test", 0);
        e->offset = jul(w, "offset", 0); e->vaddr = jul(w, "vaddr", 0); e->read = jul(w, "read", 0); e->expect = jul(w, "expect", 0);
    }
    r->nerr = i;
    free(buf);
    (void)k;
    return 1;
}

/* the pure part of Resume (see memtest.h) */
int mtest_resume_plan(mtest_status *st, int kind, int *start_cyc, int *start_row, int *late_only)
{
    int cur = st->cur_seq, nr = st->nrows, i;
    if (kind != MT_REC_CRASH && kind != MT_REC_ABORTED && kind != MT_REC_UNSURE) return -1;
    *late_only = 0;
    *start_cyc = st->cycle > 0 ? st->cycle - 1 : 0;
    *start_row = 0;
    for (i = 0; i < nr; i++)   /* only the recorded step can have been running */
        if (i != cur && st->row[i].state == MTR_RUN) { st->row[i].state = MTR_WAIT; st->row[i].why[0] = 0; }
    if (st->phase == 1 && cur >= 0 && cur < nr) {   /* a step was running: found from the recorded position, not from a row's state */
        mtest_row *r = &st->row[cur];
        if (kind == MT_REC_CRASH) {
            r->state = MTR_CRASH;   /* red for good: no later cycle, no later Resume makes it anything else */
            snprintf(r->why, sizeof r->why, "PC restarted during this test");
            *start_row = cur + 1;
        } else {
            r->aborts++;
            if (kind == MT_REC_UNSURE) r->unsure = 1;
            if (r->aborts >= 2) {
                if (r->state == MTR_FAIL) {   /* it failed already: its reason stays, the second abort is added in front */
                    char t[sizeof r->why];
                    snprintf(t, sizeof t, "SRS itself stopped twice during this test; %s", r->why);
                    snprintf(r->why, sizeof r->why, "%s", t);
                } else if (r->state != MTR_CRASH) {
                    r->state = MTR_FAIL;
                    snprintf(r->why, sizeof r->why, "SRS itself stopped twice during this test");
                }
                *start_row = cur + 1;
            } else {
                if (r->state == MTR_RUN) { r->state = MTR_WAIT; r->why[0] = 0; }   /* a FAIL row stays FAIL while it runs again */
                *start_row = cur;
            }
        }
    } else {   /* no step was under test: the PC (or SRS) went down while setting up, between steps or in the late wait */
        if (kind == MT_REC_CRASH) st->crashes_untied++;
        else st->stops_untied++;
        if (st->phase == 2) { *late_only = 1; *start_row = nr; }
        else *start_row = st->last_seq >= 0 && st->last_seq < nr ? st->last_seq + 1 : 0;
    }
    return 0;
}

static const char *rec_step_name(const rec_t *r, int seq)
{
    return seq >= 0 && seq < r->st.nrows ? test_name(r->st.row[seq].test) : "?";
}

/* the profile embedded in the record: 0 = parsed (hash and text as written), -1 = damaged */
static int rec_profile(const rec_t *r, mtest_profile *p)
{
    char why[200];
    memset(p, 0, sizeof *p);
    if (!r->ptext || !r->plen) return -1;
    if (r->pkind == MTK_TM5 ? mtp_parse_tm5(r->ptext, r->plen, r->psrc, p, why, sizeof why) : mtp_parse_srs(r->ptext, r->plen, r->psrc, p, why, sizeof why)) {
        mtp_free(p);
        return -1;
    }
    p->kind = r->pkind;
    snprintf(p->source, sizeof p->source, "%s", r->psrc);
    if (p->hash != r->phash || p->textlen != r->plen) { mtp_free(p); return -1; }
    return 0;
}

static rec_t g_rep;   /* caller thread only: the record mtest_record_get read last, for the report */
static int g_rep_ok;

int mtest_record_get(mtest_status *st, mtest_profile *p, int *crashed)
{
    rec_t *r = malloc(sizeof *r);
    mtest_status *s;
    int k, i;
    if (!r) return 0;
    if (!record_load(r, 0)) { free(r); return 0; }
    if (r->kind != MT_REC_DAMAGED && r->kind != MT_REC_FOREIGN) {   /* its rows must be the rows of the profile saved in it */
        mtest_profile tp;
        if (!rec_profile(r, &tp)) {
            int bad = r->st.nrows != tp.nseq;
            mtp_free(&tp);
            if (bad) rec_special(r, MT_REC_DAMAGED, DAMAGED_WHY);
        }
    }
    k = r->kind;
    s = &r->st;
    if (crashed) *crashed = k == MT_REC_CRASH || k == MT_REC_ABORTED || k == MT_REC_UNSURE;
    if (k == MT_REC_DAMAGED || k == MT_REC_FOREIGN) {   /* nothing of it is shown but what it is */
        if (p) memset(p, 0, sizeof *p);
        if (st) *st = *s;
        g_rep_ok = 0;
        rec_free(r);
        free(r);
        return 1;
    }
    if (p && rec_profile(r, p)) memset(p, 0, sizeof *p);
    {   /* what the report shows */
        int cur = s->cur_seq, ph = s->phase, in_step = ph == 1 && cur >= 0 && cur < s->nrows;
        char name[120] = "";
        if (in_step) snprintf(name, sizeof name, "step %d (%s, cycle %d)", cur + 1, rec_step_name(r, cur), s->cycle);
        switch (k) {
        case MT_REC_LIVE:
            snprintf(s->status, sizeof s->status, "%s", s->rec_own ? "A memory test is running in this window." : LIVE_WHY);
            break;
        case MT_REC_CRASH:
            if (in_step)
                snprintf(s->status, sizeof s->status, "The last memory test ended while %s was running - probably a crash. During a memory test this usually points to the memory settings, but CPU settings (Curve Optimizer, eCLK) can also cause it.", name);
            else
                snprintf(s->status, sizeof s->status, "The last memory test ended while no step was under test (%s) - probably a crash.",
                         ph == 2 ? "waiting for late errors" : ph == 0 ? "setting up" : "between two steps");
            break;
        case MT_REC_ABORTED:
            if (in_step)
                snprintf(s->status, sizeof s->status, "SRS ended while %s was running, without Stop being pressed (the PC did not restart). Resume "
                         "runs that step again.", name);
            else
                snprintf(s->status, sizeof s->status, "The last memory test ended early: SRS ended without Stop being pressed (the PC did not restart).");
            break;
        case MT_REC_UNSURE:
            if (in_step)
                snprintf(s->status, sizeof s->status, "The last memory test ended while %s was running; SRS can't tell whether the PC "
                         "restarted. Resume runs that step again.", name);
            else
                snprintf(s->status, sizeof s->status, "The last memory test ended early; SRS can't tell whether the PC restarted.");
            break;
        default:
            snprintf(s->status, sizeof s->status, "The last memory test %s%s%s.", k == MT_REC_STOPPED ? "was stopped" : "finished",
                     s->end_why[0] ? ": " : "", s->end_why);
        }
        if (k == MT_REC_CRASH || k == MT_REC_ABORTED || k == MT_REC_UNSURE) {   /* read as a finished, cut-short run: never a pass */
            int sc, sr, lo;
            if (k == MT_REC_CRASH) mtest_resume_plan(s, k, &sc, &sr, &lo);
            else {
                for (i = 0; i < s->nrows; i++)
                    if (s->row[i].state == MTR_RUN) { s->row[i].state = MTR_WAIT; snprintf(s->row[i].why, sizeof s->row[i].why, "stopped before the end of this step"); }
                snprintf(s->end_why, sizeof s->end_why, "SRS ended without Stop being pressed%s", k == MT_REC_UNSURE ? " (can't tell whether the PC restarted)" : "");
                s->stopped = 1;
            }
            s->phase = 3;
            s->cur_seq = -1;
        }
        if (k != MT_REC_LIVE && s->phase != 3) s->phase = 3;
    }
    s->running = 0;
    if (st) *st = *s;
    memcpy(&g_rep, r, sizeof g_rep);
    g_rep.ptext = NULL;   /* the report does not need the text */
    g_rep_ok = 1;
    rec_free(r);
    free(r);
    return 1;
}

void mtest_record_clear(void)
{
    char path[600];
    int own;
    pthread_mutex_lock(&g_mu);
    own = g.have_lock;
    pthread_mutex_unlock(&g_mu);
    if (own) return;   /* the run going here owns its record */
    unlink(rr_state_path(path, sizeof path, REC_NAME, 0));
    g_rep_ok = 0;
}

/* Task 10: the window's Discard / Start over. The same guards as the command line's --discard-record: only a regular file
   of this user is touched (never a link, a directory or another user's file), a LIVE or FOREIGN record is refused with its
   reason, and the run lock is held for the removal so a run that starts meanwhile never loses its fresh record.
   0 = the record is gone (or there was none), -1 = refused or not removed, why says it as a sentence. */
int mtest_record_discard(char *why, size_t n)
{
    mtest_status st;
    struct stat sb;
    char path[700];
    int fd, crashed = 0, have;
    rr_state_path(path, sizeof path, REC_NAME, 0);
    if (lstat(path, &sb) == 0 && (!S_ISREG(sb.st_mode) || sb.st_uid != geteuid())) {
        snprintf(why, n, "Not touched: the run record is not a plain file of this user (%s). Remove it yourself if it is not needed.",
                 S_ISLNK(sb.st_mode) ? "a symbolic link" : !S_ISREG(sb.st_mode) ? "not a regular file" : "owned by another user");
        return -1;
    }
    memset(&st, 0, sizeof st);
    have = mtest_record_get(&st, NULL, &crashed);
    if (!have) { why[0] = 0; return 0; }
    if (st.rec_kind == MT_REC_FOREIGN) { snprintf(why, n, "Not touched: %s", st.status); return -1; }
    if (st.rec_kind == MT_REC_LIVE) { snprintf(why, n, "Not removed: a memory test is running in another SRS window or terminal. Stop it there first."); return -1; }
    if ((fd = rr_lock_take(LOCK_NAME)) < 0) {
        snprintf(why, n, errno == EWOULDBLOCK ? "Not removed: a memory test is running (or has just started) in another SRS window or terminal. Stop it there first."
                                              : "Not removed: the run lock could not be taken (%s).", strerror(errno));
        return -1;
    }
    mtest_record_clear();
    close(fd);
    if (access(path, F_OK) == 0) { snprintf(why, n, "The record could not be removed (%s).", path); return -1; }
    why[0] = 0;
    return 0;
}

/* the report item "memory-test" (sec_tools.c): the last run's record, as the Core Cycler's item does */
void s_memory_test(srs_out *o)
{
    static const int tabs[] = { 160 };
    mtest_status st;
    int crashed = 0;
    memset(&st, 0, sizeof st);
    if (!mtest_record_get(&st, NULL, &crashed) || st.rec_kind == MT_REC_DAMAGED || st.rec_kind == MT_REC_FOREIGN) {
        so_tabs(o, tabs, 1);
        if (st.rec_kind == MT_REC_DAMAGED || st.rec_kind == MT_REC_FOREIGN) so_kv(o, "Status", C_ORANGE, st.status);
        else so_kv(o, "Status", C_ORANGE, "Not run yet");
        so_kv(o, "Run it", C_PURPLE, "Benchmarks & Stress > Memory Test");
        so_kv(o, "Command line", C_PURPLE, "sysreport-search memtest [--profile quick|light|standard|heavy|extreme|FILE] [--cycles N]");
        so_note(o, "Benchmarks are never started by -save; this section shows the last result.");
        return;
    }
    mtest_render(o, &st);
    if (crashed) so_note(o, "Resume it from Benchmarks & Stress > Memory Test, or with sysreport-search memtest --resume.");
}

int mtest_record_errors(mtest_err *out, int from, int max)
{
    int k = 0;
    if (!g_rep_ok) return 0;
    for (; from >= 0 && from < g_rep.nerr && k < max; from++) out[k++] = g_rep.err[from];
    return k;
}

int mtest_record_cycle_errors(int row, long long *out, int max)
{
    int k = 0, first, cy;
    if (!g_rep_ok || row < 0 || row >= g_rep.st.nrows) return 0;
    first = g_rep.cyc_begun > MTEST_CYCLES_KEPT ? g_rep.cyc_begun - MTEST_CYCLES_KEPT : 0;
    for (cy = first; cy < g_rep.cyc_begun && k < max; cy++) out[k++] = g_rep.cyc[row][cy % MTEST_CYCLES_KEPT];
    return k;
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

/* memtest.lock, taken for the whole run: -1 + why when another run holds it or the folder cannot be written */
static int take_lock(char *why, size_t n)
{
    int fd = rr_lock_take(LOCK_NAME);
    if (fd < 0) {
        if (errno == EWOULDBLOCK) snprintf(why, n, LIVE_WHY);
        else snprintf(why, n, "The run record cannot be written (%s), so a crash could not be told apart from a finished run.", strerror(errno));
    }
    return fd;
}

/* The run's state and the controller thread; the lock fd is held and is closed on a failure. rec = the record being resumed
   (its status already through mtest_resume_plan), NULL for a start; sz / cpus are NULL / 0 for a Resume that has only the late
   wait left. Both come through here, so a resumed run is initialised exactly as a started one. 0 = running, -1 + why. */
static int launch(const mtest_profile *p, const mtest_opts *o, const mtest_size_out *sz, const int *cpus, int ncpu, int fd, rec_t *rec,
                  int start_cyc, int start_row, int late_only, char *why, size_t n)
{
    char err[160], *text = NULL;
    int i;
    if (p->text) {
        text = malloc(p->textlen + 1);
        if (!text) { close(fd); snprintf(why, n, "Out of memory."); return -1; }
        memcpy(text, p->text, p->textlen);
        text[p->textlen] = 0;
    }
    pthread_mutex_lock(&g_mu);
    free(g.prof.text);
    g.prof = *p;
    g.prof.text = text;
    g.opt = *o;
    g.cycles = o->cycles >= 0 ? o->cycles : p->cycles;
    g.time_pct = o->time_pct > 0 ? o->time_pct : p->time_pct > 0 ? p->time_pct : 100;
    g.workers_asked = o->workers >= 0 ? o->workers : p->workers;
    memset(g.cpus, 0, sizeof g.cpus);
    if (cpus) memcpy(g.cpus, cpus, sizeof g.cpus);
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
    g.start_cyc = start_cyc;
    g.start_row = start_row;
    g.late_only = late_only;
    if (rec) {   /* a Resume: what the run had, then what makes it live again */
        g.st = rec->st;
        memcpy(g.cyc, rec->cyc, sizeof g.cyc);
        g.cyc_begun = rec->cyc_begun;
        for (i = 0; i < rec->nerr; i++) {
            const mtest_err *e = &rec->err[i];
            unsigned long long key = ((unsigned long long)(unsigned)e->worker << 48) ^ e->offset, h = key * 0x9E3779B97F4A7C15ULL;
            size_t k = (size_t)(h >> 50) % (2 * MTEST_MAX_ERRS);
            g.err[g.nerr++] = *e;
            while (g.seen[k] && g.seen[k] != key + 1) k = (k + 1) % (2 * MTEST_MAX_ERRS);
            if (!g.seen[k]) { g.seen[k] = key + 1; g.nseen++; }
        }
        g.st.errors_listed = g.nerr;
        g.st.distinct_offsets = g.nseen;
        g.st.resumed = 1;
        g.st.stopped = 0;
        g.st.end_why[0] = 0;
        g.st.cur_pct = g.st.hold_left_s = g.st.late_left_s = g.st.eta_s = 0;
        g.st.dimm_temp_c = -1;
        g.st.cycle = start_cyc + 1;                     /* the record says where the run goes on, should it end at once */
        g.st.last_seq = start_row - 1;
        if (late_only) g.st.cycle = g.st.cycles;
    } else {
        g.st.ram_mib = mtest_memtotal_mib();
        mtest_cpu_line(g.st.cpu, sizeof g.st.cpu);
        g.st.dimms = mtest_dimm_count();
        g.st.first_err_s = -1;
        g.st.dimm_temp_c = g.st.dimm_temp_max_c = -1;
        g.st.last_seq = -1;
    }
    g.st.running = 1;
    g.st.phase = late_only ? 2 : 0;
    g.st.cycles = g.cycles;
    g.st.cur_seq = -1;
    g.st.rec_kind = MT_REC_NONE;
    g.st.rec_own = 1;
    snprintf(g.st.profile_name, sizeof g.st.profile_name, "%s", p->name);
    snprintf(g.st.profile_src, sizeof g.st.profile_src, "%s", p->source);
    g.st.profile_kind = p->kind;
    if (!rec) {
        g.st.nrows = p->nseq < MTEST_MAX_ROWS ? p->nseq : MTEST_MAX_ROWS;
        for (i = 0; i < g.st.nrows; i++) {
            mtest_row *r = &g.st.row[i];
            r->seq = i;
            r->step = p->seq[i];
            r->test = p->step[p->seq[i]].test;
            r->state = MTR_WAIT;
        }
    }
    if (sz) {
        char a[32];
        g.st.workers = sz->workers;
        g.st.per_mib = sz->per_mib;
        g.st.total_mib = sz->total_mib;
        size_text(a, sizeof a, sz->total_mib);
        snprintf(g.st.status, sizeof g.st.status, "Setting up: locking the test area (%s in %d worker%s)...", a, sz->workers,
                 sz->workers == 1 ? "" : "s");
    } else snprintf(g.st.status, sizeof g.st.status, "Resuming: waiting for late errors...");
    g.est_s = 0;
    if (sz) {
        mtest_profile *e = malloc(sizeof *e);   /* the estimate: the run's cycles and Time % */
        double bw = 0;
        if (e) {
            *e = g.prof;
            e->cycles = g.cycles;
            e->time_pct = g.time_pct;
            if (mtest_ref_bw(&bw)) bw = 0;
            g.est_s = mtest_estimate_s(e, (double)sz->total_mib * 1048576.0, bw);
            free(e);
        }
    }
    g.lock_fd = fd;
    g.have_lock = 1;
    g.t0 = now_s() - (rec ? g.st.elapsed_s : 0);
    pthread_mutex_unlock(&g_mu);
    memset(&c, 0, sizeof c);
    memset(&ce, 0, sizeof ce);
    ce.cmd = ce.ev = -1;
    c.gap_row = -1;
    c.kern_seen_us = kern_now_us();
    if (rec) {
        c.mem_unread_base = rec->st.mem_unreadable;   /* the misses of the run before are not forgotten */
        if (rec->st.phase == 1 && rec->st.cur_seq >= 0 && rec->st.cur_seq < rec->st.nrows) c.gap_row = rec->st.cur_seq;
        g.gap_kind = rec->kind;
        g.gap_from_us = rec->kern_us;
        if (rec->kern_us > 0) c.kern_seen_us = rec->kern_us + 2000000;   /* the record written now says the same: the log is read from there */
    } else g.gap_kind = 0;
    if (rec && rec->kind == MT_REC_ABORTED && rec->edac.n > 0) {   /* the same boot: the EDAC counts go on from the run's baseline */
        c.edac = rec->edac;
        c.edac.lost = 0;
        c.edac.why[0] = 0;
        c.edac_pre = 1;
    }
    __atomic_store_n(&g.stop, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g.skip, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g.user_stop, 0, __ATOMIC_RELEASE);
    /* the record, before anything starts (for a Resume it carries the CRASH mark and the abort count: nothing is lost) */
    if (record_write("running", err, sizeof err)) {
        snprintf(why, n, "The run record cannot be written (%s), so a crash could not be told apart from a finished run.", err);
        goto fail;
    }
    if (rec) mlog("Resumed %s - going on at step %d of cycle %d (%s)", p->name, start_row < g.st.nrows ? start_row + 1 : g.st.nrows,
                  start_cyc + 1, late_only ? "only the wait for late errors is left" : "an interrupted step starts again as a whole");
    else mlog("%s - %d step%s, %d cycle%s%s, %d worker%s x %ld MB. Started", p->name, g.st.nrows, g.st.nrows == 1 ? "" : "s", g.cycles,
              g.cycles == 1 ? "" : "s", g.cycles ? "" : " (until Stop)", sz->workers, sz->workers == 1 ? "" : "s", sz->per_mib);
    if (pthread_create(&g.th, NULL, ctl_main, NULL)) {
        snprintf(why, n, "Memory Test could not start a thread.");
        if (!rec) {
            pthread_mutex_lock(&g_mu);
            g.st.running = 0;
            pthread_mutex_unlock(&g_mu);
            record_write("stopped", NULL, 0);
        }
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

int mtest_start(const mtest_profile *p, const mtest_opts *o, char *why, size_t n)
{
    static int cpus[MTEST_MAX_WORKERS];   /* caller thread only */
    mtest_size_out sz;
    int ncpu = 0, fd;
    if (why && n) why[0] = 0;
    /* 1. refusals: the interlock first (a refused start touches nothing), then bad input, then the lock and the gate */
    if (interlock(why, n) || join_finished(why, n) || check_input(p, o, &sz, cpus, &ncpu, why, n)) return -1;
    if ((fd = take_lock(why, n)) < 0) return -1;
    if (lg_blocked(LG_MEMTEST, why, n)) { close(fd); return -1; }   /* take-then-check (A's Task 3a): never both run */
    return launch(p, o, &sz, cpus, ncpu, fd, NULL, 0, 0, 0, why, n);
}

/* Resume: the profile file against the copy in the record (a note, never a refusal) */
static void profile_file_note(const rec_t *r, char *note, size_t n)
{
    mtest_profile f;
    char w[200];
    note[0] = 0;
    if (r->pkind == MTK_BUILTIN) {
        if (!mtp_builtin(r->psrc, &f)) {
            if (f.hash != r->phash) snprintf(note, n, "The built-in profile changed since the run began: the copy saved with the run is used.");
            mtp_free(&f);
        }
        return;
    }
    if (!r->psrc[0]) return;
    if (access(r->psrc, F_OK)) snprintf(note, n, "The profile file is missing: the copy saved with the run is used.");
    else if (mtp_load(r->psrc, &f, w, sizeof w)) snprintf(note, n, "The profile file can't be read now (%s): the copy saved with the run is used.", w);
    else {
        if (f.hash != r->phash) snprintf(note, n, "The profile file changed since the run began: the copy saved with the run is used.");
        mtp_free(&f);
    }
}

#define NO_RESUME "There is no interrupted memory test to resume."

int mtest_resume(char *why, size_t n)
{
    static int cpus[MTEST_MAX_WORKERS];   /* caller thread only */
    rec_t *r;
    mtest_profile p;
    mtest_size_out sz;
    mtest_opts o;
    char eng[40];
    long ram;
    int fd, ncpu = 0, sc = 0, sr = 0, lo = 0, i, rc;
    if (why && n) why[0] = 0;
    if (interlock(why, n) || join_finished(why, n)) return -1;
    if ((fd = take_lock(why, n)) < 0) return -1;   /* the run lock first, then the record under it: nothing can change in between */
    if (lg_blocked(LG_MEMTEST, why, n)) { close(fd); return -1; }
    if (!(r = malloc(sizeof *r))) { close(fd); snprintf(why, n, "Out of memory."); return -1; }
    if (!record_load(r, 1)) { snprintf(why, n, NO_RESUME); goto refuse; }
    if (r->kind == MT_REC_DAMAGED || r->kind == MT_REC_FOREIGN) { snprintf(why, n, "%s", r->st.status); goto refuse; }
    if (r->kind != MT_REC_CRASH && r->kind != MT_REC_ABORTED && r->kind != MT_REC_UNSURE) {
        snprintf(why, n, NO_RESUME);
        goto refuse;
    }
    /* the machine and the program must be what the run began with: a Resume across a change would read cleaner than the run */
    engine_id(eng, sizeof eng);
    if (strcmp(r->engine, eng)) {
        snprintf(why, n, "SRS was updated since this test began (it ran under %s, this is %s): the tests may differ, so Resume would mix two "
                 "versions. Start the test again.", r->engine[0] ? r->engine : "an unknown version", eng);
        goto refuse;
    }
    ram = mtest_memtotal_mib();
    if (ram > 0 && r->st.ram_mib > 0 && labs(ram - r->st.ram_mib) > r->st.ram_mib / 50 + 64) {
        snprintf(why, n, "The installed memory changed since the test began (%ld MB then, %ld MB now): Resume would mix two memory "
                 "configurations. Start the test again.", r->st.ram_mib, ram);
        goto refuse;
    }
    {
        char cpu[200];
        mtest_cpu_line(cpu, sizeof cpu);
        if (cpu[0] && r->st.cpu[0] && strcmp(cpu, r->st.cpu)) {
            snprintf(why, n, "The processor changed since the test began (%s then, %s now): Resume would mix two machines. Start the test "
                     "again.", r->st.cpu, cpu);
            goto refuse;
        }
    }
    if (rec_profile(r, &p)) {
        snprintf(why, n, "The profile saved with this test is damaged (it does not match its checksum): Resume can't rely on it. Start the "
                 "test again.");
        goto refuse;
    }
    rc = 0;
    if (r->st.nrows != p.nseq) rc = 1;
    for (i = 0; !rc && i < r->st.nrows; i++)
        if (r->st.row[i].step != p.seq[i] || r->st.row[i].step >= p.nstep || r->st.row[i].test != p.step[p.seq[i]].test) rc = 1;
    if (rc) {
        snprintf(why, n, "The record does not match the profile saved with it: Resume can't rely on it. Start the test again.");
        mtp_free(&p);
        goto refuse;
    }
    {   /* what cannot be compared is said (orange), never passed over; the DIMM count is compared when both sides have one */
        char cpu[200];
        int nd = mtest_dimm_count();
        mtest_cpu_line(cpu, sizeof cpu);
        if (nd > 0 && r->st.dimms > 0 && nd != r->st.dimms) {
            snprintf(why, n, "The number of DIMMs changed since the test began (%d then, %d now): Resume would mix two memory configurations. "
                     "Start the test again.", r->st.dimms, nd);
            mtp_free(&p);
            goto refuse;
        }
        if (ram <= 0 || r->st.ram_mib <= 0 || !cpu[0] || !r->st.cpu[0]) r->st.uncompared = 1;
    }
    if (r->kind != MT_REC_ABORTED) {   /* another boot (or one that can't be told): the log and the ECC counts of the time before are gone */
        r->st.gap_kern = 1;
        if (r->edac.present || r->edac.n > 0 || r->st.edac_present) r->st.gap_edac = 1;
    }
    o = r->opt;
    mtest_resume_plan(&r->st, r->kind, &sc, &sr, &lo);
    if ((lo ? 0 : check_input(&p, &o, &sz, cpus, &ncpu, why, n)) ||
        (!lo && ((r->opt.cycles >= 0 ? r->opt.cycles : p.cycles) > 0 && sc >= (r->opt.cycles >= 0 ? r->opt.cycles : p.cycles)))) {
        if (!why[0]) snprintf(why, n, "The record's position is out of range: Resume can't rely on it. Start the test again.");
        mtp_free(&p);
        goto refuse;
    }
    profile_file_note(r, r->st.profile_note, sizeof r->st.profile_note);
    rc = launch(&p, &o, lo ? NULL : &sz, lo ? NULL : cpus, ncpu, fd, r, sc, sr, lo, why, n);
    mtp_free(&p);
    rec_free(r);
    free(r);
    return rc;
refuse:
    close(fd);
    rec_free(r);
    free(r);
    return -1;
}

/* the warnings a Resume would give (I-2): the record's profile and sizes, this machine's state and the live MemAvailable.
   0 when the record cannot be resumed (mtest_resume says why) or nothing would be sized again */
int mtest_resume_precheck(char (*warn)[200], int maxw, char *why, size_t n)
{
    rec_t *r;
    mtest_profile p;
    mtest_size_out sz;
    int sc = 0, sr = 0, lo = 0, k = 0;
    if (why && n) why[0] = 0;
    if (!(r = malloc(sizeof *r))) return 0;
    if (!record_load(r, 0) || (r->kind != MT_REC_CRASH && r->kind != MT_REC_ABORTED && r->kind != MT_REC_UNSURE) || rec_profile(r, &p)) {
        rec_free(r);
        free(r);
        return 0;
    }
    mtest_resume_plan(&r->st, r->kind, &sc, &sr, &lo);
    if (!lo) k = mtest_precheck(&p, &r->opt, &sz, warn, maxw, why, n);
    mtp_free(&p);
    rec_free(r);
    free(r);
    return k;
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
    if (st->rec_kind == MT_REC_DAMAGED || st->rec_kind == MT_REC_FOREIGN) { if (n) snprintf(sentence, n, "no result - the record is not this PC's or is damaged"); return MTV_NONE; }
    if (st->running || st->phase != 3 || st->rec_kind == MT_REC_LIVE) { if (n) snprintf(sentence, n, "not yet - the run is still going"); return MTV_NONE; }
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
    if (st->late_skipped && !st->stopped && !st->end_why[0]) rs_add(&O, "late-error wait skipped (errors the kernel logs later are not counted)");
    if (!st->errors_checked) rs_add(&O, "the kernel log could not be read, so machine-check errors were not checked");
    if (st->edac_lost) rs_add(&O, "the ECC (EDAC) counts could not be read during the run");
    if (st->edac_unwatched) rs_add(&O, "EDAC watched only some modules (%d not watched)", st->edac_unwatched);
    if (st->log_lost) rs_add(&O, "the kernel log overran, so a machine-check report may have been missed");
    for (i = 0; i < st->nrows; i++)   /* a step that SRS's own end cut short and that ran again: a pass is less certain */
        if (st->row[i].aborts >= 1 && st->row[i].state != MTR_FAIL && st->row[i].state != MTR_CRASH)
            rs_add(&O, "step %d (%s) ran again after SRS ended during it%s", i + 1, test_name(st->row[i].test),
                   st->row[i].unsure ? " (can't tell whether the PC restarted)" : "");
    if (st->gap_kern) rs_add(&O, "machine checks not watched across the restart");
    if (st->gap_edac) rs_add(&O, "EDAC not watched across the restart");
    if (st->uncompared) rs_add(&O, "the installed memory or CPU could not be compared at Resume");
    if (st->crashes_untied) rs_add(&O, "the PC went down outside a test step (%d time%s)", st->crashes_untied, s_(st->crashes_untied));
    if (st->stops_untied) rs_add(&O, "SRS ended outside a test step without Stop being pressed (%d time%s)", st->stops_untied, s_(st->stops_untied));
    if (!O.k && !all_done) rs_add(&O, "not every step finished");
    if (!O.k && (st->rec_kind == MT_REC_CRASH || st->rec_kind == MT_REC_ABORTED || st->rec_kind == MT_REC_UNSURE))
        rs_add(&O, "the run was cut short");   /* a record that ended without a finish is never a pass */
    if (O.k) {
        if (n) snprintf(sentence, n, "No errors found, but %s.", orange);
        return MTV_ORANGE;
    }
    if (n) snprintf(sentence, n, "PASS - %d cycle%s, 0 errors%s", st->cycles, s_(st->cycles), srs_live_kind(st->live_note) == 1 ? SRS_LIVE_WITH : "");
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

/* ======================================================================
 * the report (spec 8): mtest_render to a srs_out, as cc_render; saved to ~/.cache/srs/memtest-YYYYMMDD-HHMMSS.txt
 * ====================================================================== */
static void fmt_dur(double s, char *b, size_t n)
{
    int t = (int)(s + 0.5);
    if (t >= 3600) snprintf(b, n, "%d h %d m %d s", t / 3600, (t % 3600) / 60, t % 60);
    else if (t >= 60) snprintf(b, n, "%d m %d s", t / 60, t % 60);
    else snprintf(b, n, "%d s", t);
}

static const char *ordinal(int n)
{
    static char b[8][16];
    static int k;
    const char *suf = "th";
    char *o = b[k++ & 7];
    if (n % 100 < 11 || n % 100 > 13) suf = n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
    snprintf(o, 16, "%d%s", n, suf);
    return o;
}

static const char *state_text(const mtest_status *st, const mtest_row *r, int *col)
{
    int live = st->running || st->rec_kind == MT_REC_LIVE;
    switch (r->state) {
    case MTR_DONE: *col = r->errors ? C_RED : C_GREEN; return "done";
    case MTR_FAIL: *col = C_RED; return "FAIL";
    case MTR_CRASH: *col = C_RED; return "CRASH";
    case MTR_SKIP: *col = C_GRAY; return "skipped";
    case MTR_RUN: *col = C_ORANGE; return live ? "running" : "interrupted";
    default: *col = C_GRAY; return live ? "waiting" : "not run";
    }
}

static int rep_errors(const mtest_status *st, mtest_err *out, int from, int max)
{
    return st->rec_kind != MT_REC_NONE ? mtest_record_errors(out, from, max) : mtest_errors(out, from, max);
}

static int rep_cycles(const mtest_status *st, int row, long long *out, int max)
{
    return st->rec_kind != MT_REC_NONE ? mtest_record_cycle_errors(row, out, max) : mtest_cycle_errors(row, out, max);
}

int mtest_verdict_color(const mtest_status *st)
{
    switch (mtest_verdict(st, NULL, 0)) {
    case MTV_GREEN: return C_GREEN;
    case MTV_ORANGE: return C_ORANGE;
    case MTV_RED: return C_RED;
    default: return C_BLACK;
    }
}

/* F1: once the area was reduced (a give-back or a SIGBUS), what was locked at the start, said apart: "32 of 32 MB before
   the area was reduced" between pre and post; "" when the area is still its start size or the start is not known */
void mtest_lock_was(const mtest_status *st, const char *pre, const char *post, char *b, size_t n)
{
    if (n) b[0] = 0;
    if (st->start_locked_mib > 0 && st->start_mib > st->total_mib)
        snprintf(b, n, "%s%ld of %ld MB before the area was reduced%s", pre, st->start_locked_mib, st->start_mib, post);
}

/* the facts that make a pass less certain, one per line: always printed, whatever colour the verdict has */
static int less_certain(const mtest_status *st, char (*l)[240], int max)
{
    int k = 0, i, finished = st->phase == 3 && !st->running && st->rec_kind != MT_REC_LIVE;
#define L_(...) do { if (k < max) snprintf(l[k++], 240, __VA_ARGS__); } while (0)
    if (st->lock_partial || (st->locked_mib && st->locked_mib < st->total_mib))
        L_("The area was not fully locked (%ld of %ld MB): Linux may move parts of it to swap, and those parts are not tested.", st->locked_mib, st->total_mib);
    if (st->swapped_seen || st->nonresident)
        L_("Pages of the area were found moved out to swap%s: they were not tested.", st->nonresident ? " (not resident at the end of a step)" : "");
    if (st->pin_failed) L_("%d worker%s could not be pinned to %s CPU.", st->pin_failed, s_(st->pin_failed), st->pin_failed == 1 ? "its" : "their");
    if (st->shrink_line[0]) L_("%s.", st->shrink_line);
    if (st->late_skipped) L_("Late-error wait skipped or cut short (errors the kernel logs later are not counted): an error the kernel reports later may be missing.");
    if (!st->errors_checked) L_("Machine-check errors were not checked: the kernel log could not be read.");
    if (st->edac_lost) L_("The ECC (EDAC) counts could not be read during the run (or went down): a rise may have been missed.");
    if (st->edac_unwatched) L_("EDAC watched only some of the modules (%d not watched).", st->edac_unwatched);
    if (st->log_lost) L_("The kernel log overran: a machine-check report may have been missed.");
    if (st->gap_kern) L_("Machine checks were not watched across the restart: the kernel log for the time SRS was down could not be read back.");
    if (st->gap_edac) L_("EDAC not watched across the restart: ECC counts of the time before the restart are not known.");
    if (st->uncompared) L_("The installed memory or the CPU could not be compared with what the run began with, so Resume went on without that check.");
    if (finished) {   /* what ended the run early, and what did not run: the same reasons as the verdict's orange list, whatever its colour */
        int notrun = 0, i2;
        for (i2 = 0; i2 < st->nrows; i2++) if (st->row[i2].state == MTR_WAIT || st->row[i2].state == MTR_RUN) notrun++;
        if (st->oom_killed) L_("Linux's out-of-memory killer ended the test.");
        if (st->end_why[0] && !st->oom_killed) L_("The run ended early: %s.", st->end_why);
        else if (st->stopped && !st->oom_killed) L_("The run was stopped before it finished.");
        if (notrun && !st->stopped && !st->end_why[0]) L_("Not every step ran.");
        if (!st->stopped && !st->end_why[0] && (st->cycles <= 0 || st->cycle < st->cycles))
            L_("Only %d of %d cycles finished.", st->cycle, st->cycles);
    }
    if (st->skipped_steps) L_("%d step%s skipped as not available.", st->skipped_steps, s_(st->skipped_steps));
    if (st->crashes_untied) L_("The PC went down %d time%s while no step was under test (setting up, between steps or in the late wait).", st->crashes_untied, s_(st->crashes_untied));
    if (st->stops_untied) L_("SRS ended %d time%s without Stop being pressed, while no test step was running.", st->stops_untied, s_(st->stops_untied));
    for (i = 0; i < st->nrows; i++)
        if (st->row[i].aborts >= 1)
            L_("Step %d (%s): SRS ended during it %d time%s%s; it was run again as a whole.", i + 1, test_name(st->row[i].test), st->row[i].aborts,
               s_(st->row[i].aborts), st->row[i].unsure ? " and it can't be told whether the PC restarted" : "");
    if (st->hangs) L_("%d test%s stopped responding and %s ended.", st->hangs, s_(st->hangs), st->hangs == 1 ? "was" : "were");
#undef L_
    return k;
}

void mtest_render(srs_out *o, const mtest_status *st)
{
    static const int tabs[1] = { 133 };
    static mtest_err errs[MTEST_REC_ERRS];   /* caller thread only */
    char vs[600], dur[40], lines[24][240];
    struct utsname un;
    int i, ne, shown, v, nl, col;
    int cut = st->rec_kind == MT_REC_CRASH || st->rec_kind == MT_REC_ABORTED || st->rec_kind == MT_REC_UNSURE;
    long long per_test[MT_NTESTS] = { 0 }, cyc[MTEST_CYCLES_KEPT];
    so_tabs(o, tabs, 1);
    so_b(o, C_VALUE, "Memory Test");
    so_par(o);
    so_par(o);
    /* the header */
    so_kvf(o, "Profile", C_BLACK, "%s", st->profile_name[0] ? st->profile_name : "(none)");
    so_kvf(o, "Source", C_BLACK, "%s (%s)", st->profile_src[0] ? st->profile_src : "-",
           st->profile_kind == MTK_BUILTIN ? "built in" : st->profile_kind == MTK_TM5 ? "TestMem5 import" : "SRS profile");
    if (st->profile_note[0]) so_kv(o, "", C_ORANGE, st->profile_note);
    if (st->ram_mib > 0) so_kvf(o, "Installed memory", C_BLACK, "%ld MB", st->ram_mib);
    else so_kv(o, "Installed memory", C_GRAY, "not read");
    so_kvf(o, "Memory tested", C_BLACK, "%s", st->size_line[0] ? st->size_line : "-");
    if (st->locked_mib > 0 || st->total_mib > 0) {
        char was[100];
        mtest_lock_was(st, ", ", "", was, sizeof was);
        so_kvf(o, "Lock", st->lock_partial ? C_ORANGE : C_BLACK, "%s (%ld of %ld MB%s), huge pages %d %%",
               st->lock_partial ? "not fully locked" : "locked", st->locked_mib, st->total_mib, was, st->huge_pct);
    }
    so_kv(o, "Processor", C_BLACK, st->cpu[0] ? st->cpu : "not read");
    if (st->dimms > 0) so_kvf(o, "DIMMs", C_BLACK, "%d (SPD sensors)", st->dimms);
    else so_kv(o, "DIMMs", C_GRAY, "not counted (no DIMM sensor)");
    if (st->dimm_temp_max_c > 0) so_kvf(o, "DIMM temperature", C_BLACK, "hottest %d C during the run", st->dimm_temp_max_c);
    so_kv(o, "Timings", C_BLACK, st->timings[0] ? st->timings : "not read");
    if (st->timings_changed[0]) so_kv(o, "", C_ORANGE, st->timings_changed);
    if (uname(&un) == 0) so_kvf(o, "Kernel", C_BLACK, "%s", un.release);
    so_kvf(o, "SRS", C_BLACK, "%s", SRS_VERSION);
    if (st->resume_line[0]) so_kv(o, "Resume", C_ORANGE, st->resume_line);
    if (st->resumed) so_kv(o, "", C_GRAY, "This run was resumed after it was cut short; the earlier results are kept.");
    if (st->status[0] && (cut || st->rec_kind == MT_REC_LIVE)) so_kv(o, "Record", cut ? C_ORANGE : C_BLACK, st->status);
    so_par(o);
    /* the four boxes of the window, as text */
    so_b(o, C_VALUE, "Processor");
    so_par(o);
    so_kvf(o, "  CPU", C_BLACK, "%s", st->cpu[0] ? st->cpu : "not read");
    so_kvf(o, "  Workers", C_BLACK, "%d", st->workers);
    if (st->llc_bytes) so_kvf(o, "  Last-level cache", st->llc_fallback ? C_ORANGE : C_BLACK, "%llu MB%s", st->llc_bytes >> 20, st->llc_fallback ? " (assumed: not readable)" : "");
    if (st->llc_fallback)   /* information, not a reason: the test flushed more than needed, which is slower and not weaker */
        so_kv(o, "  Note", C_GRAY, "The last-level cache size could not be read: 1 GB was assumed, so the test flushed more than needed (slower, not weaker).");
    if (st->mem_unreadable)   /* information, not a reason: it says nothing about the RAM, only that the desktop safety net was blind for a moment */
        so_kvf(o, "  Note", C_GRAY, "MemAvailable could not be read %d time%s: the desktop safety net was blind for those samples.", st->mem_unreadable, s_(st->mem_unreadable));
    so_b(o, C_VALUE, "Memory");
    so_par(o);
    so_kvf(o, "  Testing", C_BLACK, "%s", st->size_line[0] ? st->size_line : "-");
    {
        char was[100];
        mtest_lock_was(st, " (", ")", was, sizeof was);
        so_kvf(o, "  Locked", st->lock_partial ? C_ORANGE : C_BLACK, "%ld MB of %ld MB%s", st->locked_mib, st->total_mib, was);
    }
    so_b(o, C_VALUE, "Tests");
    so_par(o);
    {
        char seq[400] = "";
        for (i = 0; i < st->nrows && strlen(seq) < 360; i++)
            snprintf(seq + strlen(seq), sizeof seq - strlen(seq), "%s%d", i ? " " : "", i + 1);
        so_kvf(o, "  Sequence", C_BLACK, "%s", seq[0] ? seq : "-");
    }
    so_b(o, C_VALUE, "Status");
    so_par(o);
    fmt_dur(st->elapsed_s, dur, sizeof dur);
    so_kvf(o, "  Time", C_BLACK, "%s", dur);
    if (st->cycles) so_kvf(o, "  Cycle", C_BLACK, "%d of %d", st->cycle, st->cycles);
    else so_kvf(o, "  Cycle", C_BLACK, "%d (until Stop)", st->cycle);
    so_kvf(o, "  Errors", st->errors ? C_RED : C_BLACK, "%lld", st->errors);
    so_par(o);
    /* the steps */
    so_b(o, C_VALUE, "Steps");
    so_par(o);
    {
        static const char *const head[6] = { "Row", "Test", "Result", "Errors", "Read / stored wrong", "Note" };
        static const int tcol[6] = { C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL };
        static const int tb[6] = { 49, 77, 308, 392, 476, 630 };
        so_tabs(o, tb, 6);
        so_row(o, 6, head, tcol);
        for (i = 0; i < st->nrows; i++) {
            const mtest_row *r = &st->row[i];
            char c0[16], c3[24], c4[48], c5[160];
            const char *cc[6];
            int colors[6] = { C_BLACK, C_BLACK, C_BLACK, C_BLACK, C_BLACK, C_GRAY };
            snprintf(c0, sizeof c0, "%d", i + 1);
            snprintf(c3, sizeof c3, "%lld", r->errors);
            snprintf(c4, sizeof c4, "%lld / %lld", r->read_errs, r->stored_errs);
            snprintf(c5, sizeof c5, "%s", r->why);
            if (r->aborts > 0 && r->errors > 0)   /* both attempts are real observations: the total is not one clean pass */
                snprintf(c5 + strlen(c5), sizeof c5 - strlen(c5), "%s(includes errors seen before SRS ended during this step)", c5[0] ? " " : "");
            cc[0] = c0; cc[1] = test_name(r->test); cc[2] = state_text(st, r, &col); cc[3] = c3; cc[4] = c4; cc[5] = c5;
            colors[2] = col;
            colors[3] = r->errors ? C_RED : C_BLACK;
            so_row(o, 6, cc, colors);
            per_test[r->test >= 0 && r->test < MT_NTESTS ? r->test : 0] += r->errors;
        }
        so_tabs(o, tabs, 1);
    }
    so_par(o);
    /* the errors (8.1) */
    ne = st->errors > 0 ? rep_errors(st, errs, 0, MTEST_REC_ERRS) : 0;   /* no errors in this status: no stale records of another run */
    so_b(o, C_VALUE, "Errors");
    so_par(o);
    if (st->errors == 0) so_t(o, C_BLACK, "No compare errors.");
    else if ((long long)ne < st->errors) so_f(o, C_RED, "The first %d error%s listed, %lld in total (the engine keeps up to 256 full records per step; the rest are counted by test, bit and kind).", ne, s_(ne), st->errors);
    else so_f(o, C_RED, "All %d error%s listed.", ne, s_(ne));
    so_par(o);
    for (shown = 0; shown < ne; shown++) {
        const mtest_err *e = &errs[shown];
        unsigned long long x = e->read ^ e->expect;
        char bits[200] = "";
        int nb = 0, before = 0, j, bt;
        for (bt = 0; bt < 64; bt++)
            if (x >> bt & 1) {
                if (nb++ < 8) snprintf(bits + strlen(bits), sizeof bits - strlen(bits), "%sbit %d (%s)", nb > 1 ? ", " : "", bt, (e->read >> bt & 1) ? "0 -> 1" : "1 -> 0");
            }
        for (j = 0; j < shown; j++) if (errs[j].worker == e->worker && errs[j].offset == e->offset) before++;
        so_f(o, C_RED, "%4d  step %d %s, cycle %d, worker %d (CPU %d), offset 0x%llX, address 0x%llX", shown + 1,
             e->step >= 0 && e->step < 64 && e->seq >= 0 && e->seq < st->nrows ? e->seq + 1 : e->step, test_name(e->test), e->cycle + 1, e->worker, e->cpu, e->offset, e->vaddr);
        so_par(o);
        so_f(o, C_BLACK, "      physical address: not shown (needs root); read 0x%016llX, expected 0x%016llX, XOR 0x%016llX", e->read, e->expect, x);
        so_par(o);
        so_f(o, C_BLACK, "      %s%s; %s; %s time at this offset", bits, nb > 8 ? ", ..." : "", e->kind == MTE_READ ? "read error (re-read OK)" : "stored wrong (re-read wrong twice)",
             ordinal(before + 1));
        so_par(o);
    }
    if (ne) so_par(o);
    /* the summaries (8.2) */
    so_b(o, C_VALUE, "Summary");
    so_par(o);
    {
        char t[400] = "";
        int k = 0;
        for (i = 0; i < MT_NTESTS; i++) if (per_test[i]) snprintf(t + strlen(t), sizeof t - strlen(t), "%s%s %lld", k++ ? ", " : "", mtest_test_name[i], per_test[i]);
        so_kvf(o, "Errors per test", st->errors ? C_RED : C_BLACK, "%s", t[0] ? t : "none");
    }
    {
        char t[600] = "";
        int k = 0, ncy = 0, any = 0;
        long long sums[MTEST_CYCLES_KEPT] = { 0 };
        for (i = 0; i < st->nrows; i++) {
            int m = rep_cycles(st, i, cyc, MTEST_CYCLES_KEPT), cy;
            if (m > ncy) ncy = m;
            for (cy = 0; cy < m; cy++) sums[cy] += cyc[cy];
        }
        {
            int base = st->cycle > ncy ? st->cycle - ncy : 0, cy;   /* the first kept cycle is base + 1 */
            for (cy = 0; cy < ncy; cy++)
                if (sums[cy] && strlen(t) < 540) snprintf(t + strlen(t), sizeof t - strlen(t), "%scycle %d: %lld", k++ ? ", " : "", base + cy + 1, sums[cy]);
        }
        (void)any;
        so_kvf(o, "Errors per cycle", k ? C_RED : C_BLACK, "%s%s", t[0] ? t : "none", st->cycle > MTEST_CYCLES_KEPT ? " (the last 100 cycles; older ones are in the totals)" : "");
    }
    {
        long long pw[MTEST_MAX_WORKERS] = { 0 };
        char t[400] = "";
        int k = 0;
        for (i = 0; i < ne; i++) if (errs[i].worker >= 0 && errs[i].worker < MTEST_MAX_WORKERS) pw[errs[i].worker]++;
        for (i = 0; i < MTEST_MAX_WORKERS && strlen(t) < 360; i++) if (pw[i]) snprintf(t + strlen(t), sizeof t - strlen(t), "%sworker %d: %lld", k++ ? ", " : "", i, pw[i]);
        so_kvf(o, "Errors per worker", k ? C_RED : C_BLACK, "%s%s", t[0] ? t : "none", k ? " (among the listed records)" : "");
    }
    so_kvf(o, "Read vs stored wrong", C_BLACK, "%lld read errors (the value was right, reading it came back wrong), %lld stored wrong", st->read_errs, st->stored_errs);
    {
        long long dist = st->distinct_offsets;
        so_kvf(o, "Distinct addresses", C_BLACK, "%lld of %lld errors (counted over the listed records)", dist, st->errors);
    }
    if (st->first_err_s >= 0) { fmt_dur(st->first_err_s, dur, sizeof dur); so_kv(o, "Time to first error", C_RED, dur); }
    else so_kv(o, "Time to first error", C_BLACK, "no error");
    so_kvf(o, "Same bit every time", C_BLACK, "%s", st->errors == 0 ? "no errors" : st->same_bit ? "yes" : "no");
    {
        unsigned long long mx = 0;
        int nz = 0;
        for (i = 0; i < 64; i++) { if (st->bit[i] > mx) mx = st->bit[i]; if (st->bit[i]) nz++; }
        so_t(o, C_LABEL, "Bit lanes (errors per bit position of the 64-bit word; a lane is the CPU's view, not a chip)");
        so_par(o);
        if (!nz) so_t(o, C_GRAY, "  none");
        for (i = 0; i < 64; i++)
            if (st->bit[i]) {
                int bars = (int)(1 + 30 * st->bit[i] / (mx ? mx : 1));
                char bar[40];
                memset(bar, '#', (size_t)bars);
                bar[bars] = 0;
                so_f(o, C_RED, "  bit %2d  %10llu  %s", i, st->bit[i], bar);
                so_par(o);
            }
        if (!nz) so_par(o);
    }
    so_par(o);
    /* the kernel's side: machine checks, EDAC, then D's note about live CPU settings */
    so_b(o, C_VALUE, "Machine checks and ECC");
    so_par(o);
    if (!st->errors_checked) so_kv(o, "Machine-check errors", C_ORANGE, "not checked (the kernel log could not be read)");
    else if (st->mce[0] + st->mce[1] + st->mce[2] + st->mce[3] == 0 && !st->memfail) so_kv(o, "Machine-check errors", C_BLACK, "none");
    else {
        so_kvf(o, "Machine-check errors", C_RED, "memory controller %d, fabric or cache %d, CPU core %d, not tied to anything %d", st->mce[MCE_C_MEM], st->mce[MCE_C_FABRIC],
               st->mce[MCE_C_CORE], st->mce[MCE_C_UNTIED]);
        if (st->mce_line[0]) so_kv(o, "", C_RED, st->mce_line);
    }
    if (st->memfail) so_kvf(o, "Memory failure", C_RED, "%d line%s from the kernel (it retired a page)", st->memfail, s_(st->memfail));
    if (st->sigbus) so_kvf(o, "Pages taken away", C_RED, "%d (the kernel took a page of the test area away: hardware error)", st->sigbus);
    so_t(o, st->edac_rise ? C_RED : st->edac_lost ? C_ORANGE : C_BLACK, st->edac_line[0] ? st->edac_line : "EDAC: not read");
    so_par(o);
    if (st->edac_unwatched) so_kvf(o, "", C_ORANGE, "EDAC watched only some of the modules (%d not watched)", st->edac_unwatched);
    if (st->live_note[0]) so_kv(o, "", C_BLACK, st->live_note);   /* chain D: live CPU settings (IR-13), one line */
    so_par(o);
    /* what makes a pass less certain: always printed */
    nl = less_certain(st, lines, 24);
    if (nl) {
        so_b(o, C_VALUE, "What makes this result less certain");
        so_par(o);
        for (i = 0; i < nl; i++) { so_t(o, C_ORANGE, "- "); so_t(o, C_ORANGE, lines[i]); so_par(o); }
        so_par(o);
    }
    /* what SRS cannot say (8.4) */
    so_b(o, C_VALUE, "What SRS can't say");
    so_par(o);
    so_t(o, C_GRAY, "- Which DIMM. Without ECC/EDAC the address-to-channel/DIMM mapping depends on the memory controller's interleave hashing. SRS doesn't decode it and won't guess.");
    so_par(o);
    so_t(o, C_GRAY, "- Which bit position matches which chip. The board routes data lines in its own order (swizzle). A bit number in the 64-bit word is a lane in the CPU's view, not a chip.");
    so_par(o);
    so_t(o, C_GRAY, "- Cell errors DDR5 corrects for itself. DDR5's on-die ECC fixes single-bit cell errors inside the chip without telling anyone. Errors SRS sees got past it.");
    so_par(o);
    so_t(o, C_GRAY, "- EDAC (ECC systems). The counts under /sys/devices/system/edac/mc are read at the start and every 5 s; a rise is reported per DIMM with its label. "
                    "This is the only case where SRS names a DIMM.");
    so_par(o);
    so_par(o);
    /* the verdict and the hints */
    v = mtest_verdict(st, vs, sizeof vs);
    so_t(o, C_LABEL, "Verdict  ");
    so_t(o, v == MTV_GREEN ? C_GREEN : v == MTV_ORANGE ? C_ORANGE : v == MTV_RED ? C_RED : C_BLACK, vs);
    so_par(o);
    nl = mtest_hints(st, lines, 8);
    for (i = 0; i < nl; i++) { so_t(o, C_BLACK, lines[i]); so_par(o); }
}

/* Task 10 fix round 1: the saved file's text is given by the caller (the window masks it as Options > Redact says) */
int mtest_save_text(const char *text, char *path, size_t n)
{
    const char *h = getenv("HOME");
    char d[1024], name[64];
    time_t now = time(NULL);
    struct tm tm;
    FILE *f;
    int fd, k;
    if (!h || !*h || !text) return -1;
    snprintf(d, sizeof d, "%s/.cache", h);
    mkdir(d, 0755);
    snprintf(d, sizeof d, "%s/.cache/srs", h);
    mkdir(d, 0755);
    localtime_r(&now, &tm);
    strftime(name, sizeof name, "memtest-%Y%m%d-%H%M%S", &tm);
    /* a new file, mode 0600 (a --no-redact report holds serials and the host name), never through a link; a second save in the
       same second gets -2, -3 ... */
    for (k = 1;; k++) {
        if (k == 1) snprintf(path, n, "%s/%s.txt", d, name);
        else snprintf(path, n, "%s/%s-%d.txt", d, name, k);
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0 || errno != EEXIST || k >= 20) break;
    }
    if (fd < 0 || !(f = fdopen(fd, "w"))) { if (fd >= 0) close(fd); return -1; }
    fputs(text, f);
    return fclose(f) ? -1 : 0;
}

int mtest_save_report(const mtest_status *st, char *path, size_t n)
{
    char *buf = NULL, *red;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    srs_out o;
    int rc;
    if (!f) return -1;
    so_text_init(&o, f);
    mtest_render(&o, st);
    if (o.col) fputc('\n', f);
    fclose(f);
    red = srs_redact_text(buf ? buf : "");   /* masked when srs_redact (SRS's default; --no-redact turns it off), else NULL */
    rc = mtest_save_text(red ? red : buf ? buf : "", path, n);
    free(red);
    free(buf);
    return rc;
}
