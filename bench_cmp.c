/* bench_cmp.c - "vs last" and "vs best" for every benchmark result (SRS 4.3). See bench_cmp.h.
 *
 * Contract for Task 20 (the engines and the Benchmark History report item call this; full table in
 * changes/4.3/D-19-compare.md, "### Contract for Task 20 (row names, call order)"):
 *  - Call order per run: busy_end() -> bcmp_save_at(test, raw params, rows, n, -1, stamp) -> render each row with
 *    bcmp_compare_at(..., stamp) + bcmp_cells() -> bench_history_add(). The save must come BEFORE bench_history_add: the
 *    legacy fallback only reads bench-history.tsv lines dated strictly before the first line of bench-rows.tsv, so a run's
 *    own history line never counts. Pass the same raw params string to the save and the compare (both apply
 *    bcmp_options_key).
 *  - The run itself is excluded from the file alone (no state in the process): the lines that carry the run's own time
 *    stamp (bcmp_save_at gives it back; the Benchmark History item reads it from the file), wherever they are in the
 *    file - another SRS process may have appended the same test after them. A caller without a stamp (bcmp_compare) gets
 *    the older rule: the newest group (lines sharing the newest one's time stamp) is dropped when it holds this row with
 *    this value (relative 1e-9). So a fresh process (JSON) computes the same thing as the engine that just saved.
 *  - "worse" is not a field: a comparison is worse when pct * row.dir < 0 (dir 0: never worse, cells not coloured; no
 *    best either). Percent = (this - that) / that * 100. A row whose value is 0 / not finite (not measured) is never
 *    saved, and bcmp_compare returns 0 for it (no comparison, cells "-").
 *  - Busy: a run is busy when busy_last() (called in bcmp_save, so after busy_end) returns a result with warn != 0; a run
 *    with a busy window of its own (the Efficiency check) gives its own mark (bcmp_save_busy / bcmp_save_at). A busy
 *    run is never "best"; when it is the "last" run, last_busy is set (mark it).
 *  - legacy = 1: the comparison is with old bench-history.tsv lines (from before 4.3). They match on the test, the row,
 *    the options key of their settings column and the flavour of their build column (each when the line has it), so the
 *    options bcmp_save gets must be the same params string the engine gives bench_history_add.
 *  - A run whose options hold a ccd= token (a whole token) is compared only with new-format lines of the same options:
 *    legacy lines are never candidates for it (CCD runs are new in 4.3).
 *  - Row names: one fixed name and unit per row of each test (the table in D-19-compare.md); legacy rows use the same names
 *    and units, so they only line up when the engines save rows exactly like that.
 *
 * Contract for Task 36 (run conditions, Task 35; also in changes/4.3/D-35-conditions.md, "### Contract for Task 36"):
 *  - bcmp_save writes the cond column from rc_last(), so the engine's rc_capture(blockdev) (in busy_begin, at the run's
 *    start) must come BEFORE bcmp_save. Without a copy (none captured, or older than 6 h) it is rc_read(NULL) at the time
 *    of the save (no I/O scheduler); "-" when nothing can be read.
 *  - cond_note: "conditions differed: " + rc_diff(then = the compared run, now = this run), or "". The compared run is the
 *    one settings_note is about (the last, else the best). This run's cond is the one saved with it (the newest group the
 *    self-exclusion drops, even when that is "-"); only when the run is not in the file, rc_last(), else rc_read(NULL).
 *    No note when either side is "-" or does not decode, nor for a legacy (bench-history.tsv) comparison. Show it like
 *    settings_note: one line under the comparison, when not "". Conditions never change which runs match.
 *
 * Files: $HOME/.cache/srs/bench-rows.tsv (the folder of bench.c's cache_dir and bench-history.tsv; /tmp/.cache/srs when
 * HOME is unset). Header "time\ttest\toptions\tflavour\tboot_id\tbusy\trow\tvalue\tdir\tcond" (the columns: bench_cmp.h);
 * a file made before Task 35 keeps its 9-column header, and its 9-column lines read as cond "-"; one line per row of a
 * run; "-" for an empty field; append-only (a run's lines in one write), never trimmed or rewritten; "newest" = file order. Values are written with
 * the shortest of %.15g / %.17g that reads back to the same double, always with a '.' (C numeric locale, whatever the
 * GUI's locale is).
 *
 * Link rule (Makefile, above T43LIB): nothing here calls bench.c, so_* or plat_*; only busy_last(), runcond.c's rc_last /
 * rc_read / rc_encode / rc_decode / rc_diff (in T43LIB) and, as hook defaults, bc_boot_id / bc_snap_for_boot /
 * bc_setting_changes.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bench_cmp.h"
#include "busy.h"
#include "runcond.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define ROWS_HEADER "time\ttest\toptions\tflavour\tboot_id\tbusy\trow\tvalue\tdir\tcond\n"
#define ROWS_FIELDS 10        /* a line has ROWS_FIELDS, or ROWS_FIELDS - 1 (before Task 35: no cond) */
#define COND_MAX 320          /* rc_encode's buffer; a cond this long or longer is read as "-" (never cut) */
#define COND_PRE "conditions differed: "
#define SAME_VALUE_REL 1e-9
#define NOISE_LAST_N 20
#define MAD_TO_SIGMA 1.4826
#define NOISE_SIGMAS 3.0      /* the band is this many sigma of the row's own history ... */
#define NOISE_FLOOR_PCT 1.0   /* ... and never narrower than this */

/* ------------------------------------------------------------------ hooks */
static bcmp_hooks g_hooks;   /* a NULL member = the Boot Check default */

void bcmp_set_hooks(const bcmp_hooks *h)
{
    if (h) g_hooks = *h;
    else memset(&g_hooks, 0, sizeof g_hooks);
}

static int hk_boot_id(char id[33]) { return g_hooks.boot_id ? g_hooks.boot_id(id) : bc_boot_id(id); }
static int hk_snap(const char *id, bc_snap *s) { return g_hooks.snap_for_boot ? g_hooks.snap_for_boot(id, s) : bc_snap_for_boot(id, s); }
static int hk_changes(const bc_snap *a, const bc_snap *b, char *out, size_t n)
{
    return g_hooks.setting_changes ? g_hooks.setting_changes(a, b, out, n) : bc_setting_changes(a, b, out, n);
}

/* ------------------------------------------------------------------ small helpers */
/* numbers in the files are always read and written in the C numeric locale (the GUI runs in the user's locale) */
typedef struct { locale_t c, old; } numloc;
static void num_c(numloc *n)
{
    n->c = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    n->old = n->c ? uselocale(n->c) : (locale_t)0;
}
static void num_back(numloc *n)
{
    if (!n->c) return;
    uselocale(n->old);
    freelocale(n->c);
}

/* the folder of bench.c's cache_dir(), which must stay the same: $HOME/.cache/srs, /tmp/.cache/srs when HOME is unset */
static void srs_dir(char *d, size_t n, int make)
{
    const char *h = getenv("HOME");
    snprintf(d, n, "%s/.cache", h ? h : "/tmp");
    if (make) mkdir(d, 0755);
    snprintf(d, n, "%s/.cache/srs", h ? h : "/tmp");
    if (make) mkdir(d, 0755);
}

/* one field as written: tabs and newlines become spaces, an empty field is "-" */
static void field(char *out, size_t n, const char *s)
{
    size_t i = 0;
    if (!n) return;
    for (; s && *s && i + 1 < n; s++) out[i++] = (*s == '\t' || *s == '\n' || *s == '\r') ? ' ' : *s;
    out[i] = 0;
    if (!i) snprintf(out, n, "-");
}

/* a whole positive finite number, nothing after it; the caller has the C numeric locale */
static int num_ok(const char *s, double *v)
{
    char *end;
    double x;
    if (!s || !*s) return 0;
    x = strtod(s, &end);
    if (end == s || *end || !isfinite(x) || x <= 0) return 0;
    *v = x;
    return 1;
}

static void fmt_value(char *b, size_t n, double v)
{
    snprintf(b, n, "%.15g", v);
    if (strtod(b, NULL) != v) snprintf(b, n, "%.17g", v);
}

/* splits a line (newline stripped) on tabs in place; the number of fields (at most max; more = max + 1) */
static int split_tabs(char *s, char **f, int max)
{
    int n = 0;
    char *nl = strpbrk(s, "\r\n");
    if (nl) *nl = 0;
    for (;;) {
        char *t = strchr(s, '\t');
        if (n == max) return max + 1;
        f[n++] = s;
        if (!t) return n;
        *t = 0;
        s = t + 1;
    }
}

/* ------------------------------------------------------------------ flavour, options key */
/* the ISA part of bench.c's bench_build_tag(), as a short token: keep this #if chain in step with that one */
const char *bcmp_flavour(void)
{
#if defined(__AVX512F__)
#define BCMP_ISA "x86-64-v4"
#elif defined(__AVX2__)
#define BCMP_ISA "x86-64-v3"
#elif defined(__SSE4_2__)
#define BCMP_ISA "x86-64-v2"
#elif defined(__x86_64__)
#define BCMP_ISA "x86-64"
#elif defined(__i386__)
#define BCMP_ISA "i686"
#elif defined(__aarch64__)
#define BCMP_ISA "aarch64"
#else
#define BCMP_ISA "generic"
#endif
#if defined(__OPTIMIZE__)
    return BCMP_ISA;
#else
    return BCMP_ISA "-O0";
#endif
}

/* the params minus what changes from run to run on its own: full= and max= (the storage SLC test's fill level and size
   limit); everything else (ccd= too) is kept. Words are separated by single spaces. A ',' with a digit on both sides is
   read as '.': the engines format params in the process locale, and srs-gui runs in the user's (gtk_init calls
   setlocale), so a GUI run writes "seconds=10,0" where the command line writes "seconds=10.0". */
void bcmp_options_key(const char *test, const char *params, char *out, size_t n)
{
    size_t len = 0;
    const char *p = params;
    (void)test;
    if (!out || !n) return;
    out[0] = 0;
    while (p && *p) {
        const char *w;
        size_t wl, i;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        w = p;
        while (*p && !isspace((unsigned char)*p)) p++;
        wl = (size_t)(p - w);
        if ((wl >= 5 && !strncmp(w, "full=", 5)) || (wl >= 4 && !strncmp(w, "max=", 4))) continue;
        if (len && len + 1 < n) out[len++] = ' ';
        for (i = 0; i < wl && len + 1 < n; i++) {
            int dec = w[i] == ',' && i > 0 && i + 1 < wl && isdigit((unsigned char)w[i - 1]) && isdigit((unsigned char)w[i + 1]);
            out[len++] = dec ? '.' : w[i];
        }
        out[len] = 0;
    }
}

/* 1 when the options hold a ccd= token (at the start or after a space; "xccd=1" is not one) */
static int has_ccd_token(const char *opts)
{
    const char *p = opts;
    while (p && (p = strstr(p, "ccd="))) {
        if (p == opts || p[-1] == ' ') return 1;
        p += 4;
    }
    return 0;
}

/* ------------------------------------------------------------------ saving */
/* one run's lines, built whole in memory and appended with ONE write(2) on an O_APPEND descriptor: two SRS processes (the
   window and a terminal: bench.lock only asks) may end a run at the same moment, and an append of one write is not mixed
   with another's on a local file system, so no line is torn and none is lost. (Line by line through stdio, a run over
   the 4 KB buffer went out in pieces.) The header goes into the same write when the file is empty; two processes that
   both find it empty write two headers, and every reader skips header lines. busy_in < 0 = busy_last's mark.
   at (24 bytes, may be NULL): the lines' time stamp, "" when nothing was written */
static void save_rows(const char *test, const char *options, const bcmp_row *rows, int n, int busy_in, char *at)
{
    char dir[1024], path[1100], stamp[40], *key, ft[128], *fo, fb[40], fr[64], val[40], id[33], tok[COND_MAX], fc[COND_MAX];
    char *buf = NULL;
    size_t ol, len = 0, off = 0;
    struct timespec ts;
    struct tm tm;
    struct stat sb;
    busy_result br;
    rc_info rc;
    numloc nl;
    FILE *m;
    int i, busy, fd, wrote = 0;
    if (at) at[0] = 0;
    if (!test || !rows || n <= 0) return;
    /* the options key whole, however long (gpucompare's params run up to 4 KB): never cut, so two keys that differ late
       never become one; the key and its field are never longer than the options (or "-") */
    ol = (options ? strlen(options) : 0) + 2;
    key = malloc(ol);
    fo = malloc(ol);
    if (!key || !fo) { free(key); free(fo); return; }
    srs_dir(dir, sizeof dir, 1);
    snprintf(path, sizeof path, "%s/bench-rows.tsv", dir);
    if ((fd = open(path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0666)) < 0) { free(key); free(fo); return; }
    if (!(m = open_memstream(&buf, &len))) { close(fd); free(key); free(fo); return; }
    if (fstat(fd, &sb) == 0 && sb.st_size == 0) fputs(ROWS_HEADER, m);
    clock_gettime(CLOCK_REALTIME, &ts);
    localtime_r(&ts.tv_sec, &tm);
    strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &tm);
    snprintf(stamp + strlen(stamp), sizeof stamp - strlen(stamp), ".%03d", (int)(ts.tv_nsec / 1000000));
    if (busy_in < 0) {
        memset(&br, 0, sizeof br);
        busy = busy_last(&br) && br.warn != 0;
    } else busy = busy_in != 0;
    if (hk_boot_id(id) != 0) id[0] = 0;
    id[32] = 0;
    field(fb, sizeof fb, id);
    field(ft, sizeof ft, test);
    bcmp_options_key(test, options, key, ol);
    field(fo, ol, key);
    /* the run conditions: the copy taken at the run's start, else what is set now; "-" when nothing is known */
    if (!rc_last(&rc)) rc_read(&rc, NULL);
    rc_encode(&rc, tok, sizeof tok);
    field(fc, sizeof fc, tok);
    num_c(&nl);
    for (i = 0; i < n; i++) {
        const bcmp_row *r = &rows[i];
        if (!isfinite(r->v) || r->v <= 0) continue;   /* not a result: never written */
        field(fr, sizeof fr, r->row);
        fmt_value(val, sizeof val, r->v);
        fprintf(m, "%s\t%s\t%s\t%s\t%s\t%d\t%s\t%s\t%d\t%s\n", stamp, ft, fo, bcmp_flavour(), fb, busy, fr, val,
                r->dir > 0 ? 1 : r->dir < 0 ? -1 : 0, fc);
        wrote++;
    }
    num_back(&nl);
    if (fclose(m) != 0 || !buf) wrote = 0;   /* out of memory: nothing is written rather than a part */
    /* (a header alone is not written: a run with no result row leaves no file behind) */
    while (wrote && off < len) {
        ssize_t w = write(fd, buf + off, len - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { wrote = 0; break; }   /* a full disk: what is there stays (a cut last line is skipped by the readers) */
        off += (size_t)w;
    }
    close(fd);
    if (at && wrote) snprintf(at, 24, "%s", stamp);
    free(buf);
    free(key);
    free(fo);
}

void bcmp_save(const char *test, const char *options, const bcmp_row *rows, int n) { save_rows(test, options, rows, n, -1, NULL); }
void bcmp_save_busy(const char *test, const char *options, const bcmp_row *rows, int n, int busy) { save_rows(test, options, rows, n, busy, NULL); }
void bcmp_save_at(const char *test, const char *options, const bcmp_row *rows, int n, int busy, char time[24]) { save_rows(test, options, rows, n, busy, time); }

/* ------------------------------------------------------------------ comparing */
typedef struct { char time[24]; double v; int busy; char boot[33], cond[COND_MAX]; } cand;   /* cond "-" = not known */
typedef struct { cand *c; int n, cap; } cands;

static int cands_add(cands *a, const char *time, double v, int busy, const char *boot, const char *cond)
{
    cand *x;
    if (a->n == a->cap) {
        int cap = a->cap ? a->cap * 2 : 32;
        cand *p = realloc(a->c, (size_t)cap * sizeof *p);
        if (!p) return -1;
        a->c = p;
        a->cap = cap;
    }
    x = &a->c[a->n++];
    snprintf(x->time, sizeof x->time, "%s", time);
    x->v = v;
    x->busy = busy;
    snprintf(x->boot, sizeof x->boot, "%s", boot);
    /* a token that does not fit whole is not known: a cut one could still decode, with wrong values */
    snprintf(x->cond, sizeof x->cond, "%s", cond && cond[0] && strlen(cond) < sizeof x->cond ? cond : "-");
    return 0;
}

static int same_value(double a, double b) { return fabs(a - b) <= SAME_VALUE_REL * fabs(b); }

/* reads bench-rows.tsv: the lines of this test / options key / flavour / row, in file order; *first = the time stamp of the
   first data line ("" when there is none). A line has 10 fields, or 9 (before Task 35: cond "-"); any other line, and one
   with a bad value, dir or busy field, is malformed and skipped. The cond is never checked here: one that does not decode
   only means no conditions note. */
static void read_rows(const char *path, const char *test, const char *opts, const char *row, cands *out, char *first, size_t fn)
{
    FILE *f = fopen(path, "r");
    char *line = NULL, *fl[ROWS_FIELDS + 1];
    size_t cap = 0;
    const char *flav = bcmp_flavour();
    first[0] = 0;
    if (!f) return;
    while (getline(&line, &cap, f) >= 0) {
        double v;
        int nf;
        if (!strncmp(line, "time\t", 5)) continue;   /* the header */
        if (!first[0] && strlen(line) >= 19) snprintf(first, fn, "%.19s", line);
        nf = split_tabs(line, fl, ROWS_FIELDS);
        if (nf != ROWS_FIELDS && nf != ROWS_FIELDS - 1) continue;
        if (!num_ok(fl[7], &v)) continue;
        if (strcmp(fl[8], "1") && strcmp(fl[8], "0") && strcmp(fl[8], "-1")) continue;
        if (strcmp(fl[5], "0") && strcmp(fl[5], "1")) continue;
        if (strcmp(fl[1], test) || strcmp(fl[2], opts) || strcmp(fl[3], flav) || strcmp(fl[6], row)) continue;
        if (cands_add(out, fl[0], v, fl[5][0] == '1', fl[4], nf == ROWS_FIELDS ? fl[9] : "-")) break;
    }
    free(line);
    fclose(f);
}

/* the flavour token of a bench-history.tsv build column (bench.c's bench_build_tag text, e.g. "clang 22.1, x86-64-v4
   (AVX-512), optimised"); 0 = not one of its texts. Keep in step with bench_build_tag and bcmp_flavour. */
static int build_flavour(const char *build, char *out, size_t n)
{
    static const char *const isa[][2] = {
        { "x86-64-v4 (AVX-512)", "x86-64-v4" }, { "x86-64-v3 (AVX2)", "x86-64-v3" }, { "x86-64-v2 (SSE4.2)", "x86-64-v2" },
        { "x86-64 baseline", "x86-64" }, { "i686", "i686" }, { "aarch64", "aarch64" }, { "generic", "generic" } };
    size_t k;
    for (k = 0; k < sizeof isa / sizeof isa[0]; k++)
        if (strstr(build, isa[k][0])) {
            snprintf(out, n, "%s%s", isa[k][1], strstr(build, "not optimised") ? "-O0" : "");
            return 1;
        }
    return 0;
}

/* reads bench-history.tsv: the old lines of this test dated before `before` ("" = all) that hold this row, with the same
   options key (when the line has a settings column) and flavour (when its build column is one of bench_build_tag's) */
static void read_legacy(const char *path, const char *test, const char *opts, const char *row, const char *before, cands *out)
{
    FILE *f = fopen(path, "r");
    char *line = NULL, *fl[6], *key = NULL, *fk = NULL, flav[32];
    size_t kcap = 0;
    size_t cap = 0;
    bcmp_row rows[64];
    if (!f) return;
    while (getline(&line, &cap, f) >= 0) {
        int nf, nr, i;
        if (strlen(line) < 19 || (before[0] && strncmp(line, before, 19) >= 0)) continue;
        nf = split_tabs(line, fl, 5);
        if (nf < 4 || nf > 5 || strcmp(fl[1], test)) continue;   /* the header's test column is "test" */
        if (fl[2][0] && strcmp(fl[2], "-")) {
            size_t need = strlen(fl[2]) + 2;   /* the key whole, as bcmp_save writes it */
            if (need > kcap) {
                char *k2 = realloc(key, need), *f2;
                if (!k2) break;
                key = k2;
                if (!(f2 = realloc(fk, need))) break;
                fk = f2;
                kcap = need;
            }
            bcmp_options_key(test, fl[2], key, kcap);
            field(fk, kcap, key);
            if (strcmp(fk, opts)) continue;
        }
        if (nf == 5 && build_flavour(fl[4], flav, sizeof flav) && strcmp(flav, bcmp_flavour())) continue;
        nr = bcmp_legacy_rows(test, fl[3], rows, (int)(sizeof rows / sizeof rows[0]));
        for (i = 0; i < nr; i++)
            if (!strcmp(rows[i].row, row)) { cands_add(out, fl[0], rows[i].v, 0, "-", "-"); break; }
    }
    free(line);
    free(key);
    free(fk);
    fclose(f);
}

static int cmp_dbl(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static double median(double *v, int n)
{
    qsort(v, (size_t)n, sizeof *v, cmp_dbl);
    return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
}

/* the "normal variation" band, in %: 3 sigma of the row's own history, at least 1 %; the default (3 %) below 5 values.
   sigma = MAD of the last <= 20 non-busy values x 1.4826 / median. Three, not one: the cells compare two runs, and the
   difference of two ordinary runs spreads about 1.41 sigma, the distance to the best of many about 1.5 to 2 sigma - with a
   band of one sigma about half of all unchanged runs were shown as a real change. The floor: when half or more of the
   values are the same (whole-number rows) the MAD is 0, and a band of 0 % would colour any change at all */
static double noise_of(const cands *a, const unsigned char *skip)
{
    double v[NOISE_LAST_N], d[NOISE_LAST_N], med, mad;
    int i, n = 0;
    for (i = a->n - 1; i >= 0 && n < NOISE_LAST_N; i--)
        if (!skip[i] && !a->c[i].busy) v[n++] = a->c[i].v;
    if (n < BCMP_NOISE_MIN_RUNS) return BCMP_NOISE_DEFAULT_PCT;
    med = median(v, n);
    for (i = 0; i < n; i++) d[i] = fabs(v[i] - med);
    mad = median(d, n);
    if (!(med > 0)) return BCMP_NOISE_DEFAULT_PCT;
    mad = NOISE_SIGMAS * mad * MAD_TO_SIGMA / med * 100;
    return mad > NOISE_FLOOR_PCT ? mad : NOISE_FLOOR_PCT;
}

static void settings_note(const char *boot, bcmp_cmp *c)
{
    bc_snap *then, *now;
    char id[33], buf[256];
    if (!boot[0] || !strcmp(boot, "-")) return;
    then = calloc(1, sizeof *then);
    now = calloc(1, sizeof *now);
    if (hk_boot_id(id) != 0) id[0] = 0;
    id[32] = 0;
    if (then && now && id[0] && hk_snap(boot, then) == 0 && hk_snap(id, now) == 0) {
        buf[0] = 0;
        if (hk_changes(then, now, buf, sizeof buf) > 0 && buf[0]) {
            static const char pre[] = "settings changed since that run: ";
            size_t room = sizeof c->settings_note - sizeof pre;   /* for the names, the terminator already counted */
            if (strlen(buf) > room) {   /* too many names: cut at a ", " and say there are more */
                char *cut;
                buf[room - 5] = 0;
                if ((cut = strrchr(buf, ','))) *cut = 0;
                strcat(buf, ", ...");
            }
            memcpy(c->settings_note, pre, sizeof pre - 1);
            memcpy(c->settings_note + sizeof pre - 1, buf, strlen(buf) + 1);
        }
    }
    free(then);
    free(now);
}

/* "conditions differed: ..." when the compared run's cond and this run's both decode and differ. self: this run's cond from
   the file (its saved line), NULL when the run is not in the file (then the process's copy, else what is set now). Only
   asked when the compared run's cond decodes, so rows of old runs never read /sys. */
static void cond_note(const char *then_tok, const char *self, bcmp_cmp *c)
{
    rc_info then, now;
    char tok[COND_MAX];
    size_t pre = sizeof COND_PRE - 1;
    if (rc_decode(then_tok, &then) != 0) return;
    if (!self) {
        if (!rc_last(&now)) rc_read(&now, NULL);
        rc_encode(&now, tok, sizeof tok);   /* the same token a save would write: both sides alike (MHz, cleaned values) */
        self = tok;
    }
    if (rc_decode(self, &now) != 0) return;
    /* rc_diff adds whole parts only (never cuts inside the arrow) and stops at the first that does not fit, but returns
       the full count. Its parts are joined by "; " and no value holds a ';' (both sides came through rc_decode, which
       splits on it), so counting "; " counts the parts written. When some were left out: whole parts into 5 bytes less,
       then "; ..." (like settings_note's ", ..."); the note still fits cond_note */
    {
        size_t room = sizeof c->cond_note - pre;
        char *body = c->cond_note + pre;
        int k = rc_diff(&then, &now, body, room), parts = 1;
        const char *q = body;
        if (k <= 0 || !body[0]) { c->cond_note[0] = 0; return; }
        while ((q = strstr(q, "; "))) { parts++; q += 2; }
        if (parts < k) {
            rc_diff(&then, &now, body, room - 5);
            snprintf(body + strlen(body), room - strlen(body), "%s", body[0] ? "; ..." : "...");
        }
        memcpy(c->cond_note, COND_PRE, pre);
    }
}

int bcmp_compare(const char *test, const char *options, const bcmp_row *row, bcmp_cmp *c)
{
    return bcmp_compare_run(test, options, row, 1, c);
}

/* which lines are the run itself: at = the time stamp of its own lines (bcmp_save_at's): exactly those; else saved 1 = the
   newest group when it holds this row with this value (a caller without a stamp), saved 0 = none (not in the file) */
static int compare_core(const char *test, const char *options, const bcmp_row *row, int saved, const char *at, bcmp_cmp *c);

int bcmp_compare_run(const char *test, const char *options, const bcmp_row *row, int saved, bcmp_cmp *c)
{
    return compare_core(test, options, row, saved, NULL, c);
}

int bcmp_compare_at(const char *test, const char *options, const bcmp_row *row, const char *time, bcmp_cmp *c)
{
    return compare_core(test, options, row, 0, time && time[0] ? time : NULL, c);
}

static int compare_core(const char *test, const char *options, const bcmp_row *row, int saved, const char *at, bcmp_cmp *c)
{
    char dir[1024], path[1100], *key = NULL, ft[128], *fo = NULL, fr[64], first[24];
    size_t ol;
    cands a = { NULL, 0, 0 };
    unsigned char *skip = NULL;
    numloc nl;
    int i, il = -1, ib = -1, self = 0;
    char self_cond[COND_MAX];
    if (c) {
        memset(c, 0, sizeof *c);
        c->noise_pct = BCMP_NOISE_DEFAULT_PCT;
    }
    if (!test || !row || !c) return -1;
    if (!isfinite(row->v) || row->v <= 0) return 0;   /* a row that was not measured: nothing to compare */
    ol = (options ? strlen(options) : 0) + 2;          /* the options key whole, as bcmp_save writes it */
    key = malloc(ol);
    fo = malloc(ol);
    if (!key || !fo) { free(key); free(fo); return 0; }
    field(ft, sizeof ft, test);
    bcmp_options_key(test, options, key, ol);
    field(fo, ol, key);
    field(fr, sizeof fr, row->row);
    srs_dir(dir, sizeof dir, 0);
    snprintf(path, sizeof path, "%s/bench-rows.tsv", dir);
    num_c(&nl);
    read_rows(path, ft, fo, fr, &a, first, sizeof first);
    if (a.n && (saved || at)) {
        /* the run itself: the lines with its own time stamp, wherever they are (another process may have appended the
           same test after them); without a stamp the newest group, when it holds this row with this value (a run that
           was not saved is not in the file: nothing is dropped, so a last run of exactly the same value stays its last) */
        const char *newest = at ? at : a.c[a.n - 1].time;
        skip = calloc((size_t)a.n, 1);
        if (!skip) goto out;
        for (i = 0; i < a.n; i++)
            if (!strcmp(a.c[i].time, newest) && (at || same_value(a.c[i].v, row->v))) {
                if (!self) snprintf(self_cond, sizeof self_cond, "%s", a.c[i].cond);   /* this run's own conditions */
                self = 1;
            }
        if (self) for (i = 0; i < a.n; i++) if (!strcmp(a.c[i].time, newest)) skip[i] = 1;
        for (i = 0; i < a.n; i++) if (!skip[i]) break;
        if (i == a.n) { a.n = 0; free(skip); skip = NULL; }   /* only the run itself: as if there were none */
    }
    if (a.n && !skip && !(skip = calloc((size_t)a.n, 1))) goto out;   /* not saved: nothing skipped */
    if (a.n) {
        c->noise_pct = noise_of(&a, skip);
    } else {
        /* no new-format line: the old Benchmark History lines of the test, dated before the first rows line */
        snprintf(path, sizeof path, "%s/bench-history.tsv", dir);
        /* a run on one CCD (ccd= in the options) is new in 4.3: no old line is ever a candidate, not even one with
           no settings column (it would match on test + row only) */
        if (!has_ccd_token(key)) read_legacy(path, ft, fo, fr, first, &a);
        if (a.n) {
            c->legacy = 1;
            skip = calloc((size_t)a.n, 1);
            if (!skip) goto out;
        }
    }
    for (i = a.n - 1; i >= 0; i--) if (!skip[i]) { il = i; break; }
    if (row->dir)
        for (i = 0; i < a.n; i++) {
            if (skip[i] || a.c[i].busy) continue;
            if (ib < 0 || (row->dir > 0 ? a.c[i].v > a.c[ib].v : a.c[i].v < a.c[ib].v)) ib = i;
        }
    if (il >= 0) {
        c->have_last = 1;
        c->last_busy = a.c[il].busy;
        c->vs_last_pct = (row->v - a.c[il].v) / a.c[il].v * 100;
        c->in_noise_last = fabs(c->vs_last_pct) <= c->noise_pct;
    }
    if (ib >= 0) {
        c->have_best = 1;
        c->vs_best_pct = (row->v - a.c[ib].v) / a.c[ib].v * 100;
        c->in_noise_best = fabs(c->vs_best_pct) <= c->noise_pct;
    }
    if (il >= 0 || ib >= 0) {
        const cand *that = &a.c[il >= 0 ? il : ib];
        settings_note(that->boot, c);
        if (!c->legacy) cond_note(that->cond, self ? self_cond : NULL, c);   /* old lines have no conditions */
    }
out:
    num_back(&nl);
    free(skip);
    free(a.c);
    free(key);
    free(fo);
    return c->have_last || c->have_best;
}

static void cell(int have, double pct, char *out, size_t n)
{
    if (!out || !n) return;
    if (!have || !isfinite(pct)) snprintf(out, n, "-");
    else if (fabs(pct) < 0.05) snprintf(out, n, "0.0 %%");   /* rounds to zero: no sign */
    else snprintf(out, n, "%+.1f %%", pct);
}

void bcmp_cells(const bcmp_cmp *c, char *last, size_t ln, char *best, size_t bn)
{
    cell(c && c->have_last, c ? c->vs_last_pct : 0, last, ln);
    cell(c && c->have_best, c ? c->vs_best_pct : 0, best, bn);
}

/* ------------------------------------------------------------------ old bench-history.tsv results */
/* a number as an old result wrote it: the GUI may have written a ',' decimal (its locale); "-" is never a value */
static int legacy_num(const char *s, size_t len, double *v)
{
    char b[40];
    size_t i;
    if (!len || len >= sizeof b) return 0;
    for (i = 0; i < len; i++) b[i] = s[i] == ',' ? '.' : s[i];
    b[len] = 0;
    return num_ok(b, v);
}

static int add_row(bcmp_row *rows, int n, int max, const char *name, const char *suffix, double v, int dir)
{
    if (n >= max) return n;
    snprintf(rows[n].row, sizeof rows[n].row, "%s%s", name, suffix);
    rows[n].v = v;
    rows[n].dir = dir;
    return n + 1;
}

/* "name a/b name a/b ...": the 1-thread and all-threads values of crypto and compute; names from the given list only */
static int legacy_pairs(const char *res, const char *const *names, int nn, bcmp_row *rows, int max)
{
    char b[1024], *save = NULL, *t, *prev = NULL;
    int n = 0, k;
    snprintf(b, sizeof b, "%s", res);
    for (t = strtok_r(b, " ", &save); t; prev = t, t = strtok_r(NULL, " ", &save)) {
        char *sl = strchr(t, '/');
        double v;
        if (!prev || !sl) continue;
        for (k = 0; k < nn; k++) if (!strcmp(prev, names[k])) break;
        if (k == nn) continue;
        if (legacy_num(t, (size_t)(sl - t), &v)) n = add_row(rows, n, max, names[k], " 1 thread", v, BCMP_HIGHER_BETTER);
        if (legacy_num(sl + 1, strlen(sl + 1), &v)) n = add_row(rows, n, max, names[k], " all threads", v, BCMP_HIGHER_BETTER);
    }
    return n;
}

/* "mem R W C 12.3ns | L1 R W C 1.2ns | L2 ... | L3 ...": the four latency rows (ns; 0 = not run) and nothing else. The
   read / write / copy numbers of a line from before 4.3 are in the run's own unit - MB/s, or MiB/s for a run with --mib -
   and the line has no unit column, while 4.3 saves its rows in MB/s always: read as MB/s, a --mib line came out 4.86 % too
   low and the first 4.3 run showed "+4.9 %" on every such row. The unit cannot be known, so those rows are not used */
static int legacy_cachemem(const char *res, bcmp_row *rows, int max)
{
    static const char *const lv[] = { "mem", "L1", "L2", "L3" }, *const te[] = { " read", " write", " copy", " latency" };   /* the line's order */
    char b[1024], *save = NULL, *seg;
    int n = 0;
    snprintf(b, sizeof b, "%s", res);
    for (seg = strtok_r(b, "|", &save); seg; seg = strtok_r(NULL, "|", &save)) {
        char *s2 = NULL, *t = strtok_r(seg, " ", &s2);
        int l, k;
        if (!t) continue;
        for (l = 0; l < 4; l++) if (!strcmp(t, lv[l])) break;
        if (l == 4) continue;
        for (k = 0; k < 4 && (t = strtok_r(NULL, " ", &s2)); k++) {
            size_t len = strlen(t);
            double v;
            if (k != 3) continue;   /* read, write, copy: unit not known */
            if (len < 3 || strcmp(t + len - 2, "ns")) continue;
            if (legacy_num(t, len - 2, &v)) n = add_row(rows, n, max, lv[l], te[k], v, BCMP_LOWER_BETTER);
        }
    }
    return n;
}

/* "N DMIPS, M MWIPS; lowest CPU-a ..., highest CPU-b ...": the totals only (the lowest / highest CPU change per run) */
static int legacy_cpu(const char *res, bcmp_row *rows, int max)
{
    char b[512], *save = NULL, *part, *semi;
    int n = 0;
    if (!strncmp(res, "(partial)", 9)) return 0;   /* a Stopped CPU Benchmark run */
    snprintf(b, sizeof b, "%s", res);
    if ((semi = strchr(b, ';'))) *semi = 0;
    for (part = strtok_r(b, ",", &save); part; part = strtok_r(NULL, ",", &save)) {
        char num[40], unit[16];
        double v;
        if (sscanf(part, " %39s %15s", num, unit) != 2) continue;
        if (strcmp(unit, "DMIPS") && strcmp(unit, "MWIPS")) continue;
        if (legacy_num(num, strlen(num), &v)) n = add_row(rows, n, max, "total ", unit, v, BCMP_HIGHER_BETTER);
    }
    return n;
}

/* ns per unit, 0 = not a time unit */
static double unit_ns(const char *u)
{
    if (!strcmp(u, "ns")) return 1;
    if (!strcmp(u, "\xc2\xb5s") || !strcmp(u, "us")) return 1e3;
    if (!strcmp(u, "ms")) return 1e6;
    if (!strcmp(u, "s")) return 1e9;
    return 0;
}

/* "getpid 45 ns, switch same-CPU 1.20 µs, ..., 1ms tick late 12 µs (99%), 2M fault 35 µs (12/12 huge), ...": the
   engine's row keys, in ns */
static int legacy_os(const char *res, bcmp_row *rows, int max)
{
    static const char *const map[][2] = {
        { "getpid", "getpid" }, { "switch same-CPU", "sw-thr-same" }, { "2-core", "sw-thr-diff" }, { "thread", "thread" },
        { "fork", "fork" }, { "spawn", "spawn" }, { "futex wake", "futex-diff" }, { "1ms tick late", "tick1ms p99" },
        { "4K fault", "fault4k" }, { "2M fault", "fault2m" }, { "file create", "create" } };
    char b[1024], *p, *next;
    int n = 0;
    snprintf(b, sizeof b, "%s", res);
    for (p = b; p; p = next) {
        char *sp1, *sp2, *paren;
        double v, f;
        size_t k;
        if ((next = strstr(p, ", "))) { *next = 0; next += 2; }
        if ((paren = strstr(p, " ("))) *paren = 0;   /* " (99%)", " (12/12 huge)" */
        if (!(sp2 = strrchr(p, ' '))) continue;      /* before the unit */
        *sp2 = 0;
        if (!(sp1 = strrchr(p, ' '))) continue;      /* before the number */
        *sp1 = 0;
        if (!(f = unit_ns(sp2 + 1)) || !legacy_num(sp1 + 1, strlen(sp1 + 1), &v)) continue;
        for (k = 0; k < sizeof map / sizeof map[0]; k++)
            if (!strcmp(p, map[k][0])) { n = add_row(rows, n, max, map[k][1], "", v * f, BCMP_LOWER_BETTER); break; }
    }
    return n;
}

int bcmp_legacy_rows(const char *test, const char *result, bcmp_row *rows, int max)
{
    /* the CLI words of each engine; keep in step with bench_crypto.c's result line and bench_compute.c's cp_test_id
       (not linked here: the link rule above) */
    static const char *const crypto[] = { "aes-hw", "aes-c", "sha-hw", "sha-c" };
    static const char *const compute[] = { "sgemm", "dgemm", "fma-sp", "fma-dp", "fft-sp", "fft-dp", "nbody", "mandelbrot", "raytrace" };
    static const char *const modes[] = { "ac", "as", "dd", "dw", "ec", "ep", "lc", "lp", "pc", "pp" };   /* bench.c mode_ids */
    numloc nl;
    int n = 0;
    size_t k;
    if (!test || !result || !rows || max <= 0) return 0;
    /* not a whole result; "NOT-VALID" (Cache & Memory's " RAM-NOT-VALID", 4.3) is no measurement either */
    if (strstr(result, "STOPPED") || strstr(result, "SELFTEST-FAILED") || strstr(result, "NOT-VALID")) return 0;
    num_c(&nl);
    if (!strcmp(test, "crypto")) n = legacy_pairs(result, crypto, 4, rows, max);
    else if (!strcmp(test, "compute")) n = legacy_pairs(result, compute, 9, rows, max);
    else if (!strcmp(test, "cachemem")) n = legacy_cachemem(result, rows, max);
    else if (!strcmp(test, "os-latency")) n = legacy_os(result, rows, max);
    else if (!strcmp(test, "pi")) {
        char num[40], unit[8];
        double v;
        if (!strstr(result, "WRONG") && sscanf(result, "%39s %7s", num, unit) == 2 && !strcmp(unit, "s") &&
            legacy_num(num, strlen(num), &v))
            n = add_row(rows, 0, max, "time", "", v, BCMP_LOWER_BETTER);
    } else if (!strncmp(test, "benchmark-", 10)) {
        for (k = 0; k < sizeof modes / sizeof modes[0]; k++)
            if (!strcmp(test + 10, modes[k])) { n = legacy_cpu(result, rows, max); break; }
    }
    num_back(&nl);
    return n;
}
