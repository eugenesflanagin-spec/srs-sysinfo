/* sec_tools.c - SIV tools: [benchmark*] [ipi-*] [latency] [lookup] [ping] [reg-find] and the
 * srs-gui tools [id-lookup] [find] [all-dev] [burnin] [cpu-stress].
 * Benchmarks never run from -save: sections show the last saved result (bench.c caches it);
 * runs start only from the GUI Run buttons or the explicit CLI commands.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "sec.h"
#include "lists.h"
#include "srs.h"
#include "bench.h"
#include "burner.h"
#include "gpu_tune.h"
#include "cycler.h"
#include "memtest.h"

#include <dirent.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void not_run(srs_out *o, const char *what, const char *cli)
{
    static const int tabs[] = { 160 };
    so_tabs(o, tabs, 1);
    so_kv(o, "Status", C_ORANGE, "Not run yet");
    so_kv(o, "Run it", C_PURPLE, what);
    so_kv(o, "Command line", C_PURPLE, cli);
    so_note(o, "Benchmarks are never started by -save; this section shows the last result.");
}

static void s_bench_mode(srs_out *o, bench_mode m)
{
    char cli[96];
    if (bench_show_last(bench_mode_id(m), o)) return;
    so_siv_header(o, "CPU Benchmark");
    so_kv(o, "Mode", C_TEAL, bench_mode_desc(m));
    if (m == BM_EC || m == BM_EP) {
        unsigned char is_e[1024];
        long nc = sysconf(_SC_NPROCESSORS_CONF);
        if (!bench_ecores(is_e, nc > 1024 ? 1024 : (int)nc)) {
            so_kv(o, "Status", C_ORANGE, "No efficiency cores detected on this CPU");
            so_kv(o, "Checked", C_PURPLE, "/sys/devices/cpu_atom/cpus (Intel hybrid CPUs)");
            return;
        }
    }
    snprintf(cli, sizeof cli, "srs-gui bench %s", bench_mode_id(m) + 10);
    not_run(o, "Benchmarks & Stress > Benchmark, then Run", cli);
}
#define BM(fn, m) static void fn(srs_out *o) { s_bench_mode(o, m); }
BM(s_b_ac, BM_AC) BM(s_b_as, BM_AS) BM(s_b_dd, BM_DD) BM(s_b_dw, BM_DW) BM(s_b_ec, BM_EC)
BM(s_b_ep, BM_EP) BM(s_b_lc, BM_LC) BM(s_b_lp, BM_LP) BM(s_b_pc, BM_PC) BM(s_b_pp, BM_PP)

static void s_benchmark(srs_out *o)
{
    static const int tabs[] = { 140, 820 };
    int m;
    so_siv_header(o, "CPU Benchmarks (Dhrystone 2.1 DMIPS / Whetstone MWIPS)");
    so_tabs(o, tabs, 2);
    so_row(o, 3, (const char *const[]){ "Mode", "Description", "Last result" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL });
    for (m = 0; m < BM_COUNT; m++) {
        char path[1100], *txt, last[96] = "not run";
        const char *h = getenv("HOME");
        snprintf(path, sizeof path, "%s/.cache/srs/bench-%s.txt", h ? h : "", bench_mode_id((bench_mode)m));
        if (rd_all(path, &txt) >= 0) {
            char *t = strstr(txt, "Total");
            if (t) { snprintf(last, sizeof last, "%.80s", t + 5); last[strcspn(last, "\n")] = 0; }
            free(txt);
        }
        so_row(o, 3, (const char *const[]){ bench_mode_id((bench_mode)m) + 10, bench_mode_desc((bench_mode)m), last },
               (const int[]){ C_PURPLE, C_VALUE, C_BLACK });
    }
}

static void s_ipi(srs_out *o)
{
    if (bench_show_last("ipi-delay", o)) return;
    so_siv_header(o, "CPU IPI Delay");
    not_run(o, "Benchmarks & Stress > IPI Delay, then Run", "srs-gui ipi [--cpus N] [--rounds R]");
}

static void s_latency(srs_out *o)
{
    if (bench_show_last("latency", o)) return;
    so_siv_header(o, "Memory Latency");
    not_run(o, "Benchmarks & Stress > Latency, then Run", "srs-gui latency [--max MB]");
}

static void s_pi(srs_out *o)
{
    if (bench_show_last("pi", o)) return;
    so_siv_header(o, "SRS Pi");
    not_run(o, "Benchmarks & Stress > SRS Pi, then Run", "srs-gui pi [--digits 1m] [--threads N] [--method chudnovsky|agm]");
}

static void s_cachemem(srs_out *o)
{
    if (bench_show_last("cachemem", o)) return;
    so_siv_header(o, "Cache & Memory Benchmark");
    not_run(o, "Benchmarks & Stress > Cache & Memory, then Run", "srs-gui cachemem [--threads N] [--seconds S] [--yes]");
}

static void s_storage(srs_out *o)
{
    /* the last speed result, then (4.2) the last SLC cache size result; the SLC file sits beside the others in
       ~/.cache/srs (bench.c's cache folder) */
    char p[1100];
    const char *h = getenv("HOME");
    int speed, slc;
    snprintf(p, sizeof p, "%s/.cache/srs/bench-storage-slc.txt", h ? h : "/tmp");
    slc = access(p, R_OK) == 0;
    speed = bench_show_last("storage", o);
    if (slc) {
        if (speed) so_par(o);
        if (bench_show_last("storage-slc", o)) return;
    }
    if (speed) return;
    so_siv_header(o, "Storage Benchmark");
    not_run(o, "Benchmarks & Stress > Storage, then choose a folder and Run",
            "srs-gui storage --dir FOLDER [--size MB] [--seconds S] [--profile standard|light] [--yes] | "
            "srs-gui storage --dir FOLDER --slc [--yes]");
}

static void s_oslat(srs_out *o)
{
    if (bench_show_last("os-latency", o)) return;
    so_siv_header(o, "OS Latency");
    not_run(o, "Benchmarks & Stress > OS Latency, then Run", "srs-gui os-latency [--samples N] [--tick-seconds S] [--yes]");
}

static void s_compute(srs_out *o)
{
    if (bench_show_last("compute", o)) return;
    so_siv_header(o, "CPU Compute Benchmark");
    not_run(o, "Benchmarks & Stress > CPU Compute, then Run", "srs-gui compute [--threads N] [--seconds S] [--single] [--yes]");
}

static void s_work(srs_out *o)
{
    if (bench_show_last("work", o)) return;
    so_siv_header(o, "Everyday Work Benchmark");
    not_run(o, "Benchmarks & Stress > Everyday Work, then Run", "srs-gui work [--threads N] [--seconds S] [--single] [--yes]");
}

static void s_net(srs_out *o)
{
    if (bench_show_last("net", o)) return;
    so_siv_header(o, "Network Benchmark");
    not_run(o, "Benchmarks & Stress > Network, then Run (the internet test asks separately)",
            "srs-gui net [--local] [--internet] [--seconds S] [--streams N] [--yes]");
}

static void s_gpu(srs_out *o)
{
    if (bench_show_last("gpu", o)) return;
    so_siv_header(o, "GPU Benchmark");
    not_run(o, "Benchmarks & Stress > GPU Benchmark, then Run (asks first)",
            "srs-gui gpu [--device N] [--seconds S] [--only fp32,read,...] [--list] [--yes]");
}

static void s_gpuburn(srs_out *o)
{
    if (bench_show_last("gpuburn", o)) return;
    so_siv_header(o, "GPU Burnin");
    not_run(o, "Benchmarks & Stress > GPU Burnin, then Run (asks first)",
            "srs-gui gpu-burn [--seconds N] [--backend vulkan|hip|cuda|opencl|auto] [--device N|all] [--limit C] [--yes]");
}

static void s_gpucompare(srs_out *o)
{
    if (bench_show_last("gpucompare", o)) return;
    so_siv_header(o, "GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL");
    not_run(o, "Benchmarks & Stress > GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL, then Run (asks first)",
            "srs-gui gpu-compare [--backends vulkan,hip,cuda,opencl] [--seconds S] [--device N] [--matrix-large off|4096|8192|auto] [--yes]");
}

static void s_crypto(srs_out *o)
{
    if (bench_show_last("crypto", o)) return;
    so_siv_header(o, "Crypto Benchmark");
    not_run(o, "Benchmarks & Stress > Crypto, then Run", "srs-gui crypto [--threads N] [--seconds S]");
}

static void s_prime(srs_out *o)
{
    if (bench_show_last("prime", o)) return;
    so_siv_header(o, "Prime Sieve");
    not_run(o, "Benchmarks & Stress > Prime Sieve, then Run", "srs-gui prime [--limit 1e10] [--threads N]");
}

/* ---- 4.3 (Task 20): the newest run of each test in ~/.cache/srs/bench-rows.tsv (bench_cmp.c's file), compared like the
   result did (bcmp_compare excludes the run itself from the file alone, so this fresh process gets the same answer). Only rows
   of this build's flavour: a run of another build is compared with that build's runs, which this one cannot do. This file
   cannot include bench_cmp.h (its bootcheck.h clashes with burner_card.h through gpu_tune.h): bench.c's bench_cmp_row_now
   does the comparing. ---- */
#define NR_ROWS BENCH_CMP_MAX   /* a whole newest Memory Latency run (80 rows) */
typedef struct { bench_cmp_row r; char note[120], cnote[200]; } nr_row;   /* the settings note; (Task 36) the conditions note */
/* options: the run's options key whole, a malloc'd copy ("" for "-"; free with nr_free) - GPU Compute's key passes 511
   bytes with three or four back ends, and a cut key matches no saved line (the comparison is on the whole key) */
typedef struct { char test[48], *options, time[24], cond[320]; int busy, n; nr_row r[NR_ROWS]; } nr_run;   /* cond: "" = not known */

static void nr_free(nr_run *runs, int n)
{
    int i;
    for (i = 0; i < n; i++) free(runs[i].options);
    free(runs);
}

/* the newest group (one time stamp) of each test; malloc'd array, *nrun runs; NULL = no file or no row */
static nr_run *newest_runs(int *nrun)
{
    char path[1100], *txt, *save = NULL, *l, **ln = NULL;
    const char *h = getenv("HOME"), *flav = bench_cmp_flavour();
    nr_run *runs = NULL;
    int nl = 0, cap = 0, nr = 0, i, j;
    locale_t c = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0), old = c ? uselocale(c) : (locale_t)0;
    *nrun = 0;
    snprintf(path, sizeof path, "%s/.cache/srs/bench-rows.tsv", h ? h : "/tmp");
    if (rd_all(path, &txt) < 0) goto out0;
    for (l = strtok_r(txt, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        if (!strncmp(l, "time\t", 5)) continue;
        if (nl == cap) { char **p = realloc(ln, (size_t)(cap = cap ? cap * 2 : 256) * sizeof *p); if (!p) break; ln = p; }
        ln[nl++] = l;
    }
    /* newest first: a test's newest group is the first one met going back from the end */
    for (i = nl - 1; i >= 0; i--) {
        char *f[10], *p = ln[i], *t;
        int k = 0;
        nr_run *x = NULL;
        double v;
        char *end;
        while (k < 10 && (t = strsep(&p, "\t"))) f[k++] = t;
        if (p) continue;   /* more than 10 columns: not a line of this version */
        /* 9 columns, or (4.3 Task 35) 10 with the run conditions (cond) last: bench_cmp.c reads both */
        if ((k != 9 && k != 10) || strcmp(f[3], flav) || strlen(f[0]) >= sizeof runs->time) continue;
        v = strtod(f[7], &end);
        if (end == f[7] || *end || !isfinite(v) || v <= 0) continue;
        for (j = 0; j < nr; j++) if (!strcmp(runs[j].test, f[1])) { x = &runs[j]; break; }
        if (x && strcmp(x->time, f[0])) continue;   /* an older run of a test already seen */
        if (!x) {
            char *opt = strdup(strcmp(f[2], "-") ? f[2] : "");
            nr_run *q = opt ? realloc(runs, (size_t)(nr + 1) * sizeof *q) : NULL;
            if (!q) { free(opt); break; }
            runs = q;
            x = &runs[nr++];
            memset(x, 0, sizeof *x);
            snprintf(x->test, sizeof x->test, "%s", f[1]);
            x->options = opt;
            snprintf(x->time, sizeof x->time, "%s", f[0]);
            x->busy = !strcmp(f[5], "1");
            if (k == 10 && strcmp(f[9], "-") && strlen(f[9]) < sizeof x->cond) snprintf(x->cond, sizeof x->cond, "%s", f[9]);
        }
        if (x->n < NR_ROWS) {   /* going back: put the row first, so the rows keep the run's own order */
            memmove(&x->r[1], &x->r[0], (size_t)x->n * sizeof x->r[0]);
            memset(&x->r[0], 0, sizeof x->r[0]);
            snprintf(x->r[0].r.name, sizeof x->r[0].r.name, "%s", f[6]);
            x->r[0].r.v = v;
            x->r[0].r.dir = atoi(f[8]);
            x->n++;
        }
    }
    free(ln);
    free(txt);
out0:
    if (c) { uselocale(old); freelocale(c); }
    for (i = 0; i < nr; i++)
        for (j = 0; j < runs[i].n; j++) {
            nr_row *r = &runs[i].r[j];
            char name[48];
            snprintf(name, sizeof name, "%s", r->r.name);
            bench_cmp_row_now(runs[i].test, runs[i].options, runs[i].time, name, r->r.v, r->r.dir, &r->r, r->note, sizeof r->note, r->cnote, sizeof r->cnote);
        }
    *nrun = nr;
    return runs;
}

static void json_pct(FILE *f, const char *key, int have, double v)
{
    if (have && isfinite(v)) fprintf(f, ",\"%s\":%.4g", key, v);
    else fprintf(f, ",\"%s\":null", key);
}

/* [bench-history:json]: one JSON object, {"newest_runs": [{"test", "options" (the options key the comparison uses), "time",
   "busy", "conditions" (4.3 Task 36: the run conditions' token, rc_encode's "gov=...;...;io=-"; null = not known), "rows":
   [{"row", "value", "dir", "vs_last_pct", "vs_best_pct" (null = nothing to compare with), "noise_pct", "in_noise_last",
   "in_noise_best", "last_busy", "older_run", "settings_note", "cond_note" (Task 36: "conditions differed: ..." or "")}]}]}
   - numbers always with a '.' */
static void bench_history_json(srs_out *o)
{
    char *buf = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    int n = 0, i, j;
    nr_run *runs = newest_runs(&n);
    locale_t c = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0), old = c ? uselocale(c) : (locale_t)0;
    if (f) {
        fputs("{\"newest_runs\":[", f);
        for (i = 0; i < n; i++) {
            fputs(i ? ",{\"test\":" : "{\"test\":", f);
            srs_json_str(f, runs[i].test);
            fputs(",\"options\":", f);
            srs_json_str(f, runs[i].options);
            fputs(",\"time\":", f);
            srs_json_str(f, runs[i].time);
            fprintf(f, ",\"busy\":%s,\"conditions\":", runs[i].busy ? "true" : "false");
            if (runs[i].cond[0]) srs_json_str(f, runs[i].cond);
            else fputs("null", f);
            fputs(",\"rows\":[", f);
            for (j = 0; j < runs[i].n; j++) {
                const bench_cmp_row *r = &runs[i].r[j].r;
                fputs(j ? ",{\"row\":" : "{\"row\":", f);
                srs_json_str(f, r->name);
                fprintf(f, ",\"value\":%.17g,\"dir\":%d", r->v, r->dir);
                json_pct(f, "vs_last_pct", r->have_last, r->vs_last_pct);
                json_pct(f, "vs_best_pct", r->have_best, r->vs_best_pct);
                fprintf(f, ",\"noise_pct\":%.4g,\"in_noise_last\":%s,\"in_noise_best\":%s,\"last_busy\":%s,\"older_run\":%s,\"settings_note\":",
                        r->noise_pct, r->in_noise_last ? "true" : "false", r->in_noise_best ? "true" : "false",
                        r->last_busy ? "true" : "false", r->legacy ? "true" : "false");
                srs_json_str(f, runs[i].r[j].note);
                fputs(",\"cond_note\":", f);   /* Task 36: next to the settings note */
                srs_json_str(f, runs[i].r[j].cnote);
                fputc('}', f);
            }
            fputs("]}", f);
        }
        fputs("]}", f);
        fclose(f);
    }
    if (c) { uselocale(old); freelocale(c); }
    if (buf) { so_m(o, C_VALUE, buf); so_par(o); }
    free(buf);
    nr_free(runs, n);
}

/* the text view's part: the newest run of each test with its options key and the two cells of every row */
static void bench_history_newest(srs_out *o)
{
    static const int tabs[] = { 150, 520, 700, 840, 980 };
    int n = 0, i, j;
    nr_run *runs = newest_runs(&n);
    char b[200];
    int legacy = 0, busy = 0;
    const char *setnote = NULL;
    if (!n) { nr_free(runs, n); return; }
    so_par(o);
    so_b(o, C_TEAL, "Newest run of each test, compared with earlier runs (vs last / vs best)");
    so_par(o);
    so_tabs(o, tabs, 5);
    so_row(o, 6, (const char *const[]){ "Test", "Options", "Row", "Value", "vs last", "vs best" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < n; i++)
        for (j = 0; j < runs[i].n; j++) {
            const bench_cmp_row *r = &runs[i].r[j].r;
            char v[40];
            snprintf(v, sizeof v, "%.4g", r->v);
            if (r->have) { legacy |= r->legacy; busy |= r->last_busy; }
            if (!setnote && runs[i].r[j].note[0]) setnote = runs[i].r[j].note;
            so_row(o, 6, (const char *const[]){ j ? "" : runs[i].test, j ? "" : runs[i].options[0] ? runs[i].options : "-", r->name, v, r->last, r->best },
                   (const int[]){ C_PURPLE, C_VALUE, C_VALUE, C_BLACK, r->clast, r->cbest });
        }
    so_par(o);
    if (busy) { so_t(o, C_ORANGE, "(busy) vs last: that run was marked busy (other programs were using the CPU), so its result was likely lower than this PC can do."); so_par(o); }
    if (legacy) so_note(o, "older run: compared with the Benchmark History from before SRS 4.3 (no newer run with the same options and build yet).");
    if (setnote) { snprintf(b, sizeof b, "%.150s - see Boot Check", setnote); so_t(o, C_ORANGE, b); so_par(o); }
    /* 4.3 Task 36: the conditions note like the settings note - a plain line, never a cell's colour; one per test that has one
       (each test's newest run is compared with its own earlier run), named */
    for (i = 0; i < n; i++)
        for (j = 0; j < runs[i].n; j++)
            if (runs[i].r[j].cnote[0]) {
                char cb[280];
                snprintf(cb, sizeof cb, "%.47s: %s", runs[i].test, runs[i].r[j].cnote);
                so_t(o, C_ORANGE, cb);
                so_par(o);
                break;
            }
    so_note(o, "Options: the run's settings as the comparison matches them (without full= and max=, which change from run to run on "
               "their own). Every result shows the same two columns under \"Compared with earlier runs\"; ~/.cache/srs/bench-rows.tsv "
               "keeps the rows. In JSON: sysreport-search '-save=[bench-history:json]'.");
    nr_free(runs, n);
}

/* 4.3 Task 36: a history line's 11th field, conditions (not split yet: the line keeps its tabs); "-" when the line has none */
static void hist_cond_of(const char *l, char *out, size_t n)
{
    int k;
    for (k = 0; k < 10 && l; k++) if ((l = strchr(l, '\t'))) l++;
    snprintf(out, n, "%.*s", l ? (int)strcspn(l, "\t") : 1, l ? l : "-");
}

/* [bench-history] - the run history of the CPU Benchmark, IPI Delay, SRS Pi, Crypto, Prime sieve and the other benchmarks, newest first */
static void s_bench_history(srs_out *o)
{
    static const int tabs[] = { 150, 220, 520, 980, 1290 };
    char path[1100], *txt, *lines[400];
    const char *h = getenv("HOME");
    int n = 0, i;
    if (o->arg && !strcmp(o->arg, "json")) { bench_history_json(o); return; }   /* 4.3 Task 20: [bench-history:json] */
    so_siv_header(o, "Benchmark history (newest first)");
    snprintf(path, sizeof path, "%s/.cache/srs/bench-history.tsv", h ? h : "");
    if (rd_all(path, &txt) < 0) {
        so_kv(o, "Status", C_ORANGE, "No runs yet");
        so_note(o, "Every run of CPU Benchmark, CPU IPI Delay, Cache & Memory, Storage, OS Latency, CPU Compute, Everyday Work, Network, GPU Benchmark, GPU Burnin, GPU Compute comparison, SRS Pi, Crypto and Prime Sieve adds a line to ~/.cache/srs/bench-history.tsv.");
        return;
    }
    {
        char *save = NULL, *l;
        for (l = strtok_r(txt, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
            if (!strncmp(l, "time\t", 5)) continue;
            if (n == 400) { memmove(lines, lines + 1, sizeof lines - sizeof *lines); n--; }
            lines[n++] = l;
        }
    }
    so_tabs(o, tabs, 5);
    so_row(o, 6, (const char *const[]){ "When", "Test", "Settings", "Result", "Build", "Other programs" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = n - 1; i >= 0; i--) {
        /* 4.3: time, test, settings, result, build, other_cpu_pct, busiest, busiest_core_pct, mem_mts, mb_bytes and (Task 36)
           conditions; a line written before 4.3 has only the first five, one before Task 36 the first ten: the rest are "-" */
        char *c[11] = { "", "", "", "", "", "-", "-", "-", "-", "-", "-" }, *save = NULL, *f, other[128];
        int k = 0, busy = 0;
        rc_info rc;
        for (f = strtok_r(lines[i], "\t", &save); f && k < 11; f = strtok_r(NULL, "\t", &save)) c[k++] = f;
        if (strcmp(c[5], "-")) {   /* measured: the other programs' share of the whole CPU, and the busiest one */
            double tot = atof(c[5]), core = strcmp(c[7], "-") ? atof(c[7]) : 0;
            busy = tot >= BUSY_TOTAL_WARN_PCT || core >= BUSY_CORE_WARN_PCT;   /* the result line's own rule (busy.h) */
            if (strcmp(c[6], "-")) snprintf(other, sizeof other, "%s%s %% of the CPU, %.15s %s %% of one core", busy ? "BUSY: " : "", c[5], c[6], c[7]);
            else snprintf(other, sizeof other, "%s%s %% of the CPU", busy ? "BUSY: " : "", c[5]);
        } else snprintf(other, sizeof other, "-");
        c[5] = other;
        so_row(o, 6, (const char *const *)c,
               (const int[]){ C_GRAY, C_PURPLE, C_VALUE, strstr(c[3], "WRONG") ? C_RED : C_BLACK, C_GRAY, busy ? C_ORANGE : C_GRAY });
        /* 4.3 Task 36: the run conditions on a line of their own under the run (a column would make the table too wide) - only
           where they change: under the newest run, and under a run whose conditions differ from the next older one shown (or
           that has none older); the warning under the run whenever one lowers its results. Nothing when not known ("-") */
        if (strcmp(c[10], "-") && rc_decode(c[10], &rc) == 0) {
            char cl[640], w[300], ln[660], older[400];
            if (i > 0) hist_cond_of(lines[i - 1], older, sizeof older);
            if (i == n - 1 || i == 0 || strcmp(older, c[10])) {
                rc_line(&rc, cl, sizeof cl);
                if (cl[0]) { snprintf(ln, sizeof ln, "    %s", cl); so_t(o, C_GRAY, ln); so_par(o); }
            }
            if (rc_warning(&rc, w, sizeof w)) { snprintf(ln, sizeof ln, "    Warning: %s", w); so_t(o, C_ORANGE, ln); so_par(o); }
        }
    }
    so_par(o);
    so_note(o, "Compare results only between runs with the same settings and the same Build: a package built for any x86-64 CPU "
               "scores lower than one built for this CPU (-march=native).");
    so_note(o, "Other programs: how much of the whole CPU other programs used during the run, and the busiest of them (its share "
               "of one core); \"-\" = not measured (runs before SRS 4.3). BUSY: another program used 10 % or more of the whole "
               "CPU, or one program 50 % or more of one core - that run's result is likely lower than this PC can do; run it "
               "again with the other program closed before you compare it.");
    so_note(o, "Run conditions: the software settings a run ran under - the CPU driver and governor, EPP, boost, the CPU clock "
               "range, the tuned profile, the sched_ext scheduler, THP and, for a storage run, the drive's I/O scheduler; none for "
               "runs before SRS 4.3. They are shown where they change: in a line under the newest run and under each run whose "
               "conditions differ from the run before it. A run without its own line ran under the conditions of the nearest "
               "line below it. A warning under a run: a setting that lowered its results (boost off, the powersave governor "
               "without EPP, the highest CPU clock capped).");
    free(txt);
    bench_history_newest(o);   /* 4.3 Task 20 */
}

/* [lookup] - SIV's Lookup panel: the name-database files and program files */
static void file_row(srs_out *o, const char *desc, const char *path, const char *ident, const char *url)
{
    so_row(o, 5, (const char *const[]){ desc, path, ident, "UTF-8", url }, (const int[]){ C_LABEL, C_PURPLE, C_TEAL, C_ORANGE, C_VALUE });
}

static void ids_ident(const char *path, char *out, size_t sz)
{
    char *txt, ver[64] = "?", date[64] = "?", *p;
    long n = 0;
    struct stat st;
    snprintf(out, sz, "not found");
    if (rd_all(path, &txt) < 0) return;
    for (p = txt; *p; ) {
        char *e = strchr(p, '\n');
        if (*p == '#') {
            const char *q = p + 1;
            while (*q == ' ' || *q == '\t') q++;
            if (!strncmp(q, "Version:", 8)) sscanf(q + 8, " %63s", ver);
            else if (!strncmp(q, "Date:", 5)) sscanf(q + 5, " %63[^\n]", date);
        } else if (*p != '\n') n++;   /* every record line (vendors, devices, subsystems) */
        if (!e) break;
        p = e + 1;
    }
    free(txt);
    if (stat(path, &st) == 0 && !strcmp(ver, "?")) snprintf(ver, sizeof ver, "%ld bytes", (long)st.st_size);
    snprintf(out, sz, "Date %s  Version %s  (%ld)", date, ver, n);
}

static void s_lookup(srs_out *o)
{
    static const int tabs[] = { 150, 520, 840, 900 };
    char id[256], exe[1024] = "";
    ssize_t l;
    so_siv_header(o, "Lookup (name databases and program files)");
    so_tabs(o, tabs, 4);
    so_row(o, 5, (const char *const[]){ "Description", "File Specification", "Current Identification", "Code Page", "WEB Download Location" },
           (const int[]){ C_LABEL, C_PURPLE, C_TEAL, C_ORANGE, C_VALUE });
    {   /* 2.4: the copy in use, the user's (Tools > Update hardware lists) or the system's, whichever is newer */
        static const char *const desc[SRS_NLISTS] = { "PCI Device Names", "USB Device Names", "PNP / Monitor Names" };
        int k;
        for (k = 0; k < SRS_NLISTS; k++) {
            char p[1200];
            if (!srs_ids_path(srs_lists[k].file, p, sizeof p, NULL)) snprintf(p, sizeof p, "/usr/share/hwdata/%s", srs_lists[k].file);
            ids_ident(p, id, sizeof id);
            file_row(o, desc[k], p, id, srs_lists[k].url);
        }
    }
    ids_ident("/usr/share/hwdata/oui.txt", id, sizeof id);
    file_row(o, "MAC Vendor Names", "/usr/share/hwdata/oui.txt", id, "https://standards-oui.ieee.org/oui/oui.txt");
    if ((l = readlink("/proc/self/exe", exe, sizeof exe - 1)) > 0) exe[l] = 0;
    file_row(o, "SRS Program", exe, "V" SRS_VERSION, "-");
    file_row(o, "SRS Kernel Driver", "none", "srs-gui uses no kernel driver; root data via srs-root", "-");
    so_par(o);
    so_note(o, "Newer lists: Tools > Update hardware lists (or sysreport-search update-lists) downloads them on request into ~/.local/share/srs/lists; nothing is fetched otherwise.");
}

/* [ping] - default gateway only */
static void s_ping(srs_out *o)
{
    char *route, gw[64] = "", *out = NULL, *p;
    if (rd_all("/proc/net/route", &route) >= 0) {
        for (p = strtok(route, "\n"); p; p = strtok(NULL, "\n")) {
            char ifn[32];
            unsigned dst, g, flags;
            if (sscanf(p, "%31s %x %x %x", ifn, &dst, &g, &flags) == 4 && dst == 0 && g) {
                snprintf(gw, sizeof gw, "%u.%u.%u.%u", g & 255, (g >> 8) & 255, (g >> 16) & 255, g >> 24);
                break;
            }
        }
        free(route);
    }
    so_siv_header(o, "Ping");
    if (!*gw) { so_err(o, "No IPv4 default gateway"); return; }
    so_kv(o, "Target", C_PURPLE, gw);
    so_par(o);
    {
        const char *argv[] = { "ping", "-c", "3", "-i", "0.2", "-W", "1", gw, NULL };
        int rc = run_out(&out, argv);
        if (rc < 0) so_err(o, "ping not available");
        else so_lines(o, rc == 0 ? C_BLACK : C_RED, out);
    }
    free(out);
}

/* [reg-find] - SIV searches the registry; the Linux equivalent is the text configuration in /etc
   and ~/.config. Bounded walk (depth 4, files <= 256 KB). arg = pattern (regex). */
static int rf_hits;
static void rf_walk(srs_out *o, srs_re *re, const char *dir, int depth)
{
    DIR *d;
    struct dirent *e;
    if (depth > 4 || rf_hits >= 200 || !(d = opendir(dir))) return;
    while ((e = readdir(d)) && rf_hits < 200) {
        char path[2048];
        struct stat st;
        if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2]))) continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (lstat(path, &st)) continue;
        if (S_ISDIR(st.st_mode)) { rf_walk(o, re, path, depth + 1); continue; }
        if (!S_ISREG(st.st_mode) || st.st_size > 256 * 1024 || strstr(path, "shadow") || strstr(path, "gshadow")) continue;
        {
            FILE *f = fopen(path, "rb");
            char line[1024];
            int ln = 0;
            if (!f) continue;
            while (fgets(line, sizeof line, f) && rf_hits < 200) {
                int so_, eo, len;
                ln++;
                if (memchr(line, 0, strlen(line) + 1) != line + strlen(line)) break;   /* binary */
                line[strcspn(line, "\n")] = 0;
                len = (int)strlen(line);
                if (srs_re_search(re, line, len, 0, &so_, &eo)) {
                    so_f(o, C_PURPLE, "%s:%d", path, ln);
                    so_tab(o);
                    so_m(o, C_BLACK, line);
                    so_par(o);
                    rf_hits++;
                }
            }
            fclose(f);
        }
    }
    closedir(d);
}

static void s_reg_find(srs_out *o)
{
    static const int tabs[] = { 420 };
    char err[256], cfg[1024];
    srs_re *re;
    const char *h = getenv("HOME");
    so_siv_header(o, "Configuration Find (Linux equivalent of SIV's Registry Find)");
    so_tabs(o, tabs, 1);
    if (!o->arg || !*o->arg) {
        so_kv(o, "Usage", C_PURPLE, "reg-find:PATTERN  (regex; searches /etc and ~/.config text files)");
        return;
    }
    if (!(re = srs_re_compile(o->arg, 1, 0, err, sizeof err))) { so_f(o, C_RED, "Match String [%s] is Invalid: %s", o->arg, err); so_par(o); return; }
    rf_hits = 0;
    rf_walk(o, re, "/etc", 0);
    snprintf(cfg, sizeof cfg, "%s/.config", h ? h : "");
    rf_walk(o, re, cfg, 0);
    srs_re_free(re);
    so_par(o);
    if (!rf_hits) so_f(o, C_RED, "No Matches for %s", o->arg);
    else so_f(o, C_GREEN, "%d Matches%s", rf_hits, rf_hits >= 200 ? " (limit 200)" : "");
    so_par(o);
}

/* [id-lookup] - device-ID lookup (arg "1002:7550[:SSSS:ssss][:RR]" or "usb:1d6b:0002") */
static void s_id_lookup(srs_out *o)
{
    static const int tabs[] = { 24, 220, 700 };
    const char *a = o->arg;
    enum srs_bus bus = BUS_PCI;
    srs_db db;
    srs_result r;
    char err[256];
    int i;
    so_siv_header(o, "Device ID Lookup");
    if (!a || !*a) { so_kv(o, "Usage", C_PURPLE, "id-lookup:VVVV:DDDD[:SSSS:ssss][:RR]   or   id-lookup:usb:VVVV:PPPP"); return; }
    if (!strncmp(a, "usb:", 4)) { bus = BUS_USB; a += 4; }
    if (srs_db_load(&db, bus)) { so_err(o, "cannot find the .ids file"); return; }
    if (srs_resolve(&db, a, MODE_TREE, &r, err, sizeof err)) { so_err(o, err); srs_db_free(&db); return; }
    so_tabs(o, tabs, 3);
    for (i = 0; i < r.nchain; i++) {
        so_t(o, C_ORANGE, i == r.matched ? "<" : ""); so_tab(o);
        so_t(o, i == r.matched ? C_PURPLE : C_GRAY, r.chain[i]); so_tab(o);
        so_t(o, r.name[i][0] ? C_BLACK : C_GRAY, r.name[i][0] ? r.name[i] : "(no entry)"); so_par(o);
    }
    so_par(o);
    so_tabs(o, (const int[]){ 110 }, 1);
    so_kv(o, "Vendor", C_VALUE, r.vendor);
    if (r.subvendor[0]) so_kv(o, "Subsystem", C_GREEN, r.subvendor);
    so_kv(o, "Stock", C_TEAL, r.stock);
    so_kv(o, "Resolved", C_BLACK, r.resolved[0] ? r.resolved : "No Matches");
    srs_db_free(&db);
}

/* [find] - search the latest sysreport (arg = pattern) */
static void s_find(srs_out *o)
{
    srs_findres fr;
    char err[1400];
    int i, j, k;
    so_siv_header(o, "Find");
    if (!o->arg || !*o->arg) { so_kv(o, "Usage", C_PURPLE, "find:PATTERN   (regex over the newest ~/sysreports report)"); return; }
    if (srs_find(NULL, o->arg, 0, 0, 20, &fr, err, sizeof err)) { so_err(o, err); return; }
    so_f(o, C_TEAL, "Searching %s for \"%s\"", fr.report, o->arg); so_par(o);
    for (i = 0; i < fr.nsec; i++) {
        so_par(o);
        so_f(o, C_VALUE, "== %s - %d Match%s", fr.secs[i].file, fr.secs[i].count, fr.secs[i].count == 1 ? "" : "es"); so_par(o);
        for (j = 0; j < fr.secs[i].nshown; j++) {
            const srs_hit *h = &fr.secs[i].hits[j];
            int at = 0;
            so_f(o, C_GRAY, "%7d: ", h->lineno);
            for (k = 0; k < h->nspan; k++) {
                char seg[2048];
                snprintf(seg, sizeof seg, "%.*s", h->spans[k].so - at, h->text + at); so_m(o, C_BLACK, seg);
                snprintf(seg, sizeof seg, "%.*s", h->spans[k].eo - h->spans[k].so, h->text + h->spans[k].so); so_m(o, C_RED, seg);
                at = h->spans[k].eo;
            }
            so_m(o, C_BLACK, h->text + at);
            so_par(o);
        }
    }
    so_par(o);
    if (fr.total) so_f(o, C_GREEN, "%d Matches in %d of %d sections", fr.total, fr.nsec, fr.nfiles);
    else so_f(o, C_RED, "No Matches for %s", o->arg);
    so_par(o);
    srs_find_free(&fr);
}

/* [all-dev] - every PCI and USB device resolved (SIV's "ALL Dev") */
static void s_all_dev(srs_out *o)
{
    static const int tabs[] = { 110, 300, 450, 660 };
    int b, unresolved = 0;
    so_siv_header(o, "ALL Devices");
    so_tabs(o, tabs, 4);
    for (b = 0; b < 2; b++) {
        srs_db db;
        srs_dev *d;
        int n, i;
        char recs[32];
        enum srs_bus bus = b ? BUS_USB : BUS_PCI;
        if (o->arg && *o->arg && strcmp(o->arg, b ? "usb" : "pci")) continue;
        if (srs_db_load(&db, bus)) continue;
        n = srs_devices(bus, &d);
        if (n < 0) n = 0;
        srs_thousands(db.n, recs, sizeof recs);
        so_f(o, C_VALUE, "[%s] %d devices, %s records ", b ? "USB" : "PCI", n, recs); so_t(o, C_PURPLE, db.path); so_par(o);
        so_row(o, 5, (const char *const[]){ "Slot", "ID", "Matched", "Vendor", "Resolved" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
        for (i = 0; i < n; i++) {
            srs_result r;
            char e[128], name[600];
            int vo;
            if (srs_resolve(&db, d[i].key, MODE_TREE, &r, e, sizeof e)) { memset(&r, 0, sizeof r); r.matched = -1; }
            vo = r.matched < 0 || !strchr(r.chain[r.matched], ':');
            unresolved += vo;
            snprintf(name, sizeof name, "%s", vo ? "Unknown Device" : r.resolved);
            int colons = 0;
            const char *m;
            for (m = r.matched >= 0 ? r.chain[r.matched] : ""; *m; m++) colons += *m == ':';
            if (!vo && r.subvendor[0] && colons < 3) {   /* subsystem key had no entry: name the board vendor */
                size_t l = strlen(name);
                snprintf(name + l, sizeof name - l, "  [subsystem: %s]", r.subvendor);
            }
            so_row(o, 5, (const char *const[]){ d[i].slot, d[i].key, r.matched >= 0 ? r.chain[r.matched] : "-", r.vendor[0] ? r.vendor : "Unknown Vendor", name },
                   (const int[]){ C_LABEL, C_PURPLE, C_TEAL, C_VALUE, vo ? C_RED : C_BLACK });
        }
        so_par(o);
        free(d);
        srs_db_free(&db);
    }
    so_f(o, C_ORANGE, "%d device(s) resolved only to vendor or not at all", unresolved);
    so_par(o);
}

static void s_burnin(srs_out *o)
{
    static const int tabs[] = { 200 };
    burn_sample s;
    burn_sample_now(&s);
    so_siv_header(o, "CPU Burnin");
    so_tabs(o, tabs, 1);
    so_kv(o, "State", C_ORANGE, burn_active() ? "Running" : "Idle (start it from Benchmarks & Stress > Stress & Burnin)");
    so_kvf(o, "Worker threads", C_BLACK, "%d CPUs available", burn_ncpu());
    so_kvf(o, "Hottest CPU sensor", C_BLACK, "%s %.1f°C", s.cpu_temp_name, s.cpu_temp);
    so_kvf(o, "Hottest SIO sensor", C_BLACK, "%s %.1f°C", s.sio_name, s.sio_temp);
    so_kvf(o, "GPU", C_BLACK, "%.0f%% load  %.1f°C  %.0f MHz", s.gpu_load, s.gpu_temp, s.gpu_mhz);
    so_kv(o, "Command line", C_PURPLE, "srs-gui burn [--threads N | --cpus 0,2] [--seconds S] [--mode same|swap] [--limit C] [--cool S] [--cycles N]");
    so_note(o, "Safety: never auto-starts; stops at the temperature limit (default 90 C) and the time cap.");
}

/* 3.2: the Core Cycler's last run (its record: finished, stopped, cut short by a crash, or going now) */
static void s_core_cycler(srs_out *o)
{
    cc_status st;
    cc_cfg c;
    int crashed = 0;
    memset(&st, 0, sizeof st);
    if (!cc_record_get(&st, &c, &crashed)) {
        not_run(o, "Benchmarks & Stress > Core Cycler", "sysreport-search cycle [--preset quick|standard|overnight] [--loads ...] [--cores ...]");
        return;
    }
    cc_render(o, &st, &c);
    if (crashed) so_note(o, "Resume it from Benchmarks & Stress > Core Cycler, or with sysreport-search cycle --resume.");
}

/* 4.0 chain A: the CO Search. A saved report never starts a search and never asks SRS's service (a service request waits for an answer, and a
   section may be drawn on the window's own thread): it says where the tab is and how to see the last search's record */
static void s_co_search(srs_out *o)
{
    static const int tabs[] = { 160 };
    so_tabs(o, tabs, 1);
    so_kv(o, "Status", C_ORANGE, "Not run here");
    so_kv(o, "Run it", C_PURPLE, "Benchmarks & Stress > CO Search");
    so_kv(o, "Command line", C_PURPLE, "sysreport-search co-search [--cores ...] [--floor N] [--resume | --start-over]");
    so_kv(o, "Last search", C_PURPLE, "sysreport-search co-search status (the search record: ~/.local/state/srs/co-search-run.json)");
    so_note(o, "CO Search lowers each core's Curve Optimizer value step by step through SRS's GPU service and tests it under checked loads. "
               "It is never started by -save, and it asks first (the CPU agreement, its limits, any SMU program running).");
}

const srs_item sec_tools[] = {
    { "benchmark", "hardware", "CPU Benchmarks", B_LINUX, 0, "built-in Dhrystone 2.1 / Whetstone", s_benchmark, 0, "tools" },
    { "benchmark-ac", "hardware", "Benchmark: all CPUs concurrent", B_LINUX, 0, "built-in", s_b_ac, 0, "tools" },
    { "benchmark-as", "hardware", "Benchmark: all CPUs sequential", B_LINUX, 0, "built-in", s_b_as, 0, "tools" },
    { "benchmark-dd", "hardware", "Benchmark: D+D then W+W", B_LINUX, 0, "built-in", s_b_dd, 0, "tools" },
    { "benchmark-dw", "hardware", "Benchmark: D+W then W+D", B_LINUX, 0, "built-in", s_b_dw, 0, "tools" },
    { "benchmark-ec", "hardware", "Benchmark: E-cores concurrent", B_ABSENT, 0, "no efficiency cores", s_b_ec, 0, "tools" },
    { "benchmark-ep", "hardware", "Benchmark: E-cores one at a time", B_ABSENT, 0, "no efficiency cores", s_b_ep, 0, "tools" },
    { "benchmark-lc", "hardware", "Benchmark: logical threads concurrent", B_LINUX, 0, "built-in", s_b_lc, 0, "tools" },
    { "benchmark-lp", "hardware", "Benchmark: logical threads one at a time", B_LINUX, 0, "built-in", s_b_lp, 0, "tools" },
    { "benchmark-pc", "hardware", "Benchmark: physical cores concurrent", B_LINUX, 0, "built-in", s_b_pc, 0, "tools" },
    { "benchmark-pp", "hardware", "Benchmark: physical cores one at a time", B_LINUX, 0, "built-in", s_b_pp, 0, "tools" },
    { "ipi-delay", "hardware", "CPU IPI Delay", B_LINUX, 0, "built-in core-to-core ping-pong", s_ipi, 0, "tools" },
    { "ipi-dmp", "hardware", "IPI Dump", B_LINUX, 0, "built-in core-to-core ping-pong", s_ipi, 0, "tools" },
    { "ipi-plots", "hardware", "IPI Plots", B_LINUX, 0, "built-in core-to-core ping-pong", s_ipi, 0, "tools" },
    { "latency", "hardware", "Memory Latency", B_LINUX, 0, "built-in pointer chase", s_latency, 0, "tools" },
    { "cache-memory", "tools", "Cache & Memory Benchmark", B_LINUX, 0, "built-in (bandwidth and latency of the RAM and L1-L3)", s_cachemem, 0, "tools" },
    { "storage-bench", "tools", "Storage Benchmark", B_LINUX, 0, "built-in (temporary test file, O_DIRECT, Linux AIO)", s_storage, 0, "tools" },
    { "os-latency", "tools", "OS Latency Benchmark", B_LINUX, 0, "built-in (system calls, context switches, wake-ups, timers, page faults, file metadata)", s_oslat, 0, "tools" },
    { "cpu-compute", "tools", "CPU Compute Benchmark", B_LINUX, 0, "built-in (matrix multiply, multiply-add, FFT, N-body, Mandelbrot, ray tracer; checked results)", s_compute, 0, "tools" },
    { "everyday-work", "tools", "Everyday Work Benchmark", B_LINUX, 0, "built-in (compression with the system's zlib / zstd / lz4 / xz, sorting, checksums, text, interpreter; checked results)", s_work, 0, "tools" },
    { "net-bench", "tools", "Network Benchmark", B_LINUX, 0, "built-in (loopback TCP / UDP; optional internet test with libcurl, asks first)", s_net, 0, "tools" },
    { "gpu-bench", "tools", "GPU Benchmark", B_LINUX, 0, "built-in, Vulkan loaded at run time (multiply-add FP32 / FP16 / FP64 / INT32, video memory, upload / download, dispatch latency; checked results, asks first)", s_gpu, 0, "tools" },
    { "gpu-burnin", "tools", "GPU Burnin", B_LINUX, 0, "built-in, Vulkan / ROCm-HIP / CUDA / OpenCL loaded at run time (repeated matrix multiplications, compute errors counted, temperature limit; asks first)", s_gpuburn, 0, "tools" },
    { "gpu-tuning", "tools", "SRS Burner (GPU Tuning)", B_LINUX, 0, "/sys/class/drm/card*/device (pp_od_clk_voltage, hwmon); srs-burnerd's socket /run/srs-burnerd.sock (the report: two read requests; changes only from Try a setting / burner apply); /etc/lact/config.yaml (read only)", gtune_section, 0, "tools" },
    { "gpu-compare", "tools", "GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL", B_LINUX, 0, "built-in, every installed back end loaded at run time (own kernel and vendor library side by side on the same GPU; checked results, asks first)", s_gpucompare, 0, "tools" },
    { "srs-pi", "tools", "SRS Pi", B_LINUX, 0, "built-in (Chudnovsky / Gauss-Legendre, checked digits)", s_pi, 0, "tools" },
    { "crypto-bench", "tools", "Crypto Benchmark", B_LINUX, 0, "built-in AES-128 / SHA-256 (AES-NI, SHA-NI)", s_crypto, 0, "tools" },
    { "prime-sieve", "tools", "Prime Sieve", B_LINUX, 0, "built-in segmented sieve of Eratosthenes", s_prime, 0, "tools" },
    { "bench-history", "tools", "Benchmark History", B_LINUX, 0, "~/.cache/srs/bench-history.tsv", s_bench_history, 0, "tools" },
    { "lookup", "hardware", "Lookup", B_LINUX, 0, "/usr/share/hwdata/*.ids", s_lookup, 0, "tools" },
    { "ping", "windows", "Ping", B_LINUX, 0, "ping (default gateway)", s_ping, 0, "tools" },
    { "reg-find", "windows", "Configuration Find", B_LINUX, 0, "/etc, ~/.config", s_reg_find, 0, "tools" },
    { "id-lookup", "tools", "Device ID Lookup", B_LINUX, 0, "hwdata pci.ids / usb.ids", s_id_lookup, 0, "tools" },
    { "find", "tools", "Find", B_LINUX, 0, "~/sysreports newest report", s_find, 0, "tools" },
    { "all-dev", "hardware", "ALL Devices", B_LINUX, 0, "sysfs + hwdata", s_all_dev, 0, "tools" },
    { "burnin", "tools", "Stress & Burnin", B_LINUX, 0, "built-in burner (CPU) and GPU Burnin", s_burnin, 2000, "tools" },
    { "core-cycler", "tools", "Core Cycler", B_LINUX, 0, "built-in (one core at a time under checked loads; run record ~/.local/state/srs/core-cycler-run.json, machine-check errors from the kernel log)", s_core_cycler, 1000, "tools" },
    { "co-search", "tools", "CO Search", B_LINUX, 0, "built-in (one core at a time: its Curve Optimizer lowered through srs-burnerd's CPU session and tested under checked loads; search record ~/.local/state/srs/co-search-run.json)", s_co_search, 1000, "tools" },
    { "memory-test", "tools", "Memory Test", B_LINUX, 0, "built-in (RAM tested in a profile of checked steps; run record ~/.local/state/srs/memtest-run.json, machine-check errors from the kernel log)", s_memory_test, 1000, "tools" },
    { "cpu-stress", "tools", "CPU Stress", B_LINUX, 0, "built-in burner", s_burnin, 2000, "tools" },
    { NULL, NULL, NULL, B_LINUX, 0, NULL, NULL, 0, NULL }
};
