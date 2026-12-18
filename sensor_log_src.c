/* sensor_log_src.c - SRS 4.2.1: what the CSV sensor log reads (see sensor_log.h). Read-only, and nothing new is read with
 * more rights than the Sensors page has:
 *   - hwmon: sens_log_hwmon (sec_sensors.c), the Sensors page's own collect()
 *   - AMD graphics cards (/sys/class/drm/cardN/device, plain sysfs files): gpu_busy_percent, mem_busy_percent,
 *     mem_info_vram_used, and the energy counter of gpu_metrics as watts (gpu_energy.h) when the card's firmware reports it.
 *     A card that is runtime-suspended is not read (its cells stay empty), as everywhere in SRS.
 *   - only when asked (with_pm): the CPU's PM table fields that SRS has mapped (cpu_pm.h: needs the ryzen_smu driver; each read
 *     is a request to the CPU's SMU, so SRS reads it at most once a second, and the log is off for it by default)
 * The "run" column: SRS's one-load-at-a-time lock (bench.lock), which every SRS benchmark, Stress & Burnin, the GPU tests,
 * Memory Test, Core Cycler and CO Search hold while they run.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "sensor_log.h"
#include "sec.h"
#include "srs.h"          /* plat_test_path */
#include "bench.h"        /* bench_lock_holder */
#include "gpu_energy.h"
#include "cpu_pm.h"
#include "cpu_topo.h"

#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* time that also runs while the PC sleeps (a GPU counter's interval across a suspend is long, not short) */
static double boot_s(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_BOOTTIME, &t) != 0) clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static double mono_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static int rd_num(const char *path, double *v)
{
    char b[64], *e;
    if (!rd_str(path, b, sizeof b) || !b[0]) return 0;
    *v = strtod(b, &e);
    return e != b;
}

/* ---------------------------------------------------------------- the GPU energy counter as watts */
/* per card: the start of the interval (a value and when SRS first saw it), the last watts. The 4.2.1 held-counter rule as
   in sec_sensors.c: a counter that has held its value is averaged over 1.5 s at least; no new value yet = the last watts of
   the last 10 s; unchanged for 2.5 s = not moving (an awake card always uses power): no reading, never 0 W.
   4.2.1: the counter's unit is documented only for data-centre cards, so its watts are written only while they agree with
   the card's reported power by Power & Cost's plausibility check (ge_check_add, gpu_energy.h: the last 20 s at 5 W or
   more, compared all the time; the same check, run here per card for this program's run). Before the first agreement, and
   while a later window does not agree, the cell is empty and the summary says so (slog_gpu_check_notes) */
typedef struct { char card[32], dn[32]; unsigned long long e0; double t0, lw, lt; int have, held, wide; ge_check_t chk; } gen_st;
static gen_st g_gen[8];
static int g_ngen;
static pthread_mutex_t g_gmx = PTHREAD_MUTEX_INITIALIZER;

/* sw: the card's reported power now (W, NAN = no reading), for the check. Returns the watts to write: NAN unless the
   check has passed */
static double gpu_counter_watts(const char *card, const char *dn, const ge_read_t *r, double sw)
{
    gen_st *g = NULL;
    double t = boot_s(), w = NAN, span, d;
    int i, wrap = 0;
    pthread_mutex_lock(&g_gmx);
    for (i = 0; i < g_ngen; i++) if (!strcmp(g_gen[i].card, card)) g = &g_gen[i];
    if (!g && g_ngen < 8) {
        g = &g_gen[g_ngen++];
        memset(g, 0, sizeof *g);
        snprintf(g->card, sizeof g->card, "%s", card);
        snprintf(g->dn, sizeof g->dn, "%s", dn);
        g->lw = NAN;
        ge_check_init(&g->chk);
    }
    if (!g) goto out;
    if (!r || r->st != GE_OK) { g->have = 0; g->lw = NAN; goto out; }   /* (r NULL: the card is asleep) */
    if (r->raw > 0xFFFFFFFFULL) g->wide = 1;
    if (!g->have) { g->e0 = r->raw; g->t0 = t; g->have = 1; goto out; }
    span = t - g->t0;
    /* a 32-bit counter can wrap unseen once every 65.5 s at 1000 W: past that, one wrap cannot be told from two, so
       that interval is not read (as pm_counter_step does for Power & Cost); this value is the new start */
    if (!g->wide && span * 1000.0 >= GE_WRAP_UNITS * GE_UNIT_UJ / 1e6) { g->e0 = r->raw; g->t0 = t; g->held = 0; g->lw = NAN; goto out; }
    if (r->raw == g->e0) {   /* no new value since SRS first saw this one */
        g->held = 1;
        if (span < 2.5 && !isnan(g->lw) && t - g->lt < 10) w = g->lw;
        goto out;
    }
    if (r->raw > g->e0) d = (double)(r->raw - g->e0);
    else if (!g->wide) { d = (double)r->raw + GE_WRAP_UNITS - (double)g->e0; wrap = 1; }   /* a 32-bit wrap */
    else { g->e0 = r->raw; g->t0 = t; goto out; }   /* went down: a reset; this value is the new start */
    if (g->held && span < 1.5) { if (!isnan(g->lw) && t - g->lt < 10) w = g->lw; goto out; }   /* too soon: keep the start */
    w = span > 0 ? d * GE_UNIT_UJ / 1e6 / span : NAN;
    if (!(w >= 0 && w <= 1000)) w = NAN;   /* a reset seen as a jump */
    /* (finding 9) a counter that restarted (a GPU reset, a resume) just below 2^32 looks like a wrap: a wrap is a value only
       when it agrees with the card's reported power, else this value is the new start (an empty cell); never in the check */
    if (wrap && !isnan(w) && !ge_wrap_plausible(w, sw)) { g->e0 = r->raw; g->t0 = t; g->held = 0; g->lw = NAN; w = NAN; goto out; }
    if (!isnan(w) && !wrap) ge_check_add(&g->chk, w, sw, span);
    g->e0 = r->raw;
    g->t0 = t;
    g->lw = w;
    g->lt = t;
out:
    if (g && g->chk.st <= 0) w = NAN;   /* never a number from an unverified counter */
    pthread_mutex_unlock(&g_gmx);
    return w;
}

/* the card's reported power (amdgpu power1_average, else power1_input; microwatts) in watts, NAN when there is none */
static double card_sampled_w(const char *dn)
{
    char base[200], p[400], **h;
    int nh = 0, i;
    double v = NAN;
    snprintf(base, sizeof base, "/sys/class/drm/%s/device/hwmon", dn);
    nh = dir_list(base, &h);
    for (i = 0; i < nh && isnan(v); i++) {
        if (strncmp(h[i], "hwmon", 5)) continue;
        snprintf(p, sizeof p, "%s/%s/power1_average", base, h[i]);
        if (!rd_num(p, &v)) { snprintf(p, sizeof p, "%s/%s/power1_input", base, h[i]); if (!rd_num(p, &v)) v = NAN; }
    }
    if (nh > 0) dir_free(h, nh);
    return isnan(v) ? NAN : v / 1e6;
}

int slog_gpu_check_notes(char *out, size_t n, const char *only)
{
    size_t o = 0;
    int i, k = 0;
    char key[96], ratio[32], secs[32];   /* (finding 11: numbers with a decimal point in every locale) */
    if (n) out[0] = 0;
    pthread_mutex_lock(&g_gmx);
    for (i = 0; i < g_ngen && o + 1 < n; i++) {
        const gen_st *g = &g_gen[i];
        int l;
        snprintf(key, sizeof key, "drm-%s/energy_accumulator\n", g->card);
        if (only && !strstr(only, key)) continue;   /* not a column of this log */
        slog_fmt(ratio, sizeof ratio, "%.3g", g->chk.ratio);
        slog_fmt(secs, sizeof secs, "%.0f", g->chk.t);
        if (g->chk.st > 0 && !g->chk.fails)
            l = snprintf(out + o, n - o, "  %s GPU energy counter power: checked - it agreed with the card's reported power "
                         "(%s times it over the last %s s checked); values from its first agreement on.\n", g->dn, ratio, secs);
        else if (g->chk.st > 0)
            l = snprintf(out + o, n - o, "  %s GPU energy counter power: checked - it agrees with the card's reported power now "
                         "(%s times it over the last %s s checked), but it left the band %d time%s during the log: the cells "
                         "are empty while it did not agree.\n", g->dn, ratio, secs, g->chk.fails, g->chk.fails == 1 ? "" : "s");
        else if (g->chk.st < 0 && g->chk.passes)
            l = snprintf(out + o, n - o, "  %s GPU energy counter power: it agreed with the card's reported power at first, then "
                         "read %s times it over the last %s s checked: the cells are empty from then on (while it does not "
                         "agree).\n", g->dn, ratio, secs);
        else if (g->chk.st < 0)
            l = snprintf(out + o, n - o, "  %s GPU energy counter power: unverified - it read %s times the card's reported "
                         "power over the last %s s checked, so no value was written (the counter's unit is not documented for "
                         "this card).\n", g->dn, ratio, secs);
        else if (g->have || g->chk.t > 0)
            l = snprintf(out + o, n - o, "  %s GPU energy counter power: unverified - not yet checked against the card's "
                         "reported power (that needs %.0f s with the card at %.0f W or more; %s s so far), so no value was "
                         "written.\n", g->dn, GE_CHECK_S, GE_CHECK_W, secs);
        else continue;
        if (l < 0) break;
        o += (size_t)l < n - o ? (size_t)l : n - o - 1;
        k++;
    }
    pthread_mutex_unlock(&g_gmx);
    return k;
}

static __thread int t_more;   /* readings that did not fit (slog_values) */
static int put(slog_val *out, int n, int max, const char *key, const char *name, const char *unit, int dec, double v, int opt)
{
    slog_val *x;
    if (n >= max) { t_more++; return n; }
    x = &out[n];
    memset(x, 0, sizeof *x);
    snprintf(x->key, sizeof x->key, "%s", key);
    snprintf(x->name, sizeof x->name, "%s", name);
    snprintf(x->unit, sizeof x->unit, "%s", unit);
    x->dec = dec;
    x->v = v;
    x->opt = opt;
    return n + 1;
}

static int drm_values(slog_val *out, int n, int max)
{
    char **cards;
    int nc = dir_list("/sys/class/drm", &cards), i;
    for (i = 0; i < nc; i++) {
        char p[400], tp[1200], lk[400], drv[64] = "", pci[64] = "", st[32], key[96], name[128];
        const char *dn = cards[i], *b;
        ssize_t l;
        int asleep;
        double v;
        if (strncmp(dn, "card", 4) || strchr(dn, '-')) continue;
        snprintf(p, sizeof p, "/sys/class/drm/%s/device/driver", dn);
        if ((l = readlink(plat_test_path(p, tp, sizeof tp), lk, sizeof lk - 1)) <= 0) continue;
        lk[l] = 0;
        b = strrchr(lk, '/') ? strrchr(lk, '/') + 1 : lk;
        snprintf(drv, sizeof drv, "%s", b);
        if (strcmp(drv, "amdgpu")) continue;
        snprintf(p, sizeof p, "/sys/class/drm/%s/device", dn);
        if ((l = readlink(plat_test_path(p, tp, sizeof tp), lk, sizeof lk - 1)) > 0) {
            lk[l] = 0;
            b = strrchr(lk, '/') ? strrchr(lk, '/') + 1 : lk;
            snprintf(pci, sizeof pci, "%s", b);
        }
        if (!pci[0]) snprintf(pci, sizeof pci, "%s", dn);
        snprintf(p, sizeof p, "/sys/class/drm/%s/device/power/runtime_status", dn);
        asleep = rd_str(p, st, sizeof st) && !strcmp(st, "suspended");   /* never woken: empty cells */
        {
            static const struct { const char *file, *what, *unit; double div; int dec; } f[] = {
                { "gpu_busy_percent", "GPU busy", "%", 1, 0 },
                { "mem_busy_percent", "memory busy", "%", 1, 0 },
                { "mem_info_vram_used", "VRAM used", "MiB", 1048576.0, 0 },
            };
            size_t k;
            for (k = 0; k < sizeof f / sizeof f[0]; k++) {
                snprintf(p, sizeof p, "/sys/class/drm/%s/device/%s", dn, f[k].file);
                if (!path_exists(p)) continue;
                v = NAN;
                if (!asleep && rd_num(p, &v)) v /= f[k].div;
                snprintf(key, sizeof key, "drm-%s/%s", pci, f[k].file);
                snprintf(name, sizeof name, "%s %s", dn, f[k].what);
                n = put(out, n, max, key, name, f[k].unit, f[k].dec, v, 0);
            }
        }
        snprintf(p, sizeof p, "/sys/class/drm/%s/device/gpu_metrics", dn);
        if (asleep) gpu_counter_watts(pci, dn, NULL, NAN);   /* asleep: a new start when it wakes */
        else if (path_exists(p)) {
            ge_read_t r;
            ge_read(p, &r);
            /* (also forgets the start of a counter that is not reported; NAN until the check has passed) */
            double w = gpu_counter_watts(pci, dn, &r, r.st == GE_OK ? card_sampled_w(dn) : NAN);
            if (r.st == GE_OK) {   /* a column only while the card's firmware reports it */
                snprintf(key, sizeof key, "drm-%s/energy_accumulator", pci);
                snprintf(name, sizeof name, "%s GPU energy counter power", dn);
                n = put(out, n, max, key, name, "W", 2, w, 0);
            }
        }
    }
    if (nc > 0) dir_free(cards, nc);
    return n;
}

/* ---------------------------------------------------------------- the PM table (optional) */
static int pm_values(slog_val *out, int n, int max)
{
    char why[300], key[96], name[128];
    const char *dir = cpm_report_dir(why, sizeof why);
    ct_core cores[CT_MAX_CORES];
    int nc = ct_cores(cores, CT_MAX_CORES), nf = 0, ncf = 0, i, k;
    cpm_vals v;
    const cpm_field *f;
    const cpm_cfield *cf;
    if (!dir || nc <= 0) return n;
    if (cpm_load(dir, nc, &v, why, sizeof why) != 0) return n;   /* the version / core gates run before pm_table is read */
    f = cpm_fields(v.version, &nf);
    for (i = 0; f && i < nf; i++) {
        double x;
        if (cpm_get(&v, f[i].id, &x) != CPM_OK) continue;
        snprintf(key, sizeof key, "pm/%s", f[i].key);
        snprintf(name, sizeof name, "PM table %s", f[i].label);
        n = put(out, n, max, key, name, f[i].unit, !strcmp(f[i].unit, "V") ? 3 : !strcmp(f[i].unit, "MHz") ? 0 : 1, x, 1);
    }
    cf = cpm_cfields(v.version, &ncf);
    for (i = 0; cf && i < ncf; i++)
        for (k = 0; k < nc && k < CPM_MAXC; k++) {
            if (cf[i].id < 0 || cf[i].id >= CPMC_N || v.chave[cf[i].id][k] != CPM_OK) continue;
            snprintf(key, sizeof key, "pm/core%d/%s", k, cf[i].key);
            snprintf(name, sizeof name, "PM table core %d %s", k, cf[i].label);
            n = put(out, n, max, key, name, cf[i].unit, !strcmp(cf[i].unit, "C") ? 1 : 3, v.c[cf[i].id][k], 1);
        }
    return n;
}

int slog_values(slog_val *out, int max, int with_pm, int *more)
{
    int n;
    t_more = 0;
    n = sens_log_hwmon(out, max, &t_more);
    if (n < 0) n = 0;
    n = drm_values(out, n, max);
    if (with_pm) n = pm_values(out, n, max);
    if (more) *more = t_more;
    return n;
}

void slog_current_run(char *out, size_t n)
{
    if (!n) return;
    out[0] = 0;
    if (!bench_lock_holder(out, n)) out[0] = 0;
}

/* ---------------------------------------------------------------- a whole log */

static double wall_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

int slog_run(slog_job *j)
{
    slog L;
    slog_val *v = calloc(SLOG_MAXVAL, sizeof *v);
    unsigned char *keep = calloc(SLOG_MAXVAL, 1);
    int nv, rc = 0, more = 0;
    double t0, mono, next, tw, tm;   /* tw, tm: when the row's readings were started (its time stamp) */
    char gpu_cols[1024];
    long k = 0;
    j->ncol = 0; j->rows = 0; j->elapsed = 0; j->run[0] = 0; j->err[0] = 0; j->sumpath[0] = 0; j->why = "";
    if (!v || !keep) { snprintf(j->err, sizeof j->err, "out of memory"); free(v); free(keep); return 2; }
    tw = wall_s();
    tm = mono_s();
    nv = slog_values(v, SLOG_MAXVAL, j->with_pm, &more);
    if (!nv) { snprintf(j->err, sizeof j->err, "no sensor found (no hwmon driver loaded?)"); free(v); free(keep); return 2; }
    if (!slog_pick(v, nv, j->pat, j->npat, keep)) {
        snprintf(j->err, sizeof j->err, "no sensor matches --sensors (sysreport-search sensors --columns lists them)");
        free(v); free(keep); return 2;
    }
    if (slog_open(&L, j->path, j->interval, v, nv, keep, j->err, sizeof j->err) != 0) { free(v); free(keep); return 2; }
    L.drop_vals = more;
    j->ncol = L.ncol;
    t0 = tm;
    for (;;) {
        if (j->get_run) j->get_run(j->run, sizeof j->run, j->ud);
        else slog_current_run(j->run, sizeof j->run);
        if (slog_row(&L, tw, tm, j->run, v, nv) != 0) {
            snprintf(j->err, sizeof j->err, "a row could not be written to %s", strcmp(j->path, "-") ? j->path : "standard output");
            j->why = "a row could not be written";
            rc = 1;
            break;
        }
        j->rows = L.rows;
        j->elapsed = mono_s() - t0;
        if (j->progress) j->progress(j, j->ud);
        /* the next row's time on the fixed schedule; a read that took longer than the interval skips the missed times */
        mono = mono_s();
        k++;
        next = t0 + (double)k * j->interval;
        if (next < mono) { k = (long)ceil((mono - t0) / j->interval); next = t0 + (double)k * j->interval; }
        if (j->duration > 0 && next - t0 >= j->duration - 1e-6) { j->why = "the duration was reached"; break; }
        while (!*j->stop && (mono = mono_s()) < next) {
            double w = next - mono;
            usleep((useconds_t)((w > 0.1 ? 0.1 : w) * 1e6));
        }
        if (*j->stop) { j->why = "stopped"; break; }
        tw = wall_s();
        tm = mono_s();
        nv = slog_values(v, SLOG_MAXVAL, j->with_pm, &more);
        if (more > L.drop_vals) L.drop_vals = more;
    }
    j->elapsed = mono_s() - t0;
    {   /* this log's GPU energy-counter columns (their check goes into the summary below) */
        int c;
        size_t o = 0;
        gpu_cols[0] = 0;
        for (c = 0; c < L.ncol; c++) {
            const char *k = L.col[c].key, *e = strstr(k, "/energy_accumulator");
            if (strncmp(k, "drm-", 4) || !e || e[19] || o + strlen(k) + 2 >= sizeof gpu_cols) continue;
            o += (size_t)snprintf(gpu_cols + o, sizeof gpu_cols - o, "%s\n", k);
        }
    }
    if (slog_close(&L, j->why, stderr, j->sumpath, sizeof j->sumpath) != 0 && !rc) {
        snprintf(j->err, sizeof j->err, "the summary could not be written beside %s", j->path);
        rc = 1;
    } else {   /* 4.2.1: the GPU energy counters' check, after the table ("unverified" = their cells were left empty) */
        char notes[2048];
        if (gpu_cols[0] && slog_gpu_check_notes(notes, sizeof notes, gpu_cols) > 0) {
            FILE *f = strcmp(j->path, "-") && j->sumpath[0] ? fopen(j->sumpath, "a") : stderr;
            if (f) {
                fprintf(f, "\nGPU energy counters:\n%s", notes);
                if (f != stderr && fclose(f) != 0 && !rc) { snprintf(j->err, sizeof j->err, "the summary could not be written beside %s", j->path); rc = 1; }
            }
        }
    }
    if (j->progress) j->progress(j, j->ud);
    free(v);
    free(keep);
    return rc;
}

int slog_list_columns(FILE *f, const char *const *pat, int npat, int with_pm)
{
    slog_val *v = calloc(SLOG_MAXVAL, sizeof *v);
    unsigned char *keep = calloc(SLOG_MAXVAL, 1);
    int nv, i, n = 0;
    char b[64];
    if (!v || !keep) { free(v); free(keep); return -1; }
    nv = slog_values(v, SLOG_MAXVAL, with_pm, NULL);
    slog_pick(v, nv, pat, npat, keep);
    for (i = 0; i < nv; i++) {
        if (!keep[i]) continue;
        slog_num(v[i].v, v[i].dec, b, sizeof b);
        fprintf(f, "%s [%s]\t%s\t%s\n", v[i].name, v[i].unit, b[0] ? b : "-", v[i].key);
        n++;
    }
    free(v);
    free(keep);
    return n;
}

/* ---------------------------------------------------------------- sysreport-search sensors */
static volatile int g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }

static const char g_cli_help[] =
    "usage: sysreport-search sensors --log FILE|- [--interval S] [--duration D] [--sensors PATTERN[,PATTERN...]] [--pm-table]\n"
    "       sysreport-search sensors --columns [--sensors PATTERN[,PATTERN...]] [--pm-table]\n"
    "\n"
    "Sensor log: writes the Sensors page's readings to FILE as CSV, one row every S seconds (default 1, 0.5 to 60), until\n"
    "Ctrl+C or for the duration D (90, 90s, 10m, 2h, 1h30m). Columns: time (ISO-8601, milliseconds), elapsed [s], run (the SRS\n"
    "test running at that row, empty when none), then one per sensor with its unit. Every row is written to the disk at once,\n"
    "so a log cut short by a crash or a reset keeps its rows. When it ends, FILE.summary.txt gets the minimum, average and\n"
    "maximum of every column, for the whole log and for each test run. FILE - writes the CSV to standard output and the\n"
    "summary to standard error. Only reads; the file has no host name, user name or serial number in it.\n"
    "\n"
    "  --sensors     only the columns whose name or key matches one of the shell-style patterns, case ignored (\"k10temp*,*fan*\")\n"
    "  --pm-table    add the CPU's PM table fields (ryzen_smu driver; read at most once a second; off by default)\n"
    "  --columns     list the columns a log would have, with the value now and the column's key, and end\n"
    "\n"
    "Exit codes: 0 done, 1 a row could not be written (the rows before it are in the file), 2 usage or could not start\n";

static int g_said;   /* the "Logging ..." line was written (once the first row is in the file) */
static void cli_progress(const slog_job *j, void *ud)
{
    char d[32];
    (void)ud;
    if (!g_said) {
        char iv[32], du[32];
        g_said = 1;
        slog_num(j->interval, j->interval == floor(j->interval) ? 0 : 1, iv, sizeof iv);
        slog_hms(j->duration, du, sizeof du);
        fprintf(stderr, "Logging %d sensors every %s s to %s%s%s%s. Ctrl+C stops it.\n", j->ncol, iv,
                strcmp(j->path, "-") ? j->path : "standard output", j->duration > 0 ? " for " : " until stopped",
                j->duration > 0 ? du : "", j->with_pm ? ", with the PM table" : "");
    }
    if (!isatty(2)) return;
    slog_hms(j->elapsed, d, sizeof d);
    fprintf(stderr, "\r%ld rows, %s so far%s%s   ", j->rows, d, j->run[0] ? ", run: " : "", j->run);
}

int slog_cli(int argc, char **argv)
{
    const char *path = NULL, *pats[64];
    char patbuf[2048] = "";
    double interval = 1, duration = 0;
    int i, npat = 0, pm = 0, cols = 0, rc;
    slog_job j;
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { fputs(g_cli_help, stdout); return 0; }
        else if (!strcmp(a, "--log") && v) { path = v; i++; }
        else if (!strcmp(a, "--interval") && v) {
            char *e;
            interval = strtod(v, &e);
            if (e == v || *e || !(interval >= SLOG_MIN_INTERVAL && interval <= SLOG_MAX_INTERVAL)) {
                fprintf(stderr, "sensors: --interval must be a number of seconds from 0.5 to 60\n%s", g_cli_help);
                return 2;
            }
            i++;
        } else if (!strcmp(a, "--duration") && v) {
            duration = slog_parse_duration(v);
            if (!(duration > 0)) { fprintf(stderr, "sensors: --duration must be like 90, 90s, 10m, 2h or 1h30m\n%s", g_cli_help); return 2; }
            i++;
        } else if (!strcmp(a, "--sensors") && v) {
            size_t l = strlen(patbuf);
            snprintf(patbuf + l, sizeof patbuf - l, "%s%s", l ? "," : "", v);
            i++;
        } else if (!strcmp(a, "--pm-table")) pm = 1;
        else if (!strcmp(a, "--columns")) cols = 1;
        else { fprintf(stderr, "sensors: unknown option or missing value '%s'\n%s", a, g_cli_help); return 2; }
    }
    if (patbuf[0]) {
        char *s = patbuf, *t;
        while ((t = strsep(&s, ",")) && npat < 64) if (*t) pats[npat++] = t;
    }
    if (cols) {
        int n = slog_list_columns(stdout, pats, npat, pm);
        if (n <= 0) { fprintf(stderr, "sensors: %s\n", n < 0 ? "out of memory" : "no sensor matches"); return 2; }
        return 0;
    }
    if (!path) { fprintf(stderr, "sensors: --log FILE (or --columns) is needed\n%s", g_cli_help); return 2; }
    memset(&j, 0, sizeof j);
    j.path = path;
    j.interval = interval;
    j.duration = duration;
    j.pat = pats;
    j.npat = npat;
    j.with_pm = pm;
    j.stop = &g_stop;
    j.progress = cli_progress;
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGHUP, on_sig);
    rc = slog_run(&j);
    if (isatty(2) && j.rows) fputc('\n', stderr);
    if (rc == 2) { fprintf(stderr, "sensors: not started - %s\n", j.err); return 2; }
    {
        char d[32];
        slog_hms(j.elapsed, d, sizeof d);
        fprintf(stderr, "Logged %d sensors, %ld rows over %s (%s).%s%s\n", j.ncol, j.rows, d, j.why,
                j.sumpath[0] ? " Summary: " : "", j.sumpath);
    }
    if (rc) fprintf(stderr, "sensors: %s\n", j.err);
    return rc ? 1 : 0;
}
