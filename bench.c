/* bench.c - Dhrystone 2.1, SIV benchmark modes, IPI latency, memory latency (see bench.h).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "bench.h"
#include "burner.h"
#include "live_note.h"   /* 4.0 chain D: srs_live_note() */
#include "thp_info.h"    /* 4.2: the huge-page reader (Memory Latency's 2 MiB pass) */
#include "bench_cmp.h"   /* 4.3 Task 20: vs last / vs best (bench_cmp_run) */
#include "x3d_cache.h"   /* 4.3 Task 31: Run on one CCD (x3d_read, x3d_run_cpus, x3d_run_label) */
#include "runcond.h"    /* 4.3 Task 36: the run conditions (rc_last, rc_line, rc_warning, rc_diff, rc_encode) */

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if defined(__linux__)
#include <sys/prctl.h>
#ifndef PR_SET_MEMORY_MERGE
#define PR_SET_MEMORY_MERGE 67
#endif
void bench_no_page_merge(void) { prctl(PR_SET_MEMORY_MERGE, 0, 0, 0, 0); }   /* also unmerges what was merged */
#else
void bench_no_page_merge(void) {}
#endif


static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void pin_self(int cpu)
{
    cpu_set_t s;
    CPU_ZERO(&s);
    CPU_SET(cpu, &s);
    pthread_setaffinity_np(pthread_self(), sizeof s, &s);
}

/* ======================================================================
 * Dhrystone 2.1 (R. P. Weicker, 1988) - globals are thread-local so every CPU runs its own copy
 * ====================================================================== */
typedef enum { Ident_1, Ident_2, Ident_3, Ident_4, Ident_5 } Enumeration;
typedef struct record {
    struct record *Ptr_Comp;
    Enumeration Discr;
    union {
        struct { Enumeration Enum_Comp; int Int_Comp; char Str_Comp[31]; } var_1;
        struct { Enumeration E_Comp_2; char Str_2_Comp[31]; } var_2;
        struct { char Ch_1_Comp; char Ch_2_Comp; } var_3;
    } variant;
} Rec_Type, *Rec_Pointer;

static __thread Rec_Pointer Ptr_Glob, Next_Ptr_Glob;
static __thread int Int_Glob, Bool_Glob;
static __thread char Ch_1_Glob, Ch_2_Glob;
static __thread int Arr_1_Glob[50];
static __thread int Arr_2_Glob[50][50];

static void Proc_7(int a, int b, int *r) { int l = a + 2; *r = b + l; }
static int Func_3(Enumeration e) { return e == Ident_3; }

static void Proc_6(Enumeration v, Enumeration *r)
{
    *r = v;
    if (!Func_3(v)) *r = Ident_4;
    switch (v) {
    case Ident_1: *r = Ident_1; break;
    case Ident_2: *r = Int_Glob > 100 ? Ident_1 : Ident_4; break;
    case Ident_3: *r = Ident_2; break;
    case Ident_4: break;
    case Ident_5: *r = Ident_3; break;
    }
}

static void Proc_3(Rec_Pointer *r)
{
    if (Ptr_Glob) *r = Ptr_Glob->Ptr_Comp;
    Proc_7(10, Int_Glob, &Ptr_Glob->variant.var_1.Int_Comp);
}

static void Proc_1(Rec_Pointer p)
{
    Rec_Pointer next = p->Ptr_Comp;
    *p->Ptr_Comp = *Ptr_Glob;
    p->variant.var_1.Int_Comp = 5;
    next->variant.var_1.Int_Comp = p->variant.var_1.Int_Comp;
    next->Ptr_Comp = p->Ptr_Comp;
    Proc_3(&next->Ptr_Comp);
    if (next->Discr == Ident_1) {
        next->variant.var_1.Int_Comp = 6;
        Proc_6(p->variant.var_1.Enum_Comp, &next->variant.var_1.Enum_Comp);
        next->Ptr_Comp = Ptr_Glob->Ptr_Comp;
        Proc_7(next->variant.var_1.Int_Comp, 10, &next->variant.var_1.Int_Comp);
    } else {
        *p = *p->Ptr_Comp;
    }
}

static void Proc_2(int *r)
{
    int l = *r + 10;
    Enumeration e = Ident_2;
    do
        if (Ch_1_Glob == 'A') { l -= 1; *r = l - Int_Glob; e = Ident_1; }
    while (e != Ident_1);
}

static void Proc_4(void) { int b = Ch_1_Glob == 'A'; Bool_Glob = b | Bool_Glob; Ch_2_Glob = 'B'; }
static void Proc_5(void) { Ch_1_Glob = 'A'; Bool_Glob = 0; }

static void Proc_8(int a1[50], int a2[50][50], int v1, int v2)
{
    int i, l = v1 + 5;
    a1[l] = v2;
    a1[l + 1] = a1[l];
    a1[l + 30] = l;
    for (i = l; i <= l + 1; ++i) a2[l][i] = l;
    a2[l][l - 1] += 1;
    a2[l + 20][l] = a1[l];
    Int_Glob = 5;
}

static Enumeration Func_1(char c1, char c2)
{
    char l1 = c1, l2 = l1;
    if (l2 != c2) return Ident_1;
    Ch_1_Glob = l1;
    return Ident_2;
}

static int Func_2(const char *s1, const char *s2)
{
    int l = 2;
    char c = 'A';
    while (l <= 2)
        if (Func_1(s1[l], s2[l + 1]) == Ident_1) { c = 'A'; l += 1; }
    if (c >= 'W' && c < 'Z') l = 7;
    if (c == 'R') return 1;
    if (strcmp(s1, s2) > 0) { l += 7; Int_Glob = l; return 1; }
    return 0;
}

double dhrystone_dmips(long runs, double *secs)
{
    Rec_Type a, b;
    char s1[31], s2[31];
    int i1 = 0, i2 = 0, i3 = 0;
    Enumeration e;
    long run;
    char ci;
    double t0, dt;
    volatile int sink;

    Next_Ptr_Glob = &a;
    Ptr_Glob = &b;
    Ptr_Glob->Ptr_Comp = Next_Ptr_Glob;
    Ptr_Glob->Discr = Ident_1;
    Ptr_Glob->variant.var_1.Enum_Comp = Ident_3;
    Ptr_Glob->variant.var_1.Int_Comp = 40;
    strcpy(Ptr_Glob->variant.var_1.Str_Comp, "DHRYSTONE PROGRAM, SOME STRING");
    strcpy(s1, "DHRYSTONE PROGRAM, 1'ST STRING");
    Arr_2_Glob[8][7] = 10;
    t0 = now_s();
    for (run = 1; run <= runs; ++run) {
        Proc_5();
        Proc_4();
        i1 = 2;
        i2 = 3;
        strcpy(s2, "DHRYSTONE PROGRAM, 2'ND STRING");
        e = Ident_2;
        Bool_Glob = !Func_2(s1, s2);
        while (i1 < i2) { i3 = 5 * i1 - i2; Proc_7(i1, i2, &i3); i1 += 1; }
        Proc_8(Arr_1_Glob, Arr_2_Glob, i1, i3);
        Proc_1(Ptr_Glob);
        for (ci = 'A'; ci <= Ch_2_Glob; ++ci)
            if (e == Func_1(ci, 'C')) {
                Proc_6(Ident_1, &e);
                strcpy(s2, "DHRYSTONE PROGRAM, 3'RD STRING");
                i2 = (int)run;
                Int_Glob = (int)run;
            }
        i2 = i2 * i1;
        i1 = i2 / i3;
        i2 = 7 * (i2 - i3) - i1;
        Proc_2(&i1);
    }
    dt = now_s() - t0;
    sink = i1 + i2 + i3 + Int_Glob + (int)e;
    (void)sink;
    if (secs) *secs = dt;
    return dt > 0 ? (double)runs / dt / 1757.0 : 0;   /* VAX 11/780 = 1757 Dhrystones/s = 1 DMIPS */
}

/* ======================================================================
 * benchmark modes
 * ====================================================================== */
static const char *const mode_ids[BM_COUNT] = { "benchmark-ac", "benchmark-as", "benchmark-dd", "benchmark-dw", "benchmark-ec",
                                                "benchmark-ep", "benchmark-lc", "benchmark-lp", "benchmark-pc", "benchmark-pp" };
static const char *const mode_desc[BM_COUNT] = {
    "All CPUs concurrently: Dhrystone then Whetstone on every logical CPU at once",
    "All CPUs sequentially: Dhrystone then Whetstone, one logical CPU at a time",
    "Per core D+D then W+W: both SMT threads of a core run Dhrystone, then both run Whetstone",
    "Per core D+W then W+D: one SMT thread runs Dhrystone while its sibling runs Whetstone, then swap",
    "Efficiency cores concurrently", "Efficiency cores one at a time",
    "Logical (SMT sibling) threads concurrently", "Logical (SMT sibling) threads one at a time",
    "Performance (physical) cores concurrently - one thread per core", "Performance (physical) cores one at a time" };

const char *bench_mode_id(bench_mode m) { return m < BM_COUNT ? mode_ids[m] : "benchmark"; }
const char *bench_mode_desc(bench_mode m) { return m < BM_COUNT ? mode_desc[m] : ""; }

typedef struct { int cpu; double secs; char kind; double dmips, mwips; pthread_t t; } job;

static long calib_d, calib_w;
static double calib_secs;

static void calibrate(double secs)
{
    double t;
    if (calib_d && calib_secs == secs) return;   /* re-calibrate when the measurement time changes */
    calib_secs = secs;
    dhrystone_dmips(200000, &t);
    calib_d = (long)(200000 * (secs / (t > 0 ? t : 1e-3)));
    whetstone_mwips(500, &t);
    calib_w = (long)(500 * (secs / (t > 0 ? t : 1e-3)));
    if (calib_d < 1000) calib_d = 1000;
    if (calib_w < 10) calib_w = 10;
}

/* 4.3 Task 31, test hook (SRS_TESTING=1 only): SRS_TEST_BENCH_AFFINITY_DUMP=<file> - each worker thread, once pinned,
   appends its own Cpus_allowed_list line (/proc/thread-self/status) to the file, in one write */
static void affinity_note(void)
{
    const char *t = getenv("SRS_TESTING"), *f = getenv("SRS_TEST_BENCH_AFFINITY_DUMP");
    char l[512];
    FILE *s;
    int fd;
    if (!t || strcmp(t, "1") || !f || f[0] != '/' || !(s = fopen("/proc/thread-self/status", "r"))) return;
    while (fgets(l, sizeof l, s))
        if (!strncmp(l, "Cpus_allowed_list:", 18)) {
            if ((fd = open(f, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644)) >= 0) {
                if (write(fd, l, strlen(l)) < 0) { }
                close(fd);
            }
            break;
        }
    fclose(s);
}

static void *job_main(void *arg)
{
    job *j = arg;
    pin_self(j->cpu);
    affinity_note();
    if (j->kind == 'D' || j->kind == 'B') j->dmips = dhrystone_dmips(calib_d, NULL);
    if (j->kind == 'W' || j->kind == 'B') j->mwips = whetstone_mwips(calib_w, NULL);
    return NULL;
}

static void run_set(job *js, int n)   /* concurrently */
{
    int i;
    for (i = 0; i < n; i++) pthread_create(&js[i].t, NULL, job_main, &js[i]);
    for (i = 0; i < n; i++) pthread_join(js[i].t, NULL);
}

static int sibling_of(int cpu)
{
    char p[128], b[64];
    int a, c;
    snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", cpu);
    if (!rd_str(p, b, sizeof b)) return -1;
    if (sscanf(b, "%d%*[,-]%d", &a, &c) == 2) return a == cpu ? c : a;
    return -1;
}

static const char *cache_dir(void)
{
    static char d[1024];
    const char *h = getenv("HOME");
    snprintf(d, sizeof d, "%s/.cache", h ? h : "/tmp");
    mkdir(d, 0755);   /* recursive: ~/.cache may not exist yet */
    snprintf(d, sizeof d, "%s/.cache/srs", h ? h : "/tmp");
    mkdir(d, 0755);
    return d;
}

/* Hybrid CPUs: Linux lists the efficiency cores of Intel hybrid parts in /sys/devices/cpu_atom/cpus
   (and the performance cores in cpu_core/cpus). Fills is_e[cpu]; returns the number of E-cores. */
int bench_ecores(unsigned char *is_e, int ncpu)
{
    char b[512], *t, *save = NULL;
    int n = 0;
    memset(is_e, 0, (size_t)ncpu);
    if (!rd_str("/sys/devices/cpu_atom/cpus", b, sizeof b) || !*b) return 0;
    for (t = strtok_r(b, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
        int a, z, i;
        if (sscanf(t, "%d-%d", &a, &z) != 2) { if (sscanf(t, "%d", &a) != 1) continue; z = a; }
        for (i = a; i <= z && i < ncpu; i++) if (i >= 0 && !is_e[i]) { is_e[i] = 1; n++; }
    }
    return n;
}

typedef struct { int cpu; double d, w; } brow;

static void render_bench(srs_out *o, bench_mode m, const brow *r, int n, double secs, const char *note, const bench_cmp *cmp, const char *ran_on)
{
    static const int tabs[] = { 80, 200, 320 };
    double td = 0, tw = 0;
    int i;
    char t[160];
    time_t now = time(NULL);
    snprintf(t, sizeof t, "CPU Benchmark [%s]", mode_ids[m] + 10);
    so_siv_header(o, t);
    bench_busy_note(o);   /* 4.3: another program was busy - under the title */
    so_tabs(o, tabs, 3);
    so_kv(o, "Mode", C_TEAL, mode_desc[m]);
    strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", localtime(&now));
    so_kvf(o, "Run", C_GRAY, "%s, %.1f s per measurement", t, secs);
    if (ran_on && *ran_on) { so_f(o, C_TEAL, "Ran on: %s", ran_on); so_par(o); }   /* 4.3 Run on one CCD (whole CPU: no line) */
    if (note) so_kv(o, "Note", C_ORANGE, note);
    so_par(o);
    so_row(o, 3, (const char *const[]){ "CPU", "Dhrystone", "Whetstone" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < n; i++) {
        char c[3][32];
        snprintf(c[0], 32, "CPU-%d", r[i].cpu);
        snprintf(c[1], 32, r[i].d > 0 ? "%.0f DMIPS" : "-", r[i].d);
        snprintf(c[2], 32, r[i].w > 0 ? "%.0f MWIPS" : "-", r[i].w);
        so_row(o, 3, (const char *const[]){ c[0], c[1], c[2] }, (const int[]){ C_LABEL, C_BLACK, C_BLACK });
        td += r[i].d;
        tw += r[i].w;
    }
    so_par(o);
    so_f(o, C_GREEN, note ? "Total (partial)" : "Total"); so_tab(o);   /* a Stopped run sums what it measured */ so_f(o, C_GREEN, "%.0f DMIPS", td); so_tab(o); so_f(o, C_GREEN, "%.0f MWIPS", tw); so_par(o);
    bench_cmp_show(o, cmp);   /* 4.3: vs last / vs best of the totals */
    so_board_footer(o);
}

/* 4.3 (spec 8): the busy-PC figures of the run that just ended. busy_end ends a live run (idempotent: bench_save_render and
   bench_history_add both call it, in either order); busy_last gives the result only when it is younger than 60 s, so a
   result of some earlier run is never reported as this one's. 0 = not measured. */
static int bench_busy(busy_result *r)
{
    busy_end(NULL);
    return busy_last(r);
}

/* no tab, newline or control byte in a name or a TSV field (busy_scan already cleans a program's name: the same rule once more) */
static void clean_ctl(char *b)
{
    for (; *b; b++) if ((unsigned char)*b < 0x20 || *b == 0x7f) *b = '?';
}

/* 4.3: the "Warning: another program ..." line of the run being rendered: bench_save_render sets it around its render calls
   (thread-local: a GPU and a CPU benchmark may render at the same moment in the window), bench_busy_note prints it */
static _Thread_local char g_busy_line[300];
/* 4.3 Task 36: the run conditions' lines, the same way (bench_save_render sets them, bench_busy_note prints them under the busy
   line): "Run conditions: ...", the warning ("" = none), "Run conditions changed during the run: ..." ("" = none) */
static _Thread_local char g_cond_line[640], g_cond_warn[320], g_cond_chg[360];

void bench_busy_note(srs_out *o)
{
    if (!o) return;
    if (g_busy_line[0]) {
        so_t(o, C_ORANGE, g_busy_line);
        so_par(o);
        so_par(o);
    }
    if (g_cond_line[0]) {
        so_t(o, C_GRAY, g_cond_line);
        so_par(o);
        if (g_cond_warn[0]) { so_t(o, C_ORANGE, g_cond_warn); so_par(o); }
        if (g_cond_chg[0]) { so_t(o, C_ORANGE, g_cond_chg); so_par(o); }
        so_par(o);
    }
}

/* the conditions' lines of the run being rendered: the copy busy_begin took at its start (rc_last; none = no line), its
   warning, and what a fresh reading now (busy_cond_now: the same drive) shows changed. Never a refusal: lines only */
static void cond_lines(void)
{
    rc_info st, now;
    char d[300];
    g_cond_line[0] = g_cond_warn[0] = g_cond_chg[0] = 0;
    if (!rc_last(&st)) return;
    rc_line(&st, g_cond_line, sizeof g_cond_line);
    if (!g_cond_line[0]) return;
    clean_ctl(g_cond_line);
    if (rc_warning(&st, d, sizeof d)) snprintf(g_cond_warn, sizeof g_cond_warn, "Warning: %s", d);
    if (busy_cond_now(&now) && rc_diff(&st, &now, d, sizeof d) > 0) {
        clean_ctl(d);
        snprintf(g_cond_chg, sizeof g_cond_chg, "Run conditions changed during the run: %s", d);
    }
}

void bench_save_render(const char *name, void (*fn)(srs_out *, void *), void *ctx, srs_out *o)
{
    char path[1100];
    FILE *f;
    srs_out to;
    busy_result br;
    const char *ln = srs_live_note();   /* 4.0 chain D (IR-10): live CPU settings, one line at the end of every benchmark and GPU test report */
    /* 4.3: another program busy during the run - the render function prints the line right under its title (bench_busy_note) */
    g_busy_line[0] = 0;
    if (bench_busy(&br)) {
        clean_ctl(br.prog);
        if (busy_warning(&br, g_busy_line + 9, sizeof g_busy_line - 9)) memcpy(g_busy_line, "Warning: ", 9);
        else g_busy_line[0] = 0;
    }
    cond_lines();   /* 4.3 Task 36: the run conditions - under the busy line (bench_busy_note); one fresh reading for both renders */
    snprintf(path, sizeof path, "%s/bench-%s.txt", cache_dir(), name);
    if ((f = fopen(path, "w"))) { so_text_init(&to, f); fn(&to, ctx); if (ln[0]) { so_t(&to, C_ORANGE, ln); so_par(&to); } fclose(f); }
    if (o) { fn(o, ctx); if (ln[0]) { so_t(o, C_ORANGE, ln); so_par(o); } }
    g_busy_line[0] = 0;
    g_cond_line[0] = g_cond_warn[0] = g_cond_chg[0] = 0;
}

/* ---- 4.3 (Task 20): vs last / vs best (see bench.h) ---- */
bench_cmp_row *bench_cmp_add(bench_cmp *c, const char *row, const char *label, double v, int dir, const char *fmt, ...)
{
    bench_cmp_row *r;
    va_list ap;
    if (!c || !row || !*row || !isfinite(v) || v <= 0) return NULL;   /* not measured: not in the table at all */
    if (c->n >= BENCH_CMP_MAX) { c->dropped++; return NULL; }
    r = &c->r[c->n++];
    memset(r, 0, sizeof *r);
    snprintf(r->name, sizeof r->name, "%s", row);
    snprintf(r->label, sizeof r->label, "%s", label && *label ? label : row);
    r->v = v;
    r->dir = dir > 0 ? BENCH_HIGHER : dir < 0 ? BENCH_LOWER : BENCH_NODIR;
    va_start(ap, fmt);
    vsnprintf(r->value, sizeof r->value, fmt, ap);
    va_end(ap);
    snprintf(r->last, sizeof r->last, "-");
    snprintf(r->best, sizeof r->best, "-");
    r->clast = r->cbest = C_GRAY;
    return r;
}

/* a cell's colour: within normal variation grey, else green (better) / red (worse) when the row has a direction */
static int cmp_color(int have, double pct, int in_noise, int dir)
{
    if (!have) return C_GRAY;
    if (in_noise) return C_GRAY;
    if (!dir) return C_VALUE;
    return pct * dir < 0 ? C_RED : C_GREEN;
}

/* a compared row's cells, colours and marks from bcmp_compare's answer */
static void cmp_fill(bench_cmp_row *r, const bcmp_cmp *k)
{
    size_t l;
    bcmp_cells(k, r->last, sizeof r->last, r->best, sizeof r->best);
    r->clast = cmp_color(k->have_last, k->vs_last_pct, k->in_noise_last, r->dir);
    r->cbest = cmp_color(k->have_best, k->vs_best_pct, k->in_noise_best, r->dir);
    if (k->have_last && k->in_noise_last) { l = strlen(r->last); snprintf(r->last + l, sizeof r->last - l, " ~"); }
    if (k->have_best && k->in_noise_best) { l = strlen(r->best); snprintf(r->best + l, sizeof r->best - l, " ~"); }
    if (k->have_last && k->last_busy) { l = strlen(r->last); snprintf(r->last + l, sizeof r->last - l, " (busy)"); }
    r->have_last = k->have_last;
    r->have_best = k->have_best;
    r->in_noise_last = k->have_last && k->in_noise_last;
    r->in_noise_best = k->have_best && k->in_noise_best;
    r->vs_last_pct = k->vs_last_pct;
    r->vs_best_pct = k->vs_best_pct;
    r->in_noise = r->in_noise_last || r->in_noise_best;
    r->legacy = k->legacy;
    r->last_busy = k->have_last && k->last_busy;
    r->noise_pct = k->noise_pct;
}

void bench_cmp_run(bench_cmp *c, const char *test, const char *params, int save)
{
    bcmp_row rows[BENCH_CMP_MAX];
    char at[24] = "";   /* the time stamp on this run's saved lines: they are "the run itself", whatever another process appends */
    int i, n = 0, first = -1;
    if (!c || !test) return;
    busy_end(NULL);   /* the busy figures bcmp_save reads (busy_last) are this run's */
    for (i = 0; i < c->n; i++) {
        if (c->r[i].done) continue;
        if (c->r[i].keep_out) { c->r[i].done = 1; continue; }   /* shown with "-", never saved or compared */
        if (first < 0) first = i;
        snprintf(rows[n].row, sizeof rows[n].row, "%s", c->r[i].name);
        rows[n].v = c->r[i].v;
        rows[n].dir = c->r[i].dir;
        n++;
    }
    if (!n) return;
    if (save) bcmp_save_at(test, params ? params : "", rows, n, -1, at);   /* a row that was not measured (0, not finite) is never written */
    for (i = first, n = 0; i < c->n; i++) {
        bench_cmp_row *r = &c->r[i];
        bcmp_cmp k;
        if (r->done) continue;   /* (keep_out rows were marked done above) */
        r->done = 1;
        r->have = bcmp_compare_at(test, params ? params : "", &rows[n++], at, &k) == 1;   /* not saved ("" too when the file could not be written): nothing to drop */
        if (!r->have) continue;
        cmp_fill(r, &k);
        if (!c->note[0] && k.settings_note[0]) snprintf(c->note, sizeof c->note, "%s - see Boot Check", k.settings_note);
        if (!c->cond_note[0] && k.cond_note[0]) snprintf(c->cond_note, sizeof c->cond_note, "%s", k.cond_note);   /* Task 36 */
    }
}

int bench_cmp_row_now(const char *test, const char *options, const char *time, const char *row, double v, int dir, bench_cmp_row *r,
                      char *note, size_t nn, char *cnote, size_t cn)
{
    bcmp_row b;
    bcmp_cmp k;
    if (note && nn) note[0] = 0;
    if (cnote && cn) cnote[0] = 0;
    if (!r) return 0;
    memset(r, 0, sizeof *r);
    snprintf(r->name, sizeof r->name, "%s", row ? row : "");
    snprintf(r->label, sizeof r->label, "%s", r->name);
    r->v = v;
    r->dir = dir > 0 ? BENCH_HIGHER : dir < 0 ? BENCH_LOWER : BENCH_NODIR;
    snprintf(r->last, sizeof r->last, "-");
    snprintf(r->best, sizeof r->best, "-");
    r->clast = r->cbest = C_GRAY;
    r->done = 1;
    snprintf(b.row, sizeof b.row, "%s", r->name);
    b.v = v;
    b.dir = r->dir;
    r->have = (time && time[0] ? bcmp_compare_at(test, options ? options : "", &b, time, &k) : bcmp_compare(test, options ? options : "", &b, &k)) == 1;
    r->noise_pct = k.noise_pct;
    if (!r->have) return 0;
    cmp_fill(r, &k);
    if (note && nn && k.settings_note[0]) snprintf(note, nn, "%s", k.settings_note);
    if (cnote && cn && k.cond_note[0]) snprintf(cnote, cn, "%s", k.cond_note);   /* Task 36 */
    return 1;
}

const char *bench_cmp_flavour(void) { return bcmp_flavour(); }

void bench_cmp_show(srs_out *o, const bench_cmp *c)
{
    int tabs[3], i, any = 0, noise = 0, legacy = 0, busy = 0;
    size_t w = 0;
    double lo = 0, hi = 0;
    char b[200];
    if (!o || !c || c->n <= 0) return;
    for (i = 0; i < c->n; i++) if (strlen(c->r[i].label) > w) w = strlen(c->r[i].label);   /* the first column fits the longest label */
    tabs[0] = w * 7 + 21 > 250 ? (int)(w * 7 + 21) : 250;
    if (tabs[0] > (int)(sizeof c->r[0].label - 1) * 7 + 21) tabs[0] = (int)(sizeof c->r[0].label - 1) * 7 + 21;   /* the longest label a row can hold (560 cut GPU Compute's 80-character rows out of line) */
    tabs[1] = tabs[0] + 180;
    tabs[2] = tabs[1] + 140;
    so_par(o);
    so_b(o, C_TEAL, "Compared with earlier runs");
    so_par(o);
    so_tabs(o, tabs, 3);
    so_row(o, 4, (const char *const[]){ "Row", "This run", "vs last", "vs best" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < c->n; i++) {
        const bench_cmp_row *r = &c->r[i];
        so_row(o, 4, (const char *const[]){ r->label, r->value, r->last, r->best }, (const int[]){ C_VALUE, C_BLACK, r->clast, r->cbest });
        if (!r->have) continue;
        any = 1;
        legacy |= r->legacy;
        busy |= r->last_busy;
        if (r->in_noise) {
            if (!noise || r->noise_pct < lo) lo = r->noise_pct;
            if (!noise || r->noise_pct > hi) hi = r->noise_pct;
            noise = 1;
        }
    }
    if (c->dropped) {
        snprintf(b, sizeof b, "%d more measured row%s not in this table (it holds %d): not compared and not kept for later comparisons.",
                 c->dropped, c->dropped == 1 ? " is" : "s are", BENCH_CMP_MAX);
        so_note(o, b);
    }
    for (i = 0; i < c->n; i++) if (c->r[i].keep_out) break;
    if (i < c->n) so_note(o, "A row with \"(not valid)\" is shown but never compared or kept for later comparisons.");
    if (!any) {
        so_note(o, "Nothing to compare with yet: vs last and vs best start with the next run of the same test with the same options and build.");
        return;
    }
    so_note(o, "vs last = the newest earlier run, vs best = the best earlier run while no other program was busy; both of the same "
               "test with the same options and build. + means this run's number is higher; green is better, red is worse "
               "(for times and latencies lower is better).");
    if (noise) {
        if (hi - lo < 0.05) snprintf(b, sizeof b, "~ = within normal variation (inside this row's usual run-to-run spread, +/- %.1f %%), shown in grey.", hi);
        else snprintf(b, sizeof b, "~ = within normal variation (inside each row's usual run-to-run spread, +/- %.1f to %.1f %%), shown in grey.", lo, hi);
        so_note(o, b);
    }
    if (busy) { so_t(o, C_ORANGE, "(busy) vs last: that run was marked busy (other programs were using the CPU), so its result was likely lower than this PC can do."); so_par(o); }
    if (legacy) so_note(o, "older run: compared with the Benchmark History from before SRS 4.3 (no newer run with the same options and build yet).");
    if (c->note[0]) { so_t(o, C_ORANGE, c->note); so_par(o); }
    if (c->cond_note[0]) { so_t(o, C_ORANGE, c->cond_note); so_par(o); }   /* 4.3 Task 36: like the settings note */
}

#if defined(__linux__)
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
/* the lock lives in the user's own folder: $XDG_RUNTIME_DIR/srs, else ~/.cache/srs; never in a world-shared /tmp.
   The folder must be a real directory owned by this user and not writable by others; the file is opened with
   O_NOFOLLOW (a planted symlink is refused). NULL = no lock (no such folder): the run simply takes no lock. */
static const char *lock_path(void)
{
    static char p[1100];
    const char *t = getenv("SRS_TEST_BENCH_LOCK"), *r = getenv("XDG_RUNTIME_DIR"), *h = getenv("HOME");
    char d[1060];
    struct stat st;
    if (t && *t) return t;
    if (r && *r) snprintf(d, sizeof d, "%s/srs", r);
    else if (h && *h) { snprintf(d, sizeof d, "%s/.cache", h); mkdir(d, 0700); snprintf(d, sizeof d, "%s/.cache/srs", h); }
    else return NULL;
    mkdir(d, 0700);
    if (lstat(d, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 022)) return NULL;
    snprintf(p, sizeof p, "%s/bench.lock", d);
    return p;
}

static FILE *lock_open(int write)
{
    const char *p = lock_path();
    int fd;
    FILE *f;
    if (!p) return NULL;
    fd = open(p, write ? O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC : O_RDONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return NULL;
    if (!(f = fdopen(fd, write ? "w" : "r"))) { close(fd); return NULL; }
    return f;
}

static int lock_read(int *pid, char *who, size_t wn)
{
    FILE *f = lock_open(0);
    char line[200] = "";
    int n = 0;
    *pid = 0;
    if (who && wn) who[0] = 0;
    if (!f) return 0;
    if (fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (sscanf(line, "%d %n", pid, &n) >= 1 && who && wn) snprintf(who, wn, "%s", line + n);
    }
    fclose(f);
    return *pid > 0;
}

int bench_lock_other(char *who, size_t wn, int *pid)
{
    int p;
    if (!lock_read(&p, who, wn)) return 0;
    if (pid) *pid = p;
    if (p == (int)getpid()) return 0;
    if (kill((pid_t)p, 0) < 0 && errno == ESRCH) return 0;   /* stale: that process is gone */
    return 1;
}

int bench_lock_holder(char *who, size_t wn)
{
    int p;
    if (!lock_read(&p, who, wn)) return 0;
    if (p != (int)getpid() && kill((pid_t)p, 0) < 0 && errno == ESRCH) { if (who && wn) who[0] = 0; return 0; }   /* stale */
    return 1;
}

static char g_lock_prev[200];   /* the other live holder's line, put back when this run ends */

void bench_lock_take(const char *test)
{
    FILE *f;
    char who[100];
    int p;
    g_lock_prev[0] = 0;
    if (bench_lock_other(who, sizeof who, &p)) snprintf(g_lock_prev, sizeof g_lock_prev, "%d %s\n", p, who);
    if (!(f = lock_open(1))) return;
    fprintf(f, "%d %s\n", (int)getpid(), test && *test ? test : "a benchmark");
    fclose(f);
}

void bench_lock_release(void)
{
    int p;
    FILE *f;
    if (!lock_read(&p, NULL, 0) || p != (int)getpid()) return;
    if (g_lock_prev[0] && sscanf(g_lock_prev, "%d", &p) == 1 && !(kill((pid_t)p, 0) < 0 && errno == ESRCH) && (f = lock_open(1))) {
        fputs(g_lock_prev, f);   /* two holders: the other one's lock stays */
        fclose(f);
    } else if (lock_path()) unlink(lock_path());
    g_lock_prev[0] = 0;
}
#else
int bench_lock_other(char *who, size_t wn, int *pid) { (void)who; (void)wn; if (pid) *pid = 0; return 0; }
int bench_lock_holder(char *who, size_t wn) { if (who && wn) who[0] = 0; return 0; }
void bench_lock_take(const char *test) { (void)test; }
void bench_lock_release(void) {}
#endif

static volatile int *g_bench_cancel;
void bench_set_cancel(volatile int *cancel) { g_bench_cancel = cancel; }
static int g_test_stop;   /* test hook (SRS_TESTING=1, SRS_TEST_BENCH_STOP_ROWS=N): the one-CPU-at-a-time modes act as Stopped after N CPUs */
int bench_cancelled(void) { return g_test_stop || (g_bench_cancel && *g_bench_cancel); }

typedef struct { bench_mode m; brow *r; int n; double secs; const char *note; bench_cmp cmp; char ran_on[48]; } bctx;
static void bench_fn(srs_out *o, void *c) { bctx *b = c; render_bench(o, b->m, b->r, b->n, b->secs, b->note, &b->cmp, b->ran_on); }

/* ---- 4.3 Task 31 (spec F4): Run on one CCD (bench.h) ---- */
_Static_assert(X3D_RUN_ALL == -1, "bench.h and bench_cachemem.h document whole CPU as -1");
#define X3D_RUN_CPUS_MAX 8192   /* x3d_cache.c's CPU limit */
void bench_cpu_cfg_default(bench_cpu_cfg *c) { memset(c, 0, sizeof *c); c->ccd = X3D_RUN_ALL; }

int bench_params_ccd(char *params, size_t n, int ccd)
{
    char w[24];
    size_t l;
    if (ccd < 0 || !params) return 1;   /* whole CPU: the settings stay exactly as before 4.3 */
    snprintf(w, sizeof w, " ccd=%d", ccd);
    l = strlen(params);
    if (l + strlen(w) + 1 > n) return 0;
    memcpy(params + l, w, strlen(w) + 1);
    return 1;
}

int bench_test_ccd(int ccd)
{
    const char *t = getenv("SRS_TESTING"), *v = getenv("SRS_TEST_BENCH_CCD"), *d;
    if (ccd != X3D_RUN_ALL || !t || strcmp(t, "1") || !v || !*v || strlen(v) > 2) return ccd;
    for (d = v; *d; d++) if (!isdigit((unsigned char)*d)) return ccd;
    return atoi(v);
}

int bench_ccd_cpus(int ccd, int *cpus, int max, char *label, size_t ln, char *why, size_t wn)
{
    x3d_info *x;
    char arg[24];
    int got = X3D_RUN_ALL, n, i, k = 0, *all;
    cpu_set_t mine;
    if (label && ln) label[0] = 0;
    if (why && wn) why[0] = 0;
    if (ccd == X3D_RUN_ALL) return 0;
    if (!cpus || max <= 0) return -1;
    x = calloc(1, sizeof *x);
    all = calloc(X3D_RUN_CPUS_MAX, sizeof *all);
    if (!x || !all) { free(x); free(all); if (why && wn) snprintf(why, wn, "out of memory"); return -1; }
    x3d_read(x);
    snprintf(arg, sizeof arg, "ccd%d", ccd);
    /* offered only on a two-CCD AMD chip (x3d_run_parse); then that CCD's online CPUs */
    n = ccd >= 0 && !x3d_run_parse(arg, x, &got) && got == ccd ? x3d_run_cpus(x, ccd, all, X3D_RUN_CPUS_MAX) : 0;
    if (n <= 0) {
        if (why && wn) snprintf(why, wn, "CCD %d is not on this CPU - running on one CCD is only for AMD CPUs with two CCDs "
                                "(the setting may come from another PC). Run it on the whole CPU.", ccd);
        free(x); free(all);
        return -1;
    }
    /* only the CPUs this process may use (taskset, a cgroup): a worker never asks for a CPU it cannot have */
    if (sched_getaffinity(0, sizeof mine, &mine)) CPU_ZERO(&mine);
    for (i = 0; i < n && k < max; i++) if (all[i] < CPU_SETSIZE && CPU_ISSET(all[i], &mine)) cpus[k++] = all[i];
    if (!k) {
        if (why && wn) snprintf(why, wn, "SRS may not use the CPUs of CCD %d (taskset or a cgroup keeps it off them). "
                                "Run it on the whole CPU.", ccd);
        free(x); free(all);
        return -1;
    }
    if (label && ln) x3d_run_label(x, ccd, label, ln);
    free(x); free(all);
    return k;
}

/* 4.2.2: the Benchmark History result of a CPU Benchmark run: totals, then the slowest and the fastest CPU.
   CPUs are ranked by Dhrystone (by Whetstone when no Dhrystone was measured); a kind that was not measured is left
   out, never shown as 0. A Stopped run says "(partial)". */
static void cpu_hist_text(char *b, size_t bn, const brow *r, int n, int partial)
{
    double td = 0, tw = 0;
    int i, lo = -1, hi = -1, hasd = 0, haswv = 0;
    const char *pre = partial ? "(partial) " : "";
    for (i = 0; i < n; i++) { td += r[i].d; tw += r[i].w; if (r[i].d > 0) hasd = 1; if (r[i].w > 0) haswv = 1; }
    if (!hasd && !haswv) { snprintf(b, bn, "%snothing measured", pre); return; }
    for (i = 0; i < n; i++) {
        double v = hasd ? r[i].d : r[i].w;
        if (v <= 0) continue;
        if (lo < 0 || v < (hasd ? r[lo].d : r[lo].w)) lo = i;
        if (hi < 0 || v > (hasd ? r[hi].d : r[hi].w)) hi = i;
    }
    {
        char tot[96] = "", ex[2][128];
        const int idx[2] = { lo, hi };
        int k;
        if (hasd) snprintf(tot, sizeof tot, "%.0f DMIPS", td);
        if (haswv) { size_t l = strlen(tot); snprintf(tot + l, sizeof tot - l, "%s%.0f MWIPS", l ? ", " : "", tw); }
        for (k = 0; k < 2; k++) {
            const brow *x = &r[idx[k]];
            char v[64] = "";
            if (x->d > 0) snprintf(v, sizeof v, "%.0f DMIPS", x->d);
            if (x->w > 0) { size_t l = strlen(v); snprintf(v + l, sizeof v - l, "%s%.0f MWIPS", l ? " / " : "", x->w); }
            snprintf(ex[k], sizeof ex[k], "%s CPU-%d %s", k ? "highest" : "lowest", x->cpu, v);
        }
        snprintf(b, bn, "%s%s; %s, %s", pre, tot, ex[0], ex[1]);
    }
}

int bench_run(bench_mode m, double secs, srs_out *o) { return bench_run_cfg(m, secs, NULL, o); }

int bench_run_cfg(bench_mode m, double secs, const bench_cpu_cfg *cfg, srs_out *o)
{
    int ncpu = burn_ncpu(), i, n = 0;
    brow r[BURN_MAXCPU];
    job js[BURN_MAXCPU];
    bctx c;
    unsigned char is_e[BURN_MAXCPU], on[BURN_MAXCPU];   /* on: a CPU of the chosen CCD (Run on) */
    int ne, stop_rows, ccd = bench_test_ccd(cfg ? cfg->ccd : X3D_RUN_ALL), ccpu[BURN_MAXCPU], nc;
    char ran_on[48], why[256];
    /* 4.3 Run on one CCD: a CCD this CPU does not have is refused before anything starts; else only its CPUs run */
    nc = bench_ccd_cpus(ccd, ccpu, BURN_MAXCPU, ran_on, sizeof ran_on, why, sizeof why);
    if (nc < 0) { if (o) so_err(o, why); return -1; }
    memset(on, nc == 0, sizeof on);   /* whole CPU: every CPU, as before */
    for (i = 0; i < nc; i++) if (ccpu[i] < BURN_MAXCPU) on[ccpu[i]] = 1;
    bench_no_page_merge();
    if (ncpu > BURN_MAXCPU) ncpu = BURN_MAXCPU;
    ne = bench_ecores(is_e, ncpu);
    if ((m == BM_EC || m == BM_EP) && !ne) {
        if (o) so_err(o, "No efficiency cores detected (Linux lists them in /sys/devices/cpu_atom/cpus on hybrid CPUs)");
        return -1;
    }
    {
        const char *t = getenv("SRS_TESTING"), *v = getenv("SRS_TEST_BENCH_STOP_ROWS");
        stop_rows = t && !strcmp(t, "1") && v ? atoi(v) : 0;
        g_test_stop = 0;
    }
    busy_begin(BUSY_CPU_RUN);   /* 4.3: other programs busy during the run (every path below renders a result) */
    busy_cond_begin(o, NULL);   /* 4.3 Task 36: the run conditions; a command-line run warns on stderr now */
    calibrate(secs);
    memset(r, 0, sizeof r);
    memset(js, 0, sizeof js);
    switch (m) {
    case BM_AC: case BM_PC: case BM_LC: case BM_EC:
        for (i = 0; i < ncpu; i++) {
            int sib = sibling_of(i), primary = sib < 0 || i < sib;
            if (!on[i]) continue;   /* Run on: not a CPU of the chosen CCD */
            if ((m == BM_PC && (!primary || is_e[i])) || (m == BM_LC && primary)) continue;
            if (m == BM_EC && !is_e[i]) continue;
            js[n].cpu = i; js[n].kind = 'D'; n++;
        }
        if (bench_cancelled()) { n = 0; break; }
        run_set(js, n);
        for (i = 0; i < n; i++) { js[i].kind = 'W'; r[i].cpu = js[i].cpu; r[i].d = js[i].dmips; }
        if (bench_cancelled()) break;   /* Dhrystone measured, Whetstone not */
        run_set(js, n);
        for (i = 0; i < n; i++) r[i].w = js[i].mwips;
        break;
    case BM_AS: case BM_PP: case BM_LP: case BM_EP:
        for (i = 0; i < ncpu; i++) {
            int sib = sibling_of(i), primary = sib < 0 || i < sib;
            if (!on[i]) continue;
            if ((m == BM_PP && (!primary || is_e[i])) || (m == BM_LP && primary)) continue;
            if (m == BM_EP && !is_e[i]) continue;
            if (bench_cancelled()) break;
            js[0].cpu = i; js[0].kind = 'B';
            run_set(js, 1);
            r[n].cpu = i; r[n].d = js[0].dmips; r[n].w = js[0].mwips;
            n++;
            if (stop_rows > 0 && n >= stop_rows) g_test_stop = 1;
        }
        break;
    case BM_DD: case BM_DW:
        for (i = 0; i < ncpu; i++) {
            int sib = sibling_of(i);
            if (!on[i]) continue;
            if (nc > 0 && sib >= 0 && (sib >= BURN_MAXCPU || !on[sib])) sib = -1;   /* (a sibling is always on the same CCD) */
            if (sib >= 0 && sib < i) continue;
            if (bench_cancelled()) break;
            js[0].cpu = i; js[1].cpu = sib < 0 ? i : sib;
            if (m == BM_DD) {
                js[0].kind = js[1].kind = 'D'; run_set(js, sib < 0 ? 1 : 2);
                r[n].cpu = i; r[n].d = js[0].dmips; r[n + 1].cpu = js[1].cpu; r[n + 1].d = js[1].dmips;
                js[0].kind = js[1].kind = 'W'; run_set(js, sib < 0 ? 1 : 2);
                r[n].w = js[0].mwips; r[n + 1].w = js[1].mwips;
            } else {
                js[0].kind = 'D'; js[1].kind = 'W'; run_set(js, sib < 0 ? 1 : 2);
                r[n].cpu = i; r[n].d = js[0].dmips; r[n + 1].cpu = js[1].cpu; r[n + 1].w = js[1].mwips;
                js[0].kind = 'W'; js[1].kind = 'D'; run_set(js, sib < 0 ? 1 : 2);
                r[n].w = js[0].mwips; r[n + 1].d = js[1].dmips;
            }
            n += sib < 0 ? 1 : 2;
        }
        break;
    default: break;
    }
    memset(&c, 0, sizeof c);
    c.m = m; c.r = r; c.n = n; c.secs = secs;
    snprintf(c.ran_on, sizeof c.ran_on, "%s", ran_on);   /* "" = whole CPU (no line) */
    c.note = bench_cancelled() ? "Stopped before the end - the CPUs not listed (and empty cells) were not measured" : NULL;
    {   /* 4.2.2: one Benchmark History line per run, like the other benchmarks; a run Stopped before any CPU was measured is no result (as for IPI Delay) */
        char params[96], res[400];
        double td = 0, tw = 0;
        snprintf(params, sizeof params, "mode=%s seconds=%g cpus=%d", mode_ids[m], secs, n);
        bench_params_ccd(params, sizeof params, ccd);   /* " ccd=1" last, only on one CCD (96 bytes: always room) */
        cpu_hist_text(res, sizeof res, r, n, bench_cancelled());
        /* 4.3: the totals (D-19's rows "total DMIPS" / "total MWIPS"). A Stopped run's totals are partial sums: no rows at
           all (never saved - they would be a "last" far below the PC - and no comparison that reads like a slow PC) */
        for (i = 0; i < n; i++) { td += r[i].d; tw += r[i].w; }
        if (!bench_cancelled()) {
            bench_cmp_add(&c.cmp, "total DMIPS", "Total, Dhrystone", td, BENCH_HIGHER, "%.0f DMIPS", td);   /* a mode without */
            bench_cmp_add(&c.cmp, "total MWIPS", "Total, Whetstone", tw, BENCH_HIGHER, "%.0f MWIPS", tw);   /* it: 0, left out */
        }
        bench_cmp_run(&c.cmp, mode_ids[m], params, !bench_cancelled());   /* (a Stopped run added no rows) */
        bench_save_render(mode_ids[m], bench_fn, &c, o);
        if (n > 0) bench_history_add(mode_ids[m], params, res);
    }
    {
        int stopped = bench_cancelled();
        g_test_stop = 0;
        return stopped ? 1 : 0;
    }
}

/* ======================================================================
 * the question asked before a benchmark starts
 * ====================================================================== */
static void ask_time(double s, char *b, size_t n)
{
    if (s < 1) snprintf(b, n, "under a second");
    else if (s < 1.5) snprintf(b, n, "about a second");
    else if (s < 90) snprintf(b, n, "about %.0f seconds", s);
    else if (s < 5400) snprintf(b, n, "about %.0f minutes", s / 60);
    else snprintf(b, n, "about %.1f hours", s / 3600);
}

static void ask_count(double v, char *b, size_t n)   /* 1e9 -> "1 billion" */
{
    if (v >= 1e9 && v == (double)(long long)(v / 1e9) * 1e9) snprintf(b, n, "%.0f billion", v / 1e9);
    else if (v >= 1e6 && v == (double)(long long)(v / 1e6) * 1e6) snprintf(b, n, "%.0f million", v / 1e6);
    else snprintf(b, n, "%.0f", v);
}

static const char *const ask_oc = "An unstable overclock or undervolt can crash the PC under this load. ";

/* 4.3 Task 33: the CPU Benchmark's question (BA_BENCH) for a run on one CCD (ccd_k > 0): the text above counts the whole
   CPU's threads; on one CCD only k CPU threads (bench_ccd_cpus' count) take part, so the count and the time follow that
   CCD: "on 8 CPU threads of CCD 1, ...". A mode that keeps only some CPUs (physical / logical cores) keeps the same share
   of the CCD (two-CCD chips have the same CPUs on both CCDs). Changes body in place; a text this does not recognise gets
   a sentence added instead. (Until 4.3's merge this was cli.c's srs_runon_ask_fix, called by the command line and the
   window after bench_ask_text; the words are the same. tests/run-on-cli-test.sh checks them for modes as, pc and dd.) */
static void ask_ccd(int mode, double secs, int k, const char *label, char *body, size_t bn)
{
    char out[2400], t[64], *p = body, *q, *e;
    long nall = -1;
    int ncpu = burn_ncpu(), nk, conc = mode == BM_AC || mode == BM_PC || mode == BM_LC || mode == BM_EC;
    size_t l;
    if (k <= 0 || !label || !label[0] || !bn) return;
    if (ncpu > BURN_MAXCPU) ncpu = BURN_MAXCPU;
    for (; (p = strstr(p, " on ")); p += 4)   /* " on <n> CPU thread" */
        if (isdigit((unsigned char)p[4])) { nall = strtol(p + 4, &q, 10); if (!strncmp(q, " CPU thread", 11)) break; nall = -1; }
    if (nall < 1) {
        l = strlen(body);
        snprintf(body + l, bn - l, "\n\nRun on %s: only its %d CPU thread%s take part.", label, k, k == 1 ? "" : "s");
        return;
    }
    nk = nall >= ncpu ? k : (int)((nall * k + ncpu / 2) / ncpu);
    if (nk < 1) nk = 1;
    q += 11;
    if (*q == 's') q++;
    l = (size_t)(p - body);
    snprintf(out, sizeof out, "%.*s on %d CPU thread%s of %s", (int)l, body, nk, nk == 1 ? "" : "s", label);
    if (!conc && (e = strstr(q, "per measurement: ")) && strstr(e, ". ")) {   /* one CPU (or one core) at a time: the time follows */
        double s = (mode == BM_DD || mode == BM_DW ? (strstr(body, "two halves of one core") ? (k + 1) / 2 : k) : nk) * 2 * secs + 0.5;
        ask_time(s, t, sizeof t);
        e += 17;
        l = strlen(out);
        snprintf(out + l, sizeof out - l, "%.*s%s%s", (int)(e - q), q, t, strstr(e, ". "));
    } else {
        l = strlen(out);
        snprintf(out + l, sizeof out - l, "%s", q);
    }
    snprintf(body, bn, "%s", out);
}

int bench_ask_text(const bench_ask *a, char *title, size_t tn, char *body, size_t bn)
{
    int ncpu = burn_ncpu(), heavy = 0;
    char t[64];
    if (ncpu > BURN_MAXCPU) ncpu = BURN_MAXCPU;
    if (ncpu < 1) ncpu = 1;
    if (a->kind == BA_BENCH) {
        bench_mode m = (bench_mode)a->mode;
        unsigned char is_e[BURN_MAXCPU];
        int i, n = 0, cores = 0, smt = 0, conc = m == BM_AC || m == BM_PC || m == BM_LC || m == BM_EC;
        double s;
        if (a->mode < 0 || m >= BM_COUNT) return -1;   /* also nothing chosen (-1 from a combo box) */
        bench_ecores(is_e, ncpu);
        for (i = 0; i < ncpu; i++) {
            int sib = sibling_of(i), primary = sib < 0 || i < sib;
            if (sib >= 0) smt = 1;
            if (primary) cores++;
            if ((m == BM_PC || m == BM_PP) && (!primary || is_e[i])) continue;
            if ((m == BM_LC || m == BM_LP) && primary) continue;
            if ((m == BM_EC || m == BM_EP) && !is_e[i]) continue;
            n++;
        }
        if (n == 0) return -1;   /* e.g. no efficiency cores: the run only says so */
        s = conc ? 2 * a->secs + 0.5 : m == BM_DD || m == BM_DW ? cores * 2 * a->secs + 0.5 : n * 2 * a->secs + 0.5;
        heavy = conc && n * 2 >= ncpu && n > 1;
        ask_time(s, t, sizeof t);
        snprintf(title, tn, "Start the CPU Benchmark (mode %s)?", mode_ids[m] + 10);
        snprintf(body, bn, "It runs Dhrystone (whole-number work) and then Whetstone (floating-point work) in mode %s - %s - "
                 "on %d CPU thread%s, %.1f s per measurement: %s. %s\n\n%sClose other programs for accurate results.",
                 mode_ids[m] + 10, mode_desc[m], n, n == 1 ? "" : "s", a->secs, t,
                 conc ? (n == 1 ? "One CPU thread is busy." : "These CPU threads are 100% busy at the same time.") :
                 (m == BM_DD || m == BM_DW) && smt ? "Two CPU threads (the two halves of one core) are busy at a time." :
                 "Only one CPU thread is busy at a time (light load).", heavy ? ask_oc : "");
        if (a->ccd_k > 0) ask_ccd(a->mode, a->secs, a->ccd_k, a->ccd_label, body, bn);   /* Run on one CCD: its threads */
        return heavy;
    }
    if (a->kind == BA_IPI) {
        int n = a->cpus > 0 && a->cpus < ncpu ? a->cpus : ncpu, rounds = a->rounds > 0 ? a->rounds : 20000;
        double pairs = n * (n - 1) / 2.0;
        if (n < 2) return -1;   /* one CPU: no pair to measure, nothing is loaded */
        ask_time(pairs * (rounds * 3 * 80e-9 + 5e-4) + 0.2, t, sizeof t);
        snprintf(title, tn, "Start the CPU IPI Delay test?");
        snprintf(body, bn, "It measures how long two CPU threads take to pass a small piece of memory back and forth, for every "
                 "pair of the first %d CPU threads (%.0f pair%s, %d round trips each): %s. Two CPU threads are busy at a time "
                 "(light load).\n\nClose other programs for steadier numbers.", n, pairs, pairs == 1 ? "" : "s", rounds, t);
        return 0;
    }
    if (a->kind == BA_LAT) {
        double mem = ceil(a->max_mb / 2) * 2;   /* 4.2: the buffer is whole 2 MiB blocks, at least one */
        if (mem < 2) mem = 2;
        ask_time(2 * (0.5 + a->max_mb / 100), t, sizeof t);   /* the walk runs twice */
        snprintf(title, tn, "Start the Memory Latency test?");
        snprintf(body, bn, "It times random memory reads twice, on ordinary 4 KiB memory pages and on 2 MiB pages, over blocks from "
                 "4 KB up to %.0f MB: %s on one CPU thread (light load). It uses up to %.0f MB of memory at a time.\n\n"
                 "Close other programs for steadier numbers.", a->max_mb, t, mem);
        return 0;
    }
    if (a->kind == BA_PI) {
        int th = a->algo == PI_AGM ? 1 : a->threads < 1 ? 1 : a->threads > ncpu ? ncpu : a->threads;
        double one = 3.0 * pow(a->digits / 1e6, 1.2) * (a->algo == PI_AGM ? 4.3 : 1), mb = a->digits * 48 / 1e6 + 4;
        char d[64], g[64], mem[64], load[80];
        size_t l, i, k = 0;
        heavy = a->digits >= 8e6 || (th >= ncpu && ncpu > 1);
        ask_time(one, t, sizeof t);
        snprintf(d, sizeof d, "%.0f", a->digits);
        for (l = strlen(d), i = 0; i < l && k + 2 < sizeof g; i++) { if (i && (l - i) % 3 == 0) g[k++] = ','; g[k++] = d[i]; }
        g[k] = 0;   /* 33554432 -> 33,554,432 */
        if (mb >= 1000) snprintf(mem, sizeof mem, "%.1f GB", mb / 1000); else snprintf(mem, sizeof mem, "%.0f MB", mb);
        if (th == 1) snprintf(load, sizeof load, "One CPU thread is busy.");
        else if (th >= ncpu) snprintf(load, sizeof load, "All %d CPU threads are 100%% busy.", th);
        else snprintf(load, sizeof load, "%d CPU threads are busy.", th);
        snprintf(title, tn, "Start SRS Pi (%s digits)?", g);
        snprintf(body, bn, "It works out pi to %s decimal places with the %s method and checks every digit: %s on one thread "
                 "of a current desktop CPU%s (older CPUs take longer). %s It needs up to about %s of memory.\n\n%s%s"
                 "It can be stopped at any time. Close other programs for accurate results.",
                 g, a->algo == PI_AGM ? "Gauss-Legendre / AGM" : "Chudnovsky", t,
                 th > 1 ? "; more threads make it faster" : "", load, mem,
                 a->digits >= 8e6 ? "This is a long run that uses a lot of memory. " : "", heavy ? ask_oc : "");
        return heavy;
    }
    if (a->kind == BA_CRYPTO) {
        int th = a->threads < 1 || a->threads > ncpu ? ncpu : a->threads;
        char load[120];
        heavy = th >= ncpu && ncpu > 1;
        ask_time((a->all_only ? 4 : 8) * a->secs + 0.3, t, sizeof t);
        if (th == 1 && !a->all_only) snprintf(load, sizeof load, "Each test runs on one CPU thread (light load).");
        else if (a->all_only) snprintf(load, sizeof load, "Each test runs on %d threads at once only (All Cores: the 1-thread pass is skipped)%s.", th,
                                       heavy ? " - every CPU thread 100% busy" : "");
        else snprintf(load, sizeof load, "Each test runs on one CPU thread and then on %d threads at once%s.", th,
                      heavy ? " (every CPU thread 100% busy)" : "");
        snprintf(title, tn, "Start the Crypto benchmark?");
        snprintf(body, bn, "It checks the official AES and SHA-256 test vectors, then measures AES-128 encryption and SHA-256 "
                 "speed with the CPU's crypto instructions and in plain C, %.1f s per measurement: %s. %s\n\n%s"
                 "Close other programs for accurate results.", a->secs, t, load, heavy ? ask_oc : "");
        return heavy;
    }
    if (a->kind == BA_PRIME) {
        int th = a->threads < 1 || a->threads > ncpu ? ncpu : a->threads;
        double one = 0.37 * pow(a->limit / 1e9, 1.05);
        char lim[64];
        heavy = a->limit >= 1e10 || (th >= ncpu && ncpu > 1);
        ask_time(one / th * 1.1 + 0.1, t, sizeof t);
        ask_count(a->limit, lim, sizeof lim);
        snprintf(title, tn, "Start the Prime Sieve (up to %s)?", lim);
        snprintf(body, bn, "It counts the prime numbers up to %s on %d CPU thread%s%s and checks the count: %s on a current "
                 "desktop CPU (older CPUs take longer). It needs only a few MB of memory.\n\n%s"
                 "It can be stopped at any time. Close other programs for accurate results.",
                 lim, th, th == 1 ? "" : "s", th >= ncpu && ncpu > 1 ? " (every CPU thread 100% busy)" : "", t, heavy ? ask_oc : "");
        return heavy;
    }
    return -1;
}

/* ======================================================================
 * IPI / core-to-core latency: two pinned threads bounce a cache line
 * ====================================================================== */
typedef struct { int a, b, rounds; _Atomic int flag; double ns; } pp;

static void *pong(void *arg)
{
    pp *p = arg;
    int i;
    pin_self(p->b);
    for (i = 0; i < p->rounds; i++) {
        while (atomic_load_explicit(&p->flag, memory_order_acquire) != 1) ;
        atomic_store_explicit(&p->flag, 0, memory_order_release);
    }
    return NULL;
}

static double pingpong(int a, int b, int rounds)
{
    pp p;
    pthread_t t;
    double t0;
    int i;
    memset(&p, 0, sizeof p);
    p.a = a; p.b = b; p.rounds = rounds;
    atomic_store(&p.flag, 0);
    p.rounds = rounds + rounds / 2;   /* first third is untimed warm-up (thread start, pinning, clocks) */
    pin_self(a);
    pthread_create(&t, NULL, pong, &p);
    t0 = 0;
    for (i = 0; i < p.rounds; i++) {
        if (i == rounds / 2) t0 = now_s();
        atomic_store_explicit(&p.flag, 1, memory_order_release);
        while (atomic_load_explicit(&p.flag, memory_order_acquire) != 0) ;
    }
    p.ns = (now_s() - t0) * 1e9 / (2.0 * rounds);
    pthread_join(t, NULL);
    return p.ns;
}

typedef struct { int n; double *m; int rounds; bench_cmp cmp; } ictx;
static double *g_ipi_m;
static int g_ipi_n;
const double *bench_ipi_last(int *n) { *n = g_ipi_n; return g_ipi_m; }
static void ipi_fn(srs_out *o, void *c)
{
    ictx *x = c;
    int i, j, tabs[64], nt = x->n < 63 ? x->n : 63;
    for (i = 0; i < nt; i++) tabs[i] = 60 + i * 50;
    so_siv_header(o, "CPU IPI Delay (core-to-core cache-line round trip / 2, ns)");
    bench_busy_note(o);   /* 4.3: another program was busy - under the title */
    so_kvf(o, "Rounds per pair", C_GRAY, "%d", x->rounds);
    so_par(o);
    so_tabs(o, tabs, nt);
    so_t(o, C_LABEL, "From\\To");
    for (j = 0; j < x->n; j++) { so_tab(o); so_f(o, C_LABEL, "%d", j); }
    so_par(o);
    for (i = 0; i < x->n; i++) {
        so_f(o, C_LABEL, "CPU-%d", i);
        for (j = 0; j < x->n; j++) {
            double v = x->m[i * x->n + j];
            so_tab(o);
            if (i == j) so_t(o, C_GRAY, "-");
            else so_f(o, v < 40 ? C_GREEN : v < 100 ? C_BLACK : C_ORANGE, "%.0f", v);
        }
        so_par(o);
    }
    bench_cmp_show(o, &x->cmp);   /* 4.3: vs last / vs best */
    so_board_footer(o);
}

/* 4.2.2: the Benchmark History result of an IPI Delay run: min/avg/max over the pairs that share a core (SMT
   siblings) and over the pairs on different cores; "n/a" for a kind with no pair (no SMT, or only siblings measured).
   sib(cpu) = the SMT sibling of a CPU, -1 when it has none. */
static void ipi_hist_text(char *b, size_t bn, const double *m, int n, int (*sib)(int))
{
    double mn[2] = { 0, 0 }, mx[2] = { 0, 0 }, sum[2] = { 0, 0 };
    int cnt[2] = { 0, 0 }, i, j, k;
    char part[2][96];
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++) {
            double v = m[i * n + j];
            k = sib(i) == j ? 0 : 1;
            if (!cnt[k] || v < mn[k]) mn[k] = v;
            if (!cnt[k] || v > mx[k]) mx[k] = v;
            sum[k] += v;
            cnt[k]++;
        }
    for (k = 0; k < 2; k++) {
        const char *nm = k ? "cross-core" : "sibling";
        if (cnt[k]) snprintf(part[k], sizeof part[k], "%s min/avg/max %.0f/%.0f/%.0f ns", nm, mn[k], sum[k] / cnt[k], mx[k]);
        else snprintf(part[k], sizeof part[k], "%s n/a", nm);
    }
    snprintf(b, bn, "%s; %s", part[0], part[1]);
}

int bench_ipi(int max_cpus, int rounds, srs_out *o)
{
    int n = burn_ncpu(), i, j;
    ictx c;
    cpu_set_t saved;
    if (max_cpus > 0 && max_cpus < n) n = max_cpus;
    if (n < 2) {   /* no pair to measure: nothing runs and the last result stays as it is */
        if (o) so_err(o, "IPI Delay needs at least two CPU threads (one pair); nothing was measured, the last result is kept");
        return -1;
    }
    if (rounds <= 0) rounds = 20000;
    c.n = n; c.rounds = rounds;
    c.m = calloc((size_t)(n * n), sizeof(double));
    if (!c.m) return -1;
    busy_begin(BUSY_CPU_RUN);   /* 4.3: other programs busy during the run */
    busy_cond_begin(o, NULL);   /* 4.3 Task 36: the run conditions; a command-line run warns on stderr now */
    sched_getaffinity(0, sizeof saved, &saved);
    for (i = 0; i < n && !bench_cancelled(); i++)
        for (j = i + 1; j < n && !bench_cancelled(); j++) c.m[i * n + j] = c.m[j * n + i] = pingpong(i, j, rounds);
    sched_setaffinity(0, sizeof saved, &saved);
    if (bench_cancelled()) { busy_end(NULL); free(c.m); return -2; }   /* a half matrix is not a result: the last one stays */
    {   /* 4.2.2: one Benchmark History line per finished run (a Stopped or one-CPU run wrote none above) */
        char params[64], res[260];
        double sum[2] = { 0, 0 };
        int cnt[2] = { 0, 0 }, k;
        snprintf(params, sizeof params, "cpus=%d rounds=%d", n, rounds);
        ipi_hist_text(res, sizeof res, c.m, n, sibling_of);
        /* 4.3: the averages of the history line (ns, lower is better): pairs that share a core, pairs on different cores */
        memset(&c.cmp, 0, sizeof c.cmp);
        for (i = 0; i < n; i++)
            for (j = i + 1; j < n; j++) { k = sibling_of(i) == j ? 0 : 1; sum[k] += c.m[i * n + j]; cnt[k]++; }
        if (cnt[0]) bench_cmp_add(&c.cmp, "sibling avg", "Average, two threads of one core", sum[0] / cnt[0], BENCH_LOWER, "%.0f ns", sum[0] / cnt[0]);
        if (cnt[1]) bench_cmp_add(&c.cmp, "cross-core avg", "Average, two different cores", sum[1] / cnt[1], BENCH_LOWER, "%.0f ns", sum[1] / cnt[1]);
        bench_cmp_run(&c.cmp, "ipi-delay", params, !bench_cancelled());   /* (a Stopped run returned above) */
        bench_save_render("ipi-delay", ipi_fn, &c, o);
        bench_history_add("ipi-delay", params, res);
    }
    free(g_ipi_m);
    g_ipi_m = c.m;   /* kept for the GUI heat map */
    g_ipi_n = n;
    return 0;
}

/* ======================================================================
 * memory latency: dependent random pointer chase over growing block sizes,
 * 4.2: once on 4 KiB pages and once on 2 MiB pages (what the TLB costs)
 * ====================================================================== */
#define LAT_HUGE (2L * 1024 * 1024)   /* one transparent huge page */

/* a test hook's text: SRS_TESTING=1 and NAME set and not empty; else NULL */
static const char *lat_hook(const char *name)
{
    const char *t = getenv("SRS_TESTING"), *v = getenv(name);
    return t && !strcmp(t, "1") && v && *v ? v : NULL;
}

/* data / unified cache size per level (index 1..3, bytes; 0 = none) from cpu0's sysfs cache info.
   Test hook: SRS_TEST_LAT_CSZ=l1,l2,l3 (bytes; SRS_TESTING=1 only) replaces them. */
static void cache_sizes(long sz[4])
{
    int i;
    const char *h = lat_hook("SRS_TEST_LAT_CSZ");
    memset(sz, 0, sizeof(long) * 4);
    if (h) {
        if (sscanf(h, "%ld,%ld,%ld", &sz[1], &sz[2], &sz[3]) != 3) memset(sz, 0, sizeof(long) * 4);
        return;
    }
    for (i = 0; i < 16; i++) {
        char b[64], t[32];
        long lv, kb;
        char unit = 0;
        if (!rd_fmt(b, sizeof b, "/sys/devices/system/cpu/cpu0/cache/index%d/level", i)) break;
        lv = atol(b);
        rd_fmt(t, sizeof t, "/sys/devices/system/cpu/cpu0/cache/index%d/type", i);
        if (!strcmp(t, "Instruction") || lv < 1 || lv > 3) continue;
        if (!rd_fmt(b, sizeof b, "/sys/devices/system/cpu/cpu0/cache/index%d/size", i)) continue;
        if (sscanf(b, "%ld%c", &kb, &unit) < 1) continue;
        sz[lv] = unit == 'M' ? kb * 1024 * 1024 : unit == 'G' ? kb << 30 : kb * 1024;
    }
}

/* level a block of this size mostly lives in (first level whose cache holds it) */
static const char *lat_level(long size, const long csz[4])
{
    static const char *const nm[] = { "", "L1", "L2", "L3" };
    int l;
    for (l = 1; l <= 3; l++) if (csz[l] && size <= csz[l]) return nm[l];
    return csz[1] ? "DRAM" : "?";
}

const char *bench_lat_level(long size, const long csz[4], double ns4k, double ns2m, int huge_ok, char *buf, size_t n)
{
    const char *lv = lat_level(size, csz);
    /* only a block that fits a cache and is larger than the L2 cache (in a smaller block scattered 4 KiB pages crowding
       each other in the cache can matter as much as the TLB: those rows just show both columns), and only when the
       2 MiB pass ran on huge pages and measured this block */
    if (huge_ok && lv[0] == 'L' && csz[2] > 0 && size > csz[2] && ns2m > 0 && ns4k >= LAT_TLB_RATIO * ns2m &&
        ns4k - ns2m >= LAT_TLB_MIN_NS)
        snprintf(buf, n, "%s, TLB-bound (page walks)", lv);
    else
        snprintf(buf, n, "%s", lv);
    return buf;
}

enum { LH_RAN, LH_OFF, LH_UNREADABLE, LH_STOPPED, LH_NOMEM };   /* what became of the 2 MiB pass */
static volatile size_t g_lat_sink;
typedef struct {
    int n, stopped;            /* stopped: 0; 1 = in the 4 KiB pass; 2 = in (or just before) the 2 MiB pass */
    long size[40];
    double ns[40], ns2m[40];   /* ns per load on 4 KiB pages; on 2 MiB pages (< 0 = not measured) */
    int huge;                  /* LH_*: the 2 MiB pass ran, or why not */
    long huge_kb, buf_kb;      /* AnonHugePages of the 2 MiB pass's buffer (-1 = not readable); the buffer's size */
    thp_ctx thp;               /* the huge-page settings and free 2 MiB blocks, read just before the 2 MiB pass */
    bench_cmp cmp;   /* 4.3: vs last / vs best per block size and page size */
} lctx;
static lctx g_lat;
int bench_latency_last(const long **sizes, const double **ns) { *sizes = g_lat.size; *ns = g_lat.ns; return g_lat.n; }
const double *bench_latency_last_2m(void) { return g_lat.ns2m; }

/* at least 90 % of the 2 MiB pass's buffer was on huge pages */
static int lat_huge_ok(const lctx *x)
{
    return x->huge == LH_RAN && x->huge_kb >= 0 && x->buf_kb > 0 && x->huge_kb * 10 >= x->buf_kb * 9;
}

/* the notes about the 2 MiB pass, under the table */
static void lat_huge_notes(srs_out *o, const lctx *x, int ok)
{
    char line[900], b[32], few[400] = "";
    long blocks = x->buf_kb / 2048, hb = x->huge_kb >= 0 ? x->huge_kb / 2048 : -1;
    if (hb > blocks) hb = blocks;
    fmt_bytes((double)x->buf_kb * 1024, b, sizeof b);
    switch (x->huge) {
    case LH_OFF:
        so_note(o, "2 MiB pages: not run. Transparent huge pages are switched off (enabled=never), so SRS cannot get 2 MiB pages; "
                   "SRS changes no setting.");
        return;
    case LH_UNREADABLE:
        so_note(o, "2 MiB pages: not run. SRS could not read whether transparent huge pages are switched on "
                   "(/sys/kernel/mm/transparent_hugepage/enabled).");
        return;
    case LH_STOPPED:
        so_note(o, "2 MiB pages: not run. The test was stopped first.");
        return;
    case LH_NOMEM:
        snprintf(line, sizeof line, "2 MiB pages: not run. SRS could not get the %s of memory for this pass.", b);
        so_note(o, line);
        return;
    default:
        break;
    }
    if (hb < 0) {
        snprintf(line, sizeof line, "2 MiB pages: SRS could not read how much of the %s buffer was on huge pages (/proc/self/smaps), "
                 "so the Level column makes no TLB claim.", b);
        so_note(o, line);
        return;
    }
    snprintf(line, sizeof line, "2 MiB pages: %ld of %ld 2 MiB blocks of the %s buffer were huge pages (AnonHugePages in /proc/self/smaps).",
             hb, blocks, b);
    so_note(o, line);
    if (ok) return;
    thp_few_sentence(&x->thp, hb, blocks, blocks, few, sizeof few);
    snprintf(line, sizeof line, "%s%s%s",
             hb == 0 ? "None were, so the 2 MiB column ran on 4 KiB pages too, and the Level column makes no TLB claim."
                     : "That is under 90 %, so part of the 2 MiB column ran on 4 KiB pages too, and the Level column makes no TLB claim.",
             few[0] ? " " : "", few);
    so_note(o, line);
}

static void lat_fn(srs_out *o, void *c)
{
    static const int tabs[] = { 120, 240, 360 };
    lctx *x = c;
    int i, tlb = 0, ok = lat_huge_ok(x);
    long csz[4];
    cache_sizes(csz);
    so_siv_header(o, "Memory Latency (random dependent loads, 64-byte lines)");
    bench_busy_note(o);   /* 4.3: another program was busy - under the title */
    if (x->stopped == 1) { so_err(o, "Stopped before the end - the larger blocks were not measured"); so_par(o); }
    if (x->stopped == 2) { so_err(o, "Stopped before the end - the larger blocks were not measured on 2 MiB pages"); so_par(o); }
    so_tabs(o, tabs, 3);
    so_row(o, 4, (const char *const[]){ "Block", "4 KiB pages", "2 MiB pages", "Level" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < x->n; i++) {
        char sz[32], ns[32], ns2[32], lvl[64];
        bench_lat_level(x->size[i], csz, x->ns[i], x->ns2m[i], ok, lvl, sizeof lvl);
        if (strstr(lvl, "TLB-bound")) tlb = 1;
        fmt_bytes((double)x->size[i], sz, sizeof sz);
        snprintf(ns, sizeof ns, "%.2f ns", x->ns[i]);
        if (x->ns2m[i] < 0) snprintf(ns2, sizeof ns2, "not run");
        else snprintf(ns2, sizeof ns2, "%.2f ns", x->ns2m[i]);
        so_row(o, 4, (const char *const[]){ sz, ns, ns2, lvl }, (const int[]){ C_VALUE, C_BLACK, C_BLACK, C_TEAL });
    }
    so_par(o);
    lat_huge_notes(o, x, ok);
    if (tlb)
        so_note(o, "TLB-bound (page walks): the block is larger than the L2 cache and fits in the cache, but on 4 KiB pages the CPU must "
                   "look up many page addresses it cannot all keep in its address cache (the TLB), and the scattered small pages may not "
                   "all fit in the cache at once; on 2 MiB pages both go away. The extra time comes from the small pages, not a slow cache. "
                   "Blocks that fit in L2 get no label: they just show both columns.");
    {
        char a[32], b2[32], c3[32], line[256];
        fmt_bytes((double)csz[1], a, sizeof a); fmt_bytes((double)csz[2], b2, sizeof b2); fmt_bytes((double)csz[3], c3, sizeof c3);
        snprintf(line, sizeof line, "Level = smallest cache the block fits in (L1d %s, L2 %s, L3 %s from /sys/devices/system/cpu/cpu0/cache); indicative.",
                 csz[1] ? a : "-", csz[2] ? b2 : "-", csz[3] ? c3 : "-");
        so_note(o, line);
    }
    bench_cmp_show(o, &x->cmp);   /* 4.3: vs last / vs best */
}

/* the walk's buffer: len bytes that start on a 2 MiB boundary, inside a mapping of len + 4 MiB (raw / rawlen, for munmap).
   huge = 1 asks Linux for 2 MiB pages there (MADV_HUGEPAGE), huge = 0 forbids them (MADV_NOHUGEPAGE), before any page
   is touched. The start is always above raw and the end at least 2 MiB below raw + rawlen, so a piece without the
   flag stays on each side: the flagged range is a mapping of its own in /proc/self/smaps, found by its start
   (thp_vma_huge_kb). NULL = no memory. */
static size_t *lat_map(size_t len, int huge, void **raw, size_t *rawlen)
{
    char *p;
    uintptr_t a;
    *rawlen = len + 2 * (size_t)LAT_HUGE;
    p = mmap(NULL, *rawlen, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) { *raw = NULL; return NULL; }
    *raw = p;
    a = ((uintptr_t)p + (uintptr_t)LAT_HUGE) & ~(uintptr_t)(LAT_HUGE - 1);
#if defined(MADV_HUGEPAGE) && defined(MADV_NOHUGEPAGE)
    madvise((void *)a, len, huge ? MADV_HUGEPAGE : MADV_NOHUGEPAGE);
#else
    (void)huge;
#endif
    return (size_t *)a;
}

/* one block size: a random cycle through every 64-byte line of the first sz bytes of buf, then the best of 5 runs of
   2 million dependent loads. Returns ns per load; -1 = no memory for the shuffle. */
static double lat_walk(size_t *buf, long sz)
{
    size_t lines = (size_t)sz / 64, i, idx = 0, stride = 64 / sizeof(size_t);
    size_t *perm = malloc(lines * sizeof(size_t));
    long hops = 2000000, h;
    double best = -1;
    int r;
    if (!perm) return -1;
    for (i = 0; i < lines; i++) perm[i] = i;
    srand(12345);   /* the same cycle on both page sizes */
    for (i = lines - 1; i > 0; i--) { size_t j = (size_t)rand() % (i + 1), t = perm[i]; perm[i] = perm[j]; perm[j] = t; }
    for (i = 0; i < lines; i++) buf[perm[i] * stride] = perm[(i + 1) % lines] * stride;
    free(perm);
    for (h = 0; h < 10000 || (size_t)h < lines; h++) idx = buf[idx];   /* warm: touch every line once */
    /* Best of 5: an interrupt or clock dip only ever makes a pass slower,
     * so the fastest pass is the closest to the true load-to-use latency. */
    for (r = 0; r < 5; r++) {
        double t0 = now_s(), ns;
        for (h = 0; h < hops; h++) idx = buf[idx];
        ns = (now_s() - t0) * 1e9 / (double)hops;
        if (r == 0 || ns < best) best = ns;
    }
    g_lat_sink = idx;   /* keep the chase observable so it is not optimised away */
    return best;
}

/* test hook SRS_TEST_LAT_FAKE: lines "bytes ns4k ns2m" stand for the measurements (nothing is walked); rows read */
static int lat_fake(const char *path, lctx *c)
{
    FILE *f = fopen(path, "r");
    char l[256];
    if (!f) return 0;
    while (c->n < 40 && fgets(l, sizeof l, f)) {
        long sz;
        double a, b;
        if (sscanf(l, "%ld %lf %lf", &sz, &a, &b) != 3 || sz <= 0) continue;
        c->size[c->n] = sz;
        c->ns[c->n] = a;
        c->ns2m[c->n] = b;
        c->n++;
    }
    fclose(f);
    return c->n;
}

/* the 2 MiB pass runs only when transparent huge pages are on: LH_RAN, or why not */
static int lat_huge_state(const thp_ctx *t)
{
    return !t->enabled[0] ? LH_UNREADABLE : !strcmp(t->enabled, "never") ? LH_OFF : LH_RAN;
}

int bench_latency(long max_bytes, srs_out *o)
{
    lctx c;
    long sz;
    size_t len, rawlen = 0, k;
    void *raw = NULL;
    size_t *buf;
    int i;
    double pct;
    const char *fake = lat_hook("SRS_TEST_LAT_FAKE");
    if (max_bytes <= 0) max_bytes = 256L * 1024 * 1024;
    len = ((size_t)max_bytes + LAT_HUGE - 1) / LAT_HUGE * LAT_HUGE;   /* whole 2 MiB blocks, at least one */
    memset(&c, 0, sizeof c);
    for (i = 0; i < 40; i++) c.ns2m[i] = -1;
    c.huge_kb = -1;
    c.buf_kb = (long)(len / 1024);
    busy_begin(BUSY_CPU_RUN);   /* 4.3: other programs busy during the run (also the test hook's made-up run: it renders) */
    busy_cond_begin(o, NULL);   /* 4.3 Task 36: the run conditions; a command-line run warns on stderr now */
    if (fake) {   /* made-up numbers (tests): no memory is mapped or walked; a file without rows fails, it never walks */
        if (lat_fake(fake, &c) <= 0) {
            busy_end(NULL);
            if (o) so_err(o, "Test hook SRS_TEST_LAT_FAKE: no \"bytes ns4k ns2m\" line could be read; nothing was measured");
            return -1;
        }
        thp_ctx_read(&c.thp, 0);
        if ((c.huge = lat_huge_state(&c.thp)) != LH_RAN) for (i = 0; i < 40; i++) c.ns2m[i] = -1;
    } else {
        /* pass 1: 4 KiB pages only */
        if (!(buf = lat_map(len, 0, &raw, &rawlen))) { busy_end(NULL); return -1; }
        /* Spin ~200 ms first so the core is at full clock before the small blocks
         * (which only take a few ms each) are timed. */
        { double t = now_s(); while (now_s() - t < 0.2) g_lat_sink++; }
        for (sz = 4096; sz <= max_bytes && c.n < 40; sz *= 2) {
            double ns;
            if (bench_cancelled()) { c.stopped = 1; break; }   /* Stop: at the next size */
            if ((ns = lat_walk(buf, sz)) < 0) break;
            c.size[c.n] = sz;
            c.ns[c.n++] = ns;
        }
        munmap(raw, rawlen);   /* one buffer at a time */
        /* pass 2: the same sizes on 2 MiB pages, when Linux hands them out */
        thp_ctx_read(&c.thp, 0);
        c.huge = lat_huge_state(&c.thp);
        if (c.huge == LH_RAN && (c.stopped || bench_cancelled())) {
            c.huge = LH_STOPPED;
            if (!c.stopped) c.stopped = 2;
        }
        if (c.huge == LH_RAN && !(buf = lat_map(len, 1, &raw, &rawlen))) c.huge = LH_NOMEM;
        if (c.huge == LH_RAN) {
            for (k = 0; k < len; k += LAT_HUGE) ((volatile char *)buf)[k] = 0;   /* every 2 MiB block gets its page now, also past the largest size */
            for (i = 0; i < c.n; i++) {
                if (bench_cancelled()) { c.stopped = 2; break; }   /* Stop: at the next size; the rest stays -1 */
                c.ns2m[i] = lat_walk(buf, c.size[i]);
            }
            c.huge_kb = thp_vma_huge_kb(buf);
            munmap(raw, rawlen);
        }
    }
    if (c.huge == LH_RAN && (pct = thp_test_num("SRS_TEST_LAT_HUGE_PCT")) >= 0)   /* test hook: the huge-page share */
        c.huge_kb = (long)((double)c.buf_kb * pct / 100 + 0.5);
    {   /* 4.3: every block size on both page sizes (ns, lower is better); Memory Latency writes no Benchmark History line,
           so its rows start with 4.3 (no older run). "largest=", not "max=": the options key drops max= */
        char params[48];
        snprintf(params, sizeof params, "largest=%ld", max_bytes);
        for (i = 0; i < c.n; i++) {   /* the label: the table's Block and column ("64 KiB block, 4 KiB pages") */
            char nm[48], sz[32], lb[96];
            fmt_bytes((double)c.size[i], sz, sizeof sz);
            snprintf(nm, sizeof nm, "%ld KiB 4K pages", c.size[i] / 1024);
            snprintf(lb, sizeof lb, "%s block, 4 KiB pages", sz);
            bench_cmp_add(&c.cmp, nm, lb, c.ns[i], BENCH_LOWER, "%.2f ns", c.ns[i]);
        }
        for (i = 0; i < c.n; i++) {   /* (not run on 2 MiB pages: -1, left out) */
            char nm[48], sz[32], lb[96];
            fmt_bytes((double)c.size[i], sz, sizeof sz);
            snprintf(nm, sizeof nm, "%ld KiB 2M pages", c.size[i] / 1024);
            snprintf(lb, sizeof lb, "%s block, 2 MiB pages", sz);
            bench_cmp_add(&c.cmp, nm, lb, c.ns2m[i], BENCH_LOWER, "%.2f ns", c.ns2m[i]);
        }
        bench_cmp_run(&c.cmp, "latency", params, !c.stopped);   /* a Stopped run is compared, never saved */
    }
    bench_save_render("latency", lat_fn, &c, o);
    g_lat = c;
    return c.stopped ? 1 : 0;
}

/* bench_history_mem: the next line's mem_mts and mb_bytes ("" = "-"); thread-local like g_busy_line, so a benchmark
   that ends on another thread at the same moment never takes them */
static _Thread_local char g_hist_mts[32], g_hist_mb[32];

void bench_history_mem(const char *mem_mts, const char *mb_bytes)
{
    snprintf(g_hist_mts, sizeof g_hist_mts, "%s", mem_mts ? mem_mts : "");
    snprintf(g_hist_mb, sizeof g_hist_mb, "%s", mb_bytes ? mb_bytes : "");
}

void bench_history_path(char *out, size_t n) { snprintf(out, n, "%s/bench-history.tsv", cache_dir()); }

/* a whole history field as a number: "6000" yes; "-", "", "6000x" no */
static int hist_int(const char *s, long *v)
{
    char *e;
    if (!s || !*s) return 0;
    *v = strtol(s, &e, 10);
    return e != s && *e == 0;
}

/* the value of one "key=value" word of a settings field ("" when the word is not there) */
static void set_word(const char *s, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    const char *p;
    out[0] = 0;
    for (p = s; p && *p; p = strchr(p, ' ')) {
        while (*p == ' ') p++;
        if (!strncmp(p, key, kl)) { snprintf(out, n, "%.*s", (int)strcspn(p + kl, " "), p + kl); return; }
    }
}

/* two Cache & Memory settings fields measured alike: the same threads, vector code, RAM write method and RAM block
   size (mw= / mem= only appear when not the default) and (4.3 Run on) the same CCD (ccd= only on one CCD: a CCD run never
   counts for a whole-CPU run's usual, nor the other way round); the run length (seconds=) does not change the bandwidth */
static int same_bw_settings(const char *a, const char *b)
{
    static const char *const keys[] = { "threads=", "code=", "mw=", "mem=", "ccd=" };
    char va[64], vb[64];
    size_t i;
    for (i = 0; i < sizeof keys / sizeof *keys; i++) {
        set_word(a, keys[i], va, sizeof va);
        set_word(b, keys[i], vb, sizeof vb);
        if (strcmp(va, vb)) return 0;
    }
    return 1;
}

static int dbl_cmp(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static double median_of(double *v, int n)   /* sorts v; n odd: the middle one, n even: the mean of the middle two */
{
    qsort(v, (size_t)n, sizeof *v, dbl_cmp);
    return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
}

int bench_mem_usual(const char *hist_path, const char *settings, int mts, int mb_unit, double *write_gbs, double *copy_gbs)
{
    double w[5], c[5];
    int n = 0;
    char *l = NULL;
    size_t cap = 0;
    FILE *f;
    if (!hist_path || !settings || mts <= 0 || (mb_unit != 1000000 && mb_unit != 1048576) || !(f = fopen(hist_path, "r"))) return 0;
    while (getline(&l, &cap, f) > 0) {
        /* time test settings result build other_cpu_pct busiest busiest_core_pct mem_mts mb_bytes: split on the tabs
           (bench_history_add never writes an empty field; strtok would hide one in a broken line) */
        char *col[10], *t = l;
        int k = 0;
        long v;
        double r, wv, cv;
        l[strcspn(l, "\r\n")] = 0;
        col[0] = l;
        while (k < 9 && (t = strchr(t, '\t'))) { *t++ = 0; col[++k] = t; }
        if (k < 9) continue;   /* a line before 4.3 (5 columns), the header's old form, or a broken line */
        col[9][strcspn(col[9], "\t")] = 0;   /* a later version's extra columns */
        if (strcmp(col[1], "cachemem") || strstr(col[2], "partial") || strstr(col[3], "STOPPED") || strstr(col[3], "NOT-VALID")) continue;
        if (!same_bw_settings(col[2], settings)) continue;
        if (!hist_int(col[8], &v) || v != mts || !hist_int(col[9], &v) || v != mb_unit) continue;
        /* busy (ruling R4: the result line's own rule, busy.h); "-" = not measured = not busy */
        if (strcmp(col[5], "-") && atof(col[5]) >= BUSY_TOTAL_WARN_PCT) continue;
        if (strcmp(col[7], "-") && atof(col[7]) >= BUSY_CORE_WARN_PCT) continue;
        /* the RAM part of the result: "mem <read> <write> <copy> <latency>ns | L1 ...", in MB/s of mb_bytes; 0 = not measured */
        if (strncmp(col[3], "mem ", 4) || sscanf(col[3] + 4, "%lf %lf %lf", &r, &wv, &cv) != 3) continue;
        /* measured, and a real number: a damaged line ("inf", "nan", 1e300) never makes "your usual inf GB/s" */
        if (!(wv > 0) || !(cv > 0) || !isfinite(wv) || !isfinite(cv) || wv * mb_unit / 1e9 >= 1e7 || cv * mb_unit / 1e9 >= 1e7)
            continue;
        if (n == 5) { memmove(w, w + 1, 4 * sizeof *w); memmove(c, c + 1, 4 * sizeof *c); n = 4; }   /* the newest 5 */
        w[n] = wv; c[n] = cv; n++;
    }
    free(l);
    fclose(f);
    if (n < 3) return 0;
    *write_gbs = median_of(w, n) * mb_unit / 1e9;
    *copy_gbs = median_of(c, n) * mb_unit / 1e9;
    return 1;
}

int bench_mem_low(int busy_now, int not_valid, int mts, double usual_w, double usual_c, double now_w, double now_c,
                  char out[2][BENCH_MEM_LOW_LEN])
{
    const char *what[2] = { "write speed", "copy speed" };
    double u[2] = { usual_w, usual_c }, v[2] = { now_w, now_c };
    int i, n = 0;
    /* a busy run is slow for another reason, a "not valid" one is no measurement; without the speed there is no "usual" */
    if (busy_now || not_valid || mts <= 0) return 0;
    for (i = 0; i < 2; i++)
        /* more than 30 % lower: v < 0.7 u, written as 10 v < 7 u so exactly 30 % is never a line by rounding */
        if (u[i] > 0 && v[i] > 0 && v[i] * 10 < u[i] * 7)
            snprintf(out[n++], BENCH_MEM_LOW_LEN, "RAM %s is much lower than your usual %.0f GB/s - check memory interleaving "
                     "and channels in the BIOS", what[i], u[i]);
    return n;
}

/* a whole number for the history: rounded DOWN, so a stored value at or above the warning rule (warn) always means the
   result line warned; the 1e-6 only absorbs floating-point noise (58 % can come out as 57.99999999999999), never lifts a
   value that was below warn to warn */
static double hist_whole(double v, double warn)
{
    double w = floor(v + 1e-6);
    if (v < warn && w >= warn) w = warn - 1;
    return w > 0 ? w : 0;   /* a quiet run is "0", never "-0" */
}

/* one TSV field: never empty (sec_tools.c splits with strtok_r, which skips empty fields: an empty result would move the
   busy columns), no tab, newline or control byte */
static void put_field(FILE *f, const char *s, int last)
{
    if (!s || !*s) fputc('-', f);
    else for (; *s; s++) fputc((unsigned char)*s < 0x20 || *s == 0x7f ? '?' : *s, f);
    fputc(last ? '\n' : '\t', f);
}

void bench_history_add(const char *test, const char *params, const char *result)
{
    char path[1100], t[32], pct[16] = "-", core[16] = "-", cond[320] = "-", *buf = NULL;
    const char *busiest = "-";
    busy_result br;
    rc_info rc;
    FILE *f;
    size_t len = 0, off = 0;
    struct stat sb;
    int fd;
    time_t now = time(NULL);
    /* 4.3: the busy figures (an engine that writes its line before it renders still gets them: this ends the run) */
    if (bench_busy(&br)) {
        snprintf(pct, sizeof pct, "%.0f", hist_whole(br.total_pct, BUSY_TOTAL_WARN_PCT));
        if (br.prog[0]) {
            busiest = br.prog;
            snprintf(core, sizeof core, "%.0f", hist_whole(br.prog_core_pct, BUSY_CORE_WARN_PCT));
        }
    }
    /* 4.3 Task 36: the run conditions taken at the run's start (busy_begin); not known = "-" (rc_encode gives "-" too for a
       token that does not fit whole, never a cut one; it has no tab or space) */
    if (rc_last(&rc)) rc_encode(&rc, cond, sizeof cond);
    bench_history_path(path, sizeof path);
    /* the line (and a new file's header) built whole in memory and appended with ONE write on an O_APPEND descriptor: two SRS
       processes may end a run at the same moment (bench.lock only asks), and GPU Compute's line can be longer than stdio's
       buffer - written in pieces, the other process's line could land inside it (bench_cmp.c's save_rows: the same rule) */
    if ((fd = open(path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0666)) < 0) { g_hist_mts[0] = g_hist_mb[0] = 0; return; }
    if ((f = open_memstream(&buf, &len))) {
        /* a new file gets the 11-name header; a file written before 4.3 (5 names) or before Task 36 (10) keeps its own (it
           is never rewritten) */
        if (fstat(fd, &sb) == 0 && sb.st_size == 0)
            fputs("time\ttest\tsettings\tresult\tbuild\tother_cpu_pct\tbusiest\tbusiest_core_pct\tmem_mts\tmb_bytes\tconditions\n", f);
        strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", localtime(&now));
        put_field(f, t, 0);
        put_field(f, test, 0);
        put_field(f, params, 0);
        put_field(f, result, 0);
        put_field(f, bench_build_tag(), 0);
        put_field(f, pct, 0);
        put_field(f, busiest, 0);
        put_field(f, core, 0);
        put_field(f, g_hist_mts, 0);
        put_field(f, g_hist_mb, 0);
        put_field(f, cond, 1);
        if (fclose(f) == 0 && buf)
            while (off < len) {
                ssize_t w = write(fd, buf + off, len - off);
                if (w < 0 && errno == EINTR) continue;
                if (w <= 0) break;
                off += (size_t)w;
            }
        free(buf);
    }
    close(fd);
    g_hist_mts[0] = g_hist_mb[0] = 0;   /* used once: a later run never inherits them */
}

/* which code the compiler was allowed to use: the same CPU gives different scores from a generic
   -march=x86-64 -O2 package and a -march=native -O3 build, so results carry this tag */
const char *bench_build_tag(void)
{
    static char b[160];
    const char *isa =
#if defined(__AVX512F__)
        "x86-64-v4 (AVX-512)";
#elif defined(__AVX2__)
        "x86-64-v3 (AVX2)";
#elif defined(__SSE4_2__)
        "x86-64-v2 (SSE4.2)";
#elif defined(__x86_64__)
        "x86-64 baseline";
#elif defined(__i386__)
        "i686";
#elif defined(__aarch64__)
        "aarch64";
#else
        "generic";
#endif
#if defined(__clang__)
    snprintf(b, sizeof b, "clang %d.%d, %s%s", __clang_major__, __clang_minor__, isa,
#elif defined(__GNUC__)
    snprintf(b, sizeof b, "gcc %d.%d, %s%s", __GNUC__, __GNUC_MINOR__, isa,
#else
    snprintf(b, sizeof b, "cc, %s%s", isa,
#endif
#if defined(__OPTIMIZE__)
             ", optimised"
#else
             ", not optimised"
#endif
    );
    return b;
}

int bench_show_last(const char *name, srs_out *o)
{
    char path[1100], *txt;
    snprintf(path, sizeof path, "%s/bench-%s.txt", cache_dir(), name);
    if (rd_all(path, &txt) < 0) return 0;
    so_lines(o, C_BLACK, txt);
    free(txt);
    return 1;
}
