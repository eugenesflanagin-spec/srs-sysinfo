/* sensor_log.c - SRS 4.2.1: the timed CSV sensor log's engine: columns, rows, the summary (see sensor_log.h).
 * Plain C and stdio; no sensor is read here.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* FNM_CASEFOLD */
#endif
#include "sensor_log.h"

#include <ctype.h>
#include <errno.h>
#include <fnmatch.h>
#include <locale.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ---------------------------------------------------------------- helpers */

/* numbers in the C locale whatever LC_NUMERIC says (GTK sets the desktop's: "55,3" in German) */
static locale_t c_locale(void)
{
    static locale_t l;
    if (!l) l = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    return l;
}

void slog_num(double v, int dec, char *b, size_t n)
{
    locale_t l = c_locale(), old = (locale_t)0;
    if (!n) return;
    if (isnan(v) || isinf(v)) { b[0] = 0; return; }
    if (dec < 0) dec = 0;
    if (dec > 6) dec = 6;
    if (l) old = uselocale(l);
    snprintf(b, n, "%.*f", dec, v);
    if (l) uselocale(old);
    if (!strcmp(b, "-0") || (b[0] == '-' && strspn(b + 1, "0.") == strlen(b + 1))) memmove(b, b + 1, strlen(b));   /* no "-0.0" */
}

void slog_fmt(char *b, size_t n, const char *fmt, ...)
{
    locale_t l = c_locale(), old = (locale_t)0;
    va_list ap;
    if (!n || !b) return;
    if (l) old = uselocale(l);
    va_start(ap, fmt);
    vsnprintf(b, n, fmt, ap);
    va_end(ap);
    if (l) uselocale(old);
}

void slog_time(double wall, char *b, size_t n)
{
    long long all = llround(wall * 1000.0);   /* milliseconds, rounded (x.123 is 0.12299... in binary) */
    time_t t = (time_t)(all / 1000);
    int ms = (int)(all % 1000);
    struct tm tm;
    char d[40];
    long off;
    if (!localtime_r(&t, &tm)) { snprintf(b, n, "?"); return; }
    strftime(d, sizeof d, "%Y-%m-%dT%H:%M:%S", &tm);
    off = tm.tm_gmtoff;
    snprintf(b, n, "%s.%03d%c%02ld:%02ld", d, ms, off < 0 ? '-' : '+', labs(off) / 3600, labs(off) % 3600 / 60);
}

size_t slog_csv(char *out, size_t on, const char *s)
{
    size_t o = 0;
    int q = 0;
    const char *p;
    if (!on) return 0;
    if (!s) s = "";
    for (p = s; *p; p++) if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') q = 1;
    if (*s && (isspace((unsigned char)s[0]) || isspace((unsigned char)s[strlen(s) - 1]))) q = 1;
    if (q && o + 1 < on) out[o++] = '"';
    for (p = s; *p && o + 2 < on; p++) {
        if (*p == '"') out[o++] = '"';
        out[o++] = *p;
    }
    if (q && o + 1 < on) out[o++] = '"';
    out[o] = 0;
    return o;
}

void slog_hms(double s, char *b, size_t n)
{
    long t = s > 0 ? (long)(s + 0.5) : 0;
    if (t >= 3600) snprintf(b, n, "%ld:%02ld:%02ld", t / 3600, t % 3600 / 60, t % 60);
    else snprintf(b, n, "%ld:%02ld", t / 60, t % 60);
}

double slog_parse_duration(const char *s)
{
    double tot = 0, v;
    char *e;
    int any = 0;
    if (!s || !*s) return -1;
    while (*s) {
        if (!isdigit((unsigned char)*s) && *s != '.') return -1;
        v = strtod(s, &e);
        if (e == s || !(v >= 0) || isinf(v)) return -1;   /* (finding 11: "1e999" is not "for ever") */
        s = e;
        if (*s == 'h' || *s == 'H') { v *= 3600; s++; }
        else if (*s == 'm' || *s == 'M') { v *= 60; s++; }
        else if (*s == 's' || *s == 'S') s++;
        else if (*s) return -1;
        tot += v;
        any = 1;
    }
    return any && isfinite(tot) ? tot : -1;
}

/* ---------------------------------------------------------------- columns */

static int match1(const char *pat, const slog_val *v)
{
    return !fnmatch(pat, v->name, FNM_CASEFOLD) || !fnmatch(pat, v->key, FNM_CASEFOLD);
}

int slog_pick(const slog_val *v, int nv, const char *const *pat, int npat, unsigned char *keep)
{
    int i, k, n = 0;
    for (i = 0; i < nv; i++) {
        int ok = npat <= 0;
        for (k = 0; !ok && k < npat; k++) if (pat[k] && *pat[k] && match1(pat[k], &v[i])) ok = 1;
        if (keep) keep[i] = (unsigned char)ok;
        n += ok;
    }
    return n;
}

static void stat_add(slog_stat *s, double v)
{
    if (!s->n || v < s->min) s->min = v;
    if (!s->n || v > s->max) s->max = v;
    s->sum += v;
    s->n++;
}

/* ---------------------------------------------------------------- the file */

static void put_field(slog *L, const char *s, int first)
{
    char b[600];
    if (!first) fputc(',', L->f);
    slog_csv(b, sizeof b, s);
    fputs(b, L->f);
}

/* write out what is buffered and push it to the disk: a hard reset loses at most the row being written */
static int flush_row(slog *L)
{
    if (fflush(L->f) != 0 || ferror(L->f)) { L->werr = 1; return -1; }
    if (!L->sync_fail && fdatasync(fileno(L->f)) != 0) {
        if (errno == EINVAL || errno == EROFS || errno == ENOTSUP || errno == EBADF) { L->sync_fail = 1; L->sync_errno = errno; }   /* a pipe, a terminal */
        else { L->werr = 1; return -1; }
    }
    return 0;
}

int slog_open(slog *L, const char *path, double interval, const slog_val *v, int nv, const unsigned char *keep, char *err, size_t en)
{
    int i, n = 0;
    char hd[200];
    memset(L, 0, sizeof *L);
    L->cur_run = -1;
    if (en) err[0] = 0;
    if (!path || !*path) { snprintf(err, en, "no file name"); return -1; }
    if (!(interval >= SLOG_MIN_INTERVAL && interval <= SLOG_MAX_INTERVAL)) {
        snprintf(err, en, "the interval must be 0.5 to 60 seconds");   /* (no %f: the desktop's locale may say "0,5") */
        return -1;
    }
    for (i = 0; i < nv; i++) if (!keep || keep[i]) n++;
    if (!n) { snprintf(err, en, "no sensor to log"); return -1; }
    if (n > SLOG_MAXCOL) { L->drop_cols = n - SLOG_MAXCOL; n = SLOG_MAXCOL; }   /* said in the summary */
    if (!(L->col = calloc((size_t)n, sizeof *L->col))) { snprintf(err, en, "out of memory"); return -1; }
    for (i = 0; i < nv && L->ncol < n; i++) {
        slog_col *c;
        if (keep && !keep[i]) continue;
        c = &L->col[L->ncol];
        snprintf(c->key, sizeof c->key, "%s", v[i].key);
        snprintf(c->name, sizeof c->name, "%s", v[i].name);
        snprintf(c->unit, sizeof c->unit, "%s", v[i].unit);
        c->dec = v[i].dec;
        c->last = i;
        L->ncol++;
    }
    L->interval = interval;
    snprintf(L->path, sizeof L->path, "%s", path);
    if (!strcmp(path, "-")) { L->f = stdout; L->to_stdout = 1; }
    else if (!(L->f = fopen(path, "w"))) {
        snprintf(err, en, "cannot write %s: %s", path, strerror(errno));
        free(L->col);
        L->col = NULL;
        return -1;
    }
    put_field(L, "time", 1);
    put_field(L, "elapsed [s]", 0);
    put_field(L, "run", 0);
    for (i = 0; i < L->ncol; i++) {
        if (L->col[i].unit[0]) snprintf(hd, sizeof hd, "%s [%s]", L->col[i].name, L->col[i].unit);
        else snprintf(hd, sizeof hd, "%s", L->col[i].name);
        put_field(L, hd, 0);
    }
    fputs("\r\n", L->f);   /* RFC 4180 line ends: spreadsheets on every system read them */
    if (flush_row(L) != 0) {   /* (finding 11: the file and the columns are not left behind) */
        snprintf(err, en, "cannot write %s: %s", path, strerror(errno));
        if (!L->to_stdout) fclose(L->f);
        L->f = NULL;
        free(L->col);
        L->col = NULL;
        return -1;
    }
    return 0;
}

static const slog_val *find_val(slog_col *c, const slog_val *v, int nv)
{
    int i;
    if (c->last >= 0 && c->last < nv && !strcmp(v[c->last].key, c->key)) return &v[c->last];
    for (i = 0; i < nv; i++) if (!strcmp(v[i].key, c->key)) { c->last = i; return &v[i]; }
    return NULL;
}

int slog_row(slog *L, double wall, double mono, const char *run, const slog_val *v, int nv)
{
    char b[64];
    int i, r = -1;
    double el;
    if (!L->f) return -1;
    if (!L->rows) { L->t0_mono = mono; L->t0_wall = wall; }
    el = mono - L->t0_mono;
    L->last_wall = wall;
    if (!run) run = "";
    if (*run) {   /* the run going on: the same one as at the last row, or a new one */
        if (L->cur_run >= 0 && !strcmp(L->run_name[L->cur_run], run)) r = L->cur_run;
        else if (L->nrun < SLOG_MAXRUN) {
            r = L->nrun++;
            snprintf(L->run_name[r], sizeof L->run_name[r], "%s", run);
            L->run_t0[r] = wall;
        } else if (strncmp(L->drop_last, run, sizeof L->drop_last - 1)) {   /* past the list: counted once, said in the summary */
            L->drop_runs++;
            snprintf(L->drop_last, sizeof L->drop_last, "%s", run);
        }
        if (r >= 0) { L->run_rows[r]++; L->run_t1[r] = wall; }
    }
    L->cur_run = r;
    if (!*run) L->drop_last[0] = 0;
    slog_time(wall, b, sizeof b);
    put_field(L, b, 1);
    slog_num(el, 3, b, sizeof b);
    put_field(L, b, 0);
    put_field(L, run, 0);
    for (i = 0; i < L->ncol; i++) {
        slog_col *c = &L->col[i];
        const slog_val *x = find_val(c, v, nv);
        double y = x ? x->v : NAN;
        if (isinf(y)) y = NAN;
        slog_num(y, c->dec, b, sizeof b);
        put_field(L, b, 0);
        if (!isnan(y)) {
            stat_add(&c->all, y);
            if (r >= 0) stat_add(&c->run[r], y);
        }
    }
    fputs("\r\n", L->f);
    L->rows++;
    return flush_row(L);
}

/* ---------------------------------------------------------------- the summary */

static void sum_table(FILE *f, const slog *L, int r)
{
    int i, w = 6;
    char a[40], b[40], c[40];
    for (i = 0; i < L->ncol; i++) {
        int l = (int)strlen(L->col[i].name);
        if (l > w) w = l;
    }
    if (w > 60) w = 60;
    fprintf(f, "  %-*s  %-5s  %8s  %12s  %12s  %12s\n", w, "Sensor", "Unit", "Readings", "Minimum", "Average", "Maximum");
    for (i = 0; i < L->ncol; i++) {
        const slog_col *col = &L->col[i];
        const slog_stat *s = r < 0 ? &col->all : &col->run[r];
        if (s->n) {
            slog_num(s->min, col->dec, a, sizeof a);
            slog_num(s->sum / (double)s->n, col->dec + 1, b, sizeof b);
            slog_num(s->max, col->dec, c, sizeof c);
        } else { snprintf(a, sizeof a, "-"); snprintf(b, sizeof b, "-"); snprintf(c, sizeof c, "-"); }
        fprintf(f, "  %-*.*s  %-5s  %8ld  %12s  %12s  %12s\n", w, w, col->name, col->unit, s->n, a, b, c);
    }
}

int slog_close(slog *L, const char *why, FILE *sum_to, char *sumpath, size_t sn)
{
    FILE *f = NULL;
    char sp[1100], t0[64], t1[64], d[32], iv[32];
    const char *base;
    int r, rc = 0;
    if (sn) sumpath[0] = 0;
    if (!L->f) { free(L->col); L->col = NULL; return -1; }
    if (fflush(L->f) != 0) L->werr = 1;
    if (!L->to_stdout && fclose(L->f) != 0) L->werr = 1;
    L->f = NULL;
    if (L->to_stdout) f = sum_to;
    else {
        snprintf(sp, sizeof sp, "%s.summary.txt", L->path);
        if ((f = fopen(sp, "w"))) { if (sn) snprintf(sumpath, sn, "%s", sp); }
        else rc = -1;
    }
    if (f) {
        base = strrchr(L->path, '/') ? strrchr(L->path, '/') + 1 : L->path;   /* the name only: no folder in the summary */
        slog_time(L->t0_wall, t0, sizeof t0);
        slog_time(L->last_wall, t1, sizeof t1);
        slog_hms(L->last_wall - L->t0_wall, d, sizeof d);
        slog_num(L->interval, L->interval == floor(L->interval) ? 0 : 1, iv, sizeof iv);
        fprintf(f, "SRS sensor log summary\n\n");
        fprintf(f, "Log file:    %s\n", L->to_stdout ? "(standard output)" : base);
        if (L->rows) {
            fprintf(f, "Started:     %s\n", t0);
            fprintf(f, "Ended:       %s (%s, %ld row%s, one every %s s)\n", t1, d, L->rows, L->rows == 1 ? "" : "s", iv);
        } else fprintf(f, "No rows were written.\n");
        fprintf(f, "Ended by:    %s%s\n", why && *why ? why : "-", L->werr ? " (a row could not be written: disk full or the drive went away?)" : "");
        fprintf(f, "Columns:     %d sensors. Readings that were missing at a row (empty cells) are not in these numbers.\n", L->ncol);
        if (L->drop_cols)   /* (Fable review of 4.2.1, finding 11: nothing is dropped without a word) */
            fprintf(f, "             %d more sensor%s matched but %s not logged: at most %d columns (narrow the list with --sensors).\n",
                    L->drop_cols, L->drop_cols == 1 ? "" : "s", L->drop_cols == 1 ? "was" : "were", SLOG_MAXCOL);
        if (L->drop_vals)
            fprintf(f, "             SRS takes at most %d readings per row; %d more were not read, so they could not be offered as columns.\n",
                    SLOG_MAXVAL, L->drop_vals);
        if (L->sync_fail && !L->to_stdout)
            fprintf(f, "Disk sync:   not possible on this file (%s): the rows were handed to the system but not forced to the "
                    "disk, so a hard reset can lose the last rows.\n", strerror(L->sync_errno));
        if (L->nrun) {
            fprintf(f, "Test runs:   %d (the \"run\" column)\n", L->nrun);
            for (r = 0; r < L->nrun; r++) {
                slog_time(L->run_t0[r], t0, sizeof t0);
                slog_hms(L->run_t1[r] - L->run_t0[r], d, sizeof d);
                fprintf(f, "             %d. %s: from %s, %s, %ld row%s\n", r + 1, L->run_name[r], t0, d, L->run_rows[r], L->run_rows[r] == 1 ? "" : "s");
            }
        } else fprintf(f, "Test runs:   none (no SRS test ran while it logged)\n");
        if (L->drop_runs)
            fprintf(f, "             %d more test run%s not listed here (at most %d); the \"run\" column still names %s.\n",
                    L->drop_runs, L->drop_runs == 1 ? " is" : "s are", SLOG_MAXRUN, L->drop_runs == 1 ? "it" : "them");
        fprintf(f, "\nThe whole log:\n");
        sum_table(f, L, -1);
        for (r = 0; r < L->nrun; r++) {
            fprintf(f, "\nRun %d, %s:\n", r + 1, L->run_name[r]);
            sum_table(f, L, r);
        }
        if (f != sum_to && fclose(f) != 0) rc = -1;
        else if (f == sum_to) fflush(f);
    }
    free(L->col);
    L->col = NULL;
    return L->werr ? -1 : rc;
}
