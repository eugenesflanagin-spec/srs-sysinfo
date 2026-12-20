/* tests/bench_cmp_unit.c - SRS 4.3: unit tests of vs last / vs best (bench_cmp.h), Tasks 19, 32 and 35.
 * Build and run: make test-bench-cmp (from the repository root: the fixtures are read from tests/bench_cmp_fixtures/).
 *
 * Never touches the real ~/.cache/srs: the first thing main() does is make a scratch folder under $TMPDIR and point HOME
 * and XDG_CACHE_HOME at it; every case then gets its own fresh folder under that. Every case installs fake Boot Check
 * hooks (the defaults would read the real boot ID and the real Boot Check snapshots). The run conditions (runcond.h, Task
 * 35) are read from made-up trees only: main() sets SRS_TESTING=1 and SRS_TEST_SYSFS_ROOT to an empty folder under the
 * scratch folder (and leaves SRS_TEST_THP_DIR unset, so THP is not read), and every case starts with no rc_capture copy;
 * the cond cases point the root at their own made-up trees. Nothing reads this PC's /sys or /etc/tuned.
 *
 * Fixture rows files carry @FLAVOUR@ where the build flavour goes; it is replaced by bcmp_flavour() at run time, so the
 * fixtures match whatever build runs them. History fixtures carry @BUILD@ (bench_build_tag's text for this build),
 * @OTHERBUILD@ (another ISA) and @BUILD_FLIP@ (this ISA, the other optimisation) in the build column, for the same reason;
 * so the line below is about the rows files:
 * fixtures match whatever build runs them.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bench_cmp.h"
#include "busy.h"
#include "runcond.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern long long busy_test_age_ms;   /* busy.c: added to the clock busy_last compares with (tests only) */

#define FIX "tests/bench_cmp_fixtures/"
#define B1 "11111111111111111111111111111111"
#define B2 "22222222222222222222222222222222"
#define BNOW "33333333333333333333333333333333"

static int g_fail, g_checks;
static char g_root[512], g_home[700], g_srs[760], g_noroot[600];
static const char *g_case = "";

#define CHECK(cond) do { g_checks++; if (!(cond)) { g_fail++; \
    fprintf(stderr, "FAIL %s (%s:%d): %s\n", g_case, __FILE__, __LINE__, #cond); } } while (0)
#define NEAR(a, b, tol) (fabs((a) - (b)) <= (tol))
#define STREQ(a, b) (strcmp((a), (b)) == 0)

/* ------------------------------------------------------------------ fake hooks */
static int  g_boot_ok = 1;          /* fake boot_id: 0 = fails */
static int  g_snaps_ok = 1;         /* fake snap_for_boot: 0 = no snapshot for any boot */
static int  g_snap_calls;
static int  g_long_note;            /* fake setting_changes: a list too long for settings_note */
static char g_snap_ids[4][40];

static int fake_boot_id(char id[33])
{
    if (!g_boot_ok) { id[0] = 0; return -1; }
    snprintf(id, 33, "%s", BNOW);
    return 0;
}

static void load_snap(const char *file, bc_snap *s)
{
    char path[256], line[256];
    FILE *f;
    snprintf(path, sizeof path, FIX "%s", file);
    memset(s, 0, sizeof *s);
    s->format = 1;
    if (!(f = fopen(path, "r"))) { fprintf(stderr, "cannot open fixture %s\n", path); g_fail++; return; }
    while (fgets(line, sizeof line, f) && s->n < BC_MAX_ITEMS) {
        char *tab = strchr(line, '\t'), *nl = strchr(line, '\n');
        bc_item *it = &s->it[s->n];
        if (nl) *nl = 0;
        if (!tab || line[0] == '#') continue;
        *tab = 0;
        snprintf(it->key, sizeof it->key, "%s", line);
        snprintf(it->val, sizeof it->val, "%s", tab + 1);
        it->kind = strncmp(line, "os.", 3) ? BC_SETTING : BC_SOFTWARE;
        it->part = BC_PART_ROOT;
        it->ok = 1;
        s->n++;
    }
    fclose(f);
}

static int fake_snap_for_boot(const char *id, bc_snap *s)
{
    if (g_snap_calls < 4) snprintf(g_snap_ids[g_snap_calls], sizeof g_snap_ids[0], "%s", id ? id : "(null)");
    g_snap_calls++;
    if (!g_snaps_ok || !id) return -1;
    if (STREQ(id, B1)) { load_snap("snap-then.txt", s); snprintf(s->boot_id, sizeof s->boot_id, "%s", id); return 0; }
    if (STREQ(id, BNOW)) { load_snap("snap-now.txt", s); snprintf(s->boot_id, sizeof s->boot_id, "%s", id); return 0; }
    return -1;
}

/* stands in for stream A's bc_setting_changes: setting items whose values differ, by short name, no repeats */
static int fake_setting_changes(const bc_snap *then, const bc_snap *now, char *out, size_t n)
{
    int i, j, cnt = 0;
    out[0] = 0;
    if (g_long_note) {
        snprintf(out, n, "FCLK, CO, UCLK, MCLK, memory speed, UCLK:MCLK, EXPO, memory timings, interleaving, DIMMs, PBO, eCLK");
        return 12;
    }
    for (i = 0; i < now->n; i++) {
        const bc_item *b = &now->it[i];
        const char *nm;
        if (b->kind != BC_SETTING) continue;
        for (j = 0; j < then->n; j++) if (STREQ(then->it[j].key, b->key)) break;
        if (j == then->n || STREQ(then->it[j].val, b->val)) continue;
        nm = STREQ(b->key, "mem.fclk") ? "FCLK" : !strncmp(b->key, "cpu.co.", 7) ? "CO" : b->key;
        if (strstr(out, nm)) continue;
        snprintf(out + strlen(out), n - strlen(out), "%s%s", cnt ? ", " : "", nm);
        cnt++;
    }
    return cnt;
}

static const bcmp_hooks g_fake = { fake_boot_id, fake_snap_for_boot, fake_setting_changes };

/* ------------------------------------------------------------------ scratch folders and files */
static void fresh(const char *name)
{
    static int seq;
    g_case = name;
    snprintf(g_home, sizeof g_home, "%s/c%02d-%s", g_root, ++seq, name);
    if (mkdir(g_home, 0700) && errno != EEXIST) { perror(g_home); exit(2); }
    setenv("HOME", g_home, 1);
    {
        char x[760];
        snprintf(x, sizeof x, "%s/.cache", g_home);
        setenv("XDG_CACHE_HOME", x, 1);
        mkdir(x, 0755);
    }
    snprintf(g_srs, sizeof g_srs, "%s/.cache/srs", g_home);
    mkdir(g_srs, 0755);
    g_boot_ok = 1; g_snaps_ok = 1; g_snap_calls = 0; g_long_note = 0;
    memset(g_snap_ids, 0, sizeof g_snap_ids);
    bcmp_set_hooks(&g_fake);
    /* no run conditions: the empty made-up root, and no rc_capture copy (a capture of nothing keeps none) */
    setenv("SRS_TEST_SYSFS_ROOT", g_noroot, 1);
    unsetenv("SRS_TEST_THP_DIR");
    rc_capture(NULL);
}

/* bench_build_tag's text for a flavour token ("x86-64-v4" -> "gcc 15.2, x86-64-v4 (AVX-512), optimised") */
static void build_text(const char *flavour, int flip_opt, int other_isa, char *out, size_t n)
{
    char base[32];
    const char *isa;
    size_t l;
    int o0;
    snprintf(base, sizeof base, "%s", flavour);
    l = strlen(base);
    o0 = l > 3 && STREQ(base + l - 3, "-O0");
    if (o0) base[l - 3] = 0;
    if (flip_opt) o0 = !o0;
    if (other_isa) snprintf(base, sizeof base, "%s", STREQ(base, "aarch64") ? "i686" : "aarch64");
    isa = STREQ(base, "x86-64-v4") ? "x86-64-v4 (AVX-512)" : STREQ(base, "x86-64-v3") ? "x86-64-v3 (AVX2)"
        : STREQ(base, "x86-64-v2") ? "x86-64-v2 (SSE4.2)" : STREQ(base, "x86-64") ? "x86-64 baseline" : base;
    snprintf(out, n, "gcc 15.2, %s, %s", isa, o0 ? "not optimised" : "optimised");
}

/* copies a fixture to $HOME/.cache/srs/<dest>, the placeholders replaced (see the top of this file) */
static void put_fixture(const char *fixture, const char *dest)
{
    char in[300], out[900], line[1024], val[4][96];
    static const char *const ph[4] = { "@FLAVOUR@", "@BUILD@", "@OTHERBUILD@", "@BUILD_FLIP@" };
    FILE *f, *o;
    int k;
    snprintf(val[0], sizeof val[0], "%s", bcmp_flavour());
    build_text(bcmp_flavour(), 0, 0, val[1], sizeof val[1]);
    build_text(bcmp_flavour(), 0, 1, val[2], sizeof val[2]);
    build_text(bcmp_flavour(), 1, 0, val[3], sizeof val[3]);
    snprintf(in, sizeof in, FIX "%s", fixture);
    snprintf(out, sizeof out, "%s/%s", g_srs, dest);
    if (!(f = fopen(in, "r"))) { fprintf(stderr, "cannot open fixture %s\n", in); g_fail++; return; }
    if (!(o = fopen(out, "w"))) { perror(out); fclose(f); g_fail++; return; }
    while (fgets(line, sizeof line, f)) {
        char *p = NULL;
        if (line[0] == '#') continue;   /* the fixture's own comment (copyright) never reaches the copy */
        for (k = 0; k < 4 && !p; k++) if ((p = strstr(line, ph[k]))) break;
        if (p) { *p = 0; fprintf(o, "%s%s%s", line, val[k], p + strlen(ph[k])); }
        else fputs(line, o);
    }
    fclose(f);
    fclose(o);
}

static void append_file(const char *dest, const char *text)
{
    char out[900];
    FILE *o;
    snprintf(out, sizeof out, "%s/%s", g_srs, dest);
    if (!(o = fopen(out, "a"))) { perror(out); g_fail++; return; }
    fputs(text, o);
    fclose(o);
}

static int read_file(const char *dest, char *buf, size_t n)
{
    char path[900];
    FILE *f;
    size_t got;
    snprintf(path, sizeof path, "%s/%s", g_srs, dest);
    buf[0] = 0;
    if (!(f = fopen(path, "r"))) return -1;
    got = fread(buf, 1, n - 1, f);
    buf[got] = 0;
    fclose(f);
    return (int)got;
}

static int count_lines(const char *s)
{
    int n = 0;
    for (; *s; s++) if (*s == '\n') n++;
    return n;
}

static void nap_ms(int ms)
{
    struct timespec ts = { 0, ms * 1000000L };
    nanosleep(&ts, NULL);
}

static bcmp_row mkrow(const char *name, double v, int dir)
{
    bcmp_row r;
    memset(&r, 0, sizeof r);
    snprintf(r.row, sizeof r.row, "%s", name);
    r.v = v;
    r.dir = dir;
    return r;
}

static int worse(double pct, int dir) { return pct * dir < 0; }

#define OPT "threads=8 seconds=10"

/* ------------------------------------------------------------------ the cases */
static void t_cmp_last_best(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char l[32], b[32];
    fresh("last_best");
    put_fixture("rows-last-best.tsv", "bench-rows.tsv");
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && c.have_best && !c.legacy && !c.last_busy);
    CHECK(NEAR(c.vs_last_pct, (105.0 - 104) / 104 * 100, 1e-9));
    CHECK(NEAR(c.vs_best_pct, (105.0 - 110) / 110 * 100, 1e-9));
    bcmp_cells(&c, l, sizeof l, b, sizeof b);
    CHECK(STREQ(l, "+1.0 %"));
    CHECK(STREQ(b, "-4.5 %"));
    CHECK(!worse(c.vs_last_pct, r.dir) && worse(c.vs_best_pct, r.dir));
    CHECK(NEAR(c.noise_pct, BCMP_NOISE_DEFAULT_PCT, 1e-12));
    CHECK(c.in_noise_last && !c.in_noise_best);   /* +0.96 % inside 3 %, -4.5 % outside */
}

static void t_cmp_lower_better(void)
{
    bcmp_row r = mkrow("getpid", 77, BCMP_LOWER_BETTER);
    bcmp_cmp c;
    char l[32], b[32];
    fresh("lower_better");
    put_fixture("rows-lower.tsv", "bench-rows.tsv");
    CHECK(bcmp_compare("os-latency", "samples=1000", &r, &c) == 1);
    CHECK(c.have_last && c.have_best);
    bcmp_cells(&c, l, sizeof l, b, sizeof b);
    CHECK(STREQ(l, "+10.0 %"));
    CHECK(STREQ(b, "+10.0 %"));
    CHECK(worse(c.vs_last_pct, r.dir) && worse(c.vs_best_pct, r.dir));
}

static void t_cmp_empty(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char l[32], b[32];
    fresh("empty");
    memset(&c, 0x5a, sizeof c);
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 0);
    CHECK(!c.have_last && !c.have_best && !c.legacy && !c.last_busy && !c.in_noise_last && !c.in_noise_best);
    CHECK(NEAR(c.noise_pct, BCMP_NOISE_DEFAULT_PCT, 1e-12));
    CHECK(c.settings_note[0] == 0);
    bcmp_cells(&c, l, sizeof l, b, sizeof b);
    CHECK(STREQ(l, "-") && STREQ(b, "-"));
    {   /* a compare never creates the rows file */
        char buf[16];
        CHECK(read_file("bench-rows.tsv", buf, sizeof buf) < 0);
    }
    CHECK(bcmp_compare(NULL, OPT, &r, &c) < 0);
    {   /* a row that was not measured (0, NaN) is never compared, even against history */
        bcmp_row z = mkrow("aes-hw all threads", 0, BCMP_HIGHER_BETTER), q = z;
        q.v = NAN;
        put_fixture("rows-last-best.tsv", "bench-rows.tsv");
        CHECK(bcmp_compare("crypto", OPT, &z, &c) == 0 && !c.have_last && !c.have_best);
        CHECK(bcmp_compare("crypto", OPT, &q, &c) == 0 && !c.have_last && !c.have_best);
        bcmp_cells(&c, l, sizeof l, b, sizeof b);
        CHECK(STREQ(l, "-") && STREQ(b, "-"));
    }
    CHECK(bcmp_compare("crypto", OPT, NULL, &c) < 0);
}

static void t_cmp_malformed_rows(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("malformed_rows");
    put_fixture("rows-malformed.tsv", "bench-rows.tsv");
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    /* every newer line is malformed (7 fields, "abc", nan, 0, -5, dir 2, busy "x", "170x", 11 fields): only 100 counts */
    CHECK(c.have_last && c.have_best);
    CHECK(NEAR(c.vs_last_pct, 5.0, 1e-9));
    CHECK(NEAR(c.vs_best_pct, 5.0, 1e-9));
}

static void t_cmp_no_direction(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_NO_DIRECTION);
    bcmp_cmp c;
    char l[32], b[32];
    fresh("no_direction");
    put_fixture("rows-last-best.tsv", "bench-rows.tsv");
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && !c.have_best && !c.in_noise_best);
    bcmp_cells(&c, l, sizeof l, b, sizeof b);
    CHECK(STREQ(l, "+1.0 %"));
    CHECK(STREQ(b, "-"));
    CHECK(!worse(c.vs_last_pct, r.dir));   /* dir 0: never "worse", so never coloured */
}

static void t_cmp_busy_never_best(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("busy_never_best");
    put_fixture("rows-busy.tsv", "bench-rows.tsv");   /* 100, 120 (busy), 104 */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_best && NEAR(c.vs_best_pct, (105.0 - 104) / 104 * 100, 1e-9));   /* best is 104, never the busy 120 */
    CHECK(c.have_last && !c.last_busy);
}

static void t_cmp_last_busy_marked(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("last_busy_marked");
    put_fixture("rows-last-busy.tsv", "bench-rows.tsv");   /* 100, 110, 104 (busy, newest) */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && c.last_busy);
    CHECK(NEAR(c.vs_last_pct, (105.0 - 104) / 104 * 100, 1e-9));
    CHECK(c.have_best && NEAR(c.vs_best_pct, (105.0 - 110) / 110 * 100, 1e-9));
}

static void t_noise_default_until_5(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 112, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("noise_default_until_5");
    put_fixture("rows-noise4.tsv", "bench-rows.tsv");   /* 4 runs, wide spread */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(NEAR(c.noise_pct, BCMP_NOISE_DEFAULT_PCT, 1e-12));
    CHECK(c.in_noise_last && !c.in_noise_best);   /* vs 110: +1.8 % in; vs 120: -6.7 % out */
}

static void t_noise_from_spread(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 100, BCMP_HIGHER_BETTER);
    bcmp_row r2 = mkrow("aes-hw all threads", 101.5, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("noise_from_spread");
    put_fixture("rows-noise5.tsv", "bench-rows.tsv");   /* 100 102 98 101 99 + a busy 150: median 100, MAD 1 */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(NEAR(c.noise_pct, 3 * 1.4826, 1e-9));         /* the band is 3 sigma (sigma = MAD x 1.4826 / median): 4.4478 % */
    CHECK(c.in_noise_last);                             /* vs 99: +1.01 % */
    /* a run at the median of its own history is inside the band against the best too (vs 102: -1.96 %): with a band of
       one sigma it was shown as a real change */
    CHECK(c.in_noise_best);
    CHECK(bcmp_compare("crypto", OPT, &r2, &c) == 1);
    CHECK(c.in_noise_last && c.in_noise_best);          /* vs 99: +2.5 % in; vs 102: -0.49 % in */
    r2.v = 105;
    CHECK(bcmp_compare("crypto", OPT, &r2, &c) == 1);
    CHECK(!c.in_noise_last && c.in_noise_best);         /* vs 99: +6.06 % out; vs 102: +2.94 % in */
    r2.v = 107;
    CHECK(bcmp_compare("crypto", OPT, &r2, &c) == 1);
    CHECK(!c.in_noise_last && !c.in_noise_best);        /* vs 99: +8.08 % out; vs 102: +4.90 % out */
}

/* a row whose earlier values are all the same (whole-number rows): the spread is 0, the band is its 1 % floor, never 0 */
static void t_noise_floor(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 100.5, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char line[300];
    int i;
    fresh("noise_floor");
    for (i = 0; i < 5; i++) {
        snprintf(line, sizeof line, "2026-12-15 1%d:00:00.000\tcrypto\t%s\t%s\t-\t0\taes-hw all threads\t100\t1\t-\n", i, OPT, bcmp_flavour());
        append_file("bench-rows.tsv", line);
    }
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.noise_pct == 1.0);                          /* exactly the floor */
    CHECK(c.in_noise_last && c.in_noise_best);          /* +0.5 % */
    r.v = 102;
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.noise_pct == 1.0 && !c.in_noise_last && !c.in_noise_best);   /* +2 % */
    /* a small spread under the floor: 1000 1001 999 1000 1000 gives 3 sigma = 0 too (MAD 0); 1000 1002 998 1001 999 gives
       3 x 1.4826 x 1 / 1000 = 0.44 %: still the 1 % floor */
    fresh("noise_floor2");
    for (i = 0; i < 5; i++) {
        static const double v[5] = { 1000, 1002, 998, 1001, 999 };
        snprintf(line, sizeof line, "2026-12-15 1%d:00:00.000\tcrypto\t%s\t%s\t-\t0\taes-hw all threads\t%g\t1\t-\n", i, OPT, bcmp_flavour(), v[i]);
        append_file("bench-rows.tsv", line);
    }
    r.v = 1000;
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.noise_pct == 1.0);
}

static void t_options_key_drops_full(void)
{
    char k[128];
    fresh("options_key_drops_full");
    bcmp_options_key("storage-slc", "drive=WD_BLACK fs=ext4 full=12% max=100GB", k, sizeof k);
    CHECK(STREQ(k, "drive=WD_BLACK fs=ext4"));
    bcmp_options_key("storage-slc", "full=3%  drive=X   max=4GB ccd=1", k, sizeof k);
    CHECK(STREQ(k, "drive=X ccd=1"));
    bcmp_options_key("crypto", "threads=8 seconds=10", k, sizeof k);
    CHECK(STREQ(k, "threads=8 seconds=10"));
    bcmp_options_key("crypto", "threads=8\tseconds=10\n", k, sizeof k);
    CHECK(STREQ(k, "threads=8 seconds=10"));
    /* a decimal comma (srs-gui runs in the user's locale) keys like a point; commas between letters stay */
    bcmp_options_key("crypto", "threads=16 seconds=10,0", k, sizeof k);
    CHECK(STREQ(k, "threads=16 seconds=10.0"));
    {
        char k2[128];
        bcmp_options_key("crypto", "threads=16 seconds=10.0", k2, sizeof k2);
        CHECK(STREQ(k, k2));
    }
    bcmp_options_key("os-latency", "samples=1000 tick=0,5s groups=syscall,switch sched=other", k, sizeof k);
    CHECK(STREQ(k, "samples=1000 tick=0.5s groups=syscall,switch sched=other"));
    bcmp_options_key("x", ",1 1, a,1 1,a", k, sizeof k);   /* a comma at a word's edge or next to a letter stays */
    CHECK(STREQ(k, ",1 1, a,1 1,a"));
    bcmp_options_key("crypto", "fullness=1 maxi=2", k, sizeof k);   /* only the exact names are dropped */
    CHECK(STREQ(k, "fullness=1 maxi=2"));
    bcmp_options_key("crypto", "", k, sizeof k);
    CHECK(STREQ(k, ""));
    bcmp_options_key("crypto", NULL, k, sizeof k);
    CHECK(STREQ(k, ""));
    bcmp_options_key("crypto", "threads=8 seconds=10", k, 5);   /* truncated, still terminated */
    CHECK(strlen(k) == 4);
}

static void t_options_differ_no_match(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("options_differ_no_match");
    put_fixture("rows-options.tsv", "bench-rows.tsv");   /* seconds=10 */
    CHECK(bcmp_compare("crypto", "threads=8 seconds=60", &r, &c) == 0);
    CHECK(!c.have_last && !c.have_best && !c.legacy);
    CHECK(bcmp_compare("crypto", "threads=8 seconds=10", &r, &c) == 1);
    CHECK(c.have_last);
    /* the options are keyed the same way on both sides: full= / max= in the caller's options make no difference */
    CHECK(bcmp_compare("crypto", "threads=8 full=50% seconds=10", &r, &c) == 1);
    CHECK(c.have_last);
    /* a GUI run in a decimal-comma locale matches a command-line run's line, and the other way round */
    {
        bcmp_row a = mkrow("aes-hw all threads", 100, BCMP_HIGHER_BETTER);
        bcmp_save("crypto", "threads=8 seconds=10.0", &a, 1);   /* the command line */
        nap_ms(5);
        a.v = 110;
        bcmp_save("crypto", "threads=8 seconds=10,0", &a, 1);   /* the GUI */
        CHECK(bcmp_compare("crypto", "threads=8 seconds=10,0", &a, &c) == 1);
        CHECK(c.have_last && !c.legacy && NEAR(c.vs_last_pct, 10.0, 1e-9));
        CHECK(bcmp_compare("crypto", "threads=8 seconds=10.0", &r, &c) == 1);
        CHECK(c.have_last && NEAR(c.vs_last_pct, (105.0 - 110) / 110 * 100, 1e-9));
    }
}

/* Task 32: a run on one CCD is compared only with runs on the same CCD (ccd= is part of the options key) */
static void t_options_ccd_differs(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("options_ccd_differs");
    bcmp_save("crypto", "threads=16 ccd=0", &r, 1);
    nap_ms(5);
    r.v = 110;
    CHECK(bcmp_compare("crypto", "threads=16 ccd=1", &r, &c) == 0);   /* other CCD */
    CHECK(!c.have_last && !c.have_best && !c.legacy);
    CHECK(bcmp_compare("crypto", "threads=16", &r, &c) == 0);          /* no CCD at all */
    CHECK(!c.have_last && !c.have_best && !c.legacy);
    r.v = 120;
    CHECK(bcmp_compare("crypto", "threads=16 ccd=0", &r, &c) == 1);    /* same CCD */
    CHECK(c.have_last && !c.legacy && NEAR(c.vs_last_pct, (120.0 - 105) / 105 * 100, 1e-9));
}

/* old bench-history.tsv lines can never be CCD runs, even those whose settings column is "-" */
static void t_ccd_run_skips_legacy(void)
{
    const char *P = "digits=1000000 method=chudnovsky threads=32";
    bcmp_row r = mkrow("time", 3.0, BCMP_LOWER_BETTER);
    bcmp_cmp c;
    char o[200];
    fresh("ccd_run_skips_legacy");
    put_fixture("history-match.tsv", "bench-history.tsv");   /* includes a line with settings "-" (matches any options) */
    CHECK(bcmp_compare("pi", P, &r, &c) == 1 && c.legacy);    /* control: the same options without ccd= do match */
    snprintf(o, sizeof o, "%s ccd=1", P);
    CHECK(bcmp_compare("pi", o, &r, &c) == 0);
    CHECK(!c.legacy && !c.have_last && !c.have_best);
    snprintf(o, sizeof o, "ccd=0 %s", P);                     /* ccd= first in the string */
    CHECK(bcmp_compare("pi", o, &r, &c) == 0);
    CHECK(!c.legacy && !c.have_last && !c.have_best);
    /* ccd= is a whole token: a longer key that ends in "ccd=" is not a CCD run */
    snprintf(o, sizeof o, "%s xccd=1", P);
    CHECK(bcmp_compare("pi", o, &r, &c) == 1);
    CHECK(c.legacy && c.have_last);                           /* only the line with no settings can match it */
    /* the next CCD run of the same options does compare with this one (new-format lines) */
    snprintf(o, sizeof o, "%s ccd=1", P);
    bcmp_save("pi", o, &r, 1);
    nap_ms(5);
    r.v = 3.3;
    CHECK(bcmp_compare("pi", o, &r, &c) == 1);
    CHECK(c.have_last && !c.legacy && NEAR(c.vs_last_pct, 10.0, 1e-9));
}

static void t_flavour_differs_no_match(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("flavour_differs_no_match");
    put_fixture("rows-flavour.tsv", "bench-rows.tsv");   /* flavour "x86-64-v9-bogus" */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 0);
    CHECK(!c.have_last && !c.have_best);
}

static void t_flavour_token(void)
{
    static const char *const ok[] = { "x86-64-v4", "x86-64-v3", "x86-64-v2", "x86-64", "i686", "aarch64", "generic" };
    const char *f = bcmp_flavour();
    char base[32];
    size_t i, l;
    int found = 0;
    fresh("flavour_token");
    CHECK(f && *f);
    snprintf(base, sizeof base, "%s", f ? f : "");
    l = strlen(base);
    if (l > 3 && STREQ(base + l - 3, "-O0")) base[l - 3] = 0;
    for (i = 0; i < sizeof ok / sizeof ok[0]; i++) if (STREQ(base, ok[i])) found = 1;
    CHECK(found);
    CHECK(!strpbrk(f, " \t\n"));
#if defined(__OPTIMIZE__)
    CHECK(!strstr(f, "-O0"));
#else
    CHECK(strstr(f, "-O0") != NULL);
#endif
}

static void t_legacy_crypto(void)
{
    bcmp_row rows[16];
    bcmp_row r = mkrow("aes-hw all threads", 104000, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char l[32], b[32];
    int n;
    fresh("legacy_crypto");
    n = bcmp_legacy_rows("crypto", "aes-hw -/109838 aes-c -/3173 sha-hw -/41000 sha-c -/2600 MB/s 1-THREAD-SKIPPED", rows, 16);
    CHECK(n == 4);
    if (n == 4) {
        CHECK(STREQ(rows[0].row, "aes-hw all threads") && rows[0].v == 109838 && rows[0].dir == 1);
        CHECK(STREQ(rows[1].row, "aes-c all threads") && rows[1].v == 3173 && rows[1].dir == 1);
        CHECK(STREQ(rows[2].row, "sha-hw all threads") && rows[2].v == 41000);
        CHECK(STREQ(rows[3].row, "sha-c all threads") && rows[3].v == 2600 && rows[3].dir == 1);
    }
    n = bcmp_legacy_rows("crypto", "aes-hw 5000/100000 aes-c 200/3000 sha-hw 2000/40000 sha-c 150/2500 MB/s", rows, 16);
    CHECK(n == 8);
    if (n == 8) {
        CHECK(STREQ(rows[0].row, "aes-hw 1 thread") && rows[0].v == 5000);
        CHECK(STREQ(rows[1].row, "aes-hw all threads") && rows[1].v == 100000);
    }
    CHECK(bcmp_legacy_rows("crypto", "aes-hw 5000/100000 aes-c 200/3000 sha-hw 2000/40000 sha-c 150/2500 MB/s", rows, 3) == 3);
    CHECK(bcmp_legacy_rows("crypto", "aes-hw 5100/- aes-c -/- sha-hw -/- sha-c -/- MB/s STOPPED", rows, 16) == 0);
    CHECK(bcmp_legacy_rows("crypto", "aes-hw 1/1 aes-c 1/1 sha-hw 1/1 sha-c 1/1 MB/s SELFTEST-FAILED", rows, 16) == 0);

    /* the history file: no new-format candidates, so the old lines are used (STOPPED / SELFTEST-FAILED lines skipped) */
    put_fixture("history-crypto.tsv", "bench-history.tsv");
    CHECK(bcmp_compare("crypto", "threads=32 seconds=1.0", &r, &c) == 1);
    CHECK(c.legacy && c.have_last && c.have_best && !c.last_busy);
    CHECK(NEAR(c.vs_last_pct, (104000.0 - 109838) / 109838 * 100, 1e-9));
    CHECK(NEAR(c.vs_best_pct, (104000.0 - 109838) / 109838 * 100, 1e-9));
    CHECK(NEAR(c.noise_pct, BCMP_NOISE_DEFAULT_PCT, 1e-12));
    CHECK(c.settings_note[0] == 0);   /* old lines have no boot ID */
    {   /* old lines match on their settings too: another seconds value has no old run */
        bcmp_cmp c2;
        CHECK(bcmp_compare("crypto", "threads=32 seconds=5.0", &r, &c2) == 0);
        CHECK(!c2.legacy && !c2.have_last && !c2.have_best);
    }
    bcmp_cells(&c, l, sizeof l, b, sizeof b);
    CHECK(STREQ(l, "-5.3 %"));
    {   /* a row only the full line has: the newest line holding the row is the last */
        bcmp_row r1 = mkrow("aes-hw 1 thread", 5000, BCMP_HIGHER_BETTER);
        CHECK(bcmp_compare("crypto", "threads=32 seconds=1.0", &r1, &c) == 1);
        CHECK(c.legacy && c.have_last && NEAR(c.vs_last_pct, 0, 1e-12));
    }
    {   /* another test's lines never count */
        bcmp_row r2 = mkrow("sgemm all threads", 2000, BCMP_HIGHER_BETTER);
        CHECK(bcmp_compare("crypto", OPT, &r2, &c) == 0);
        CHECK(bcmp_compare("compute", "threads=32 seconds=1.0 code=avx512", &r2, &c) == 1 && c.legacy);
    }
    {   /* with new-format candidates the old lines are not used */
        bcmp_row r3 = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
        put_fixture("rows-last-best.tsv", "bench-rows.tsv");
        CHECK(bcmp_compare("crypto", OPT, &r3, &c) == 1);
        CHECK(!c.legacy && NEAR(c.vs_last_pct, (105.0 - 104) / 104 * 100, 1e-9));
        /* a run whose options have no new-format lines falls back to the old lines dated before the first rows line */
        CHECK(bcmp_compare("crypto", "threads=32 seconds=1.0", &r, &c) == 1);
        CHECK(c.legacy);
    }
}

static void t_legacy_formats(void)
{
    bcmp_row rows[64];
    int n;
    fresh("legacy_formats");
    n = bcmp_legacy_rows("compute", "sgemm 100.5/2000.0 dgemm WRONG fma-sp -/900.0 mandelbrot 50,5/800,0", rows, 64);
    CHECK(n == 5);
    if (n == 5) {
        CHECK(STREQ(rows[0].row, "sgemm 1 thread") && rows[0].v == 100.5 && rows[0].dir == 1);
        CHECK(STREQ(rows[1].row, "sgemm all threads") && rows[1].v == 2000);
        CHECK(STREQ(rows[2].row, "fma-sp all threads") && rows[2].v == 900);
        CHECK(STREQ(rows[3].row, "mandelbrot 1 thread") && rows[3].v == 50.5);   /* a comma decimal (GUI locale) */
        CHECK(STREQ(rows[4].row, "mandelbrot all threads") && rows[4].v == 800);
    }
    CHECK(bcmp_legacy_rows("compute", "sgemm 100.0/2000.0 1-THREAD-SKIPPED", rows, 64) == 2);
    CHECK(bcmp_legacy_rows("compute", "sgemm 100.0/2000.0 STOPPED", rows, 64) == 0);

    n = bcmp_legacy_rows("cachemem", "mem 60000 30000 35000 80.5ns | L1 2000000 1000000 900000 0.8ns | L2 900000 500000 0 3.1ns"
                                     " | L3 400000 200000 250000 12.0ns", rows, 64);
    /* the four latency rows only: an old line's read / write / copy numbers are MB/s or (--mib) MiB/s and nothing in
       the line says which, so they are never compared (they were: 15 rows, "mem read" 60000 first) */
    CHECK(n == 4);
    if (n == 4) {
        CHECK(STREQ(rows[0].row, "mem latency") && rows[0].v == 80.5 && rows[0].dir == -1);
        CHECK(STREQ(rows[1].row, "L1 latency") && rows[1].v == 0.8 && rows[1].dir == -1);
        CHECK(STREQ(rows[2].row, "L2 latency") && rows[2].v == 3.1);
        CHECK(STREQ(rows[3].row, "L3 latency") && rows[3].v == 12.0);
    }
    n = bcmp_legacy_rows("cachemem", "mem 60000 30000 35000 0.0ns | L1 2000000 1000000 900000 0.8ns", rows, 64);
    CHECK(n == 1 && STREQ(rows[0].row, "L1 latency"));   /* a latency that was not run (0) is no row */
    CHECK(bcmp_legacy_rows("cachemem", "mem 60000 30000 35000 80.5ns STOPPED", rows, 64) == 0);

    n = bcmp_legacy_rows("benchmark-ac", "123456 DMIPS, 23456 MWIPS; lowest CPU-3 3000 DMIPS / 700 MWIPS, highest CPU-7 4000 DMIPS"
                                         " / 800 MWIPS", rows, 64);
    CHECK(n == 2);
    if (n == 2) {
        CHECK(STREQ(rows[0].row, "total DMIPS") && rows[0].v == 123456 && rows[0].dir == 1);
        CHECK(STREQ(rows[1].row, "total MWIPS") && rows[1].v == 23456 && rows[1].dir == 1);
    }
    n = bcmp_legacy_rows("benchmark-pc", "23456 MWIPS; lowest CPU-3 700 MWIPS, highest CPU-7 800 MWIPS", rows, 64);
    CHECK(n == 1 && STREQ(rows[0].row, "total MWIPS") && rows[0].v == 23456);
    CHECK(bcmp_legacy_rows("benchmark-dw", "(partial) 5000 DMIPS; lowest CPU-0 5000 DMIPS, highest CPU-0 5000 DMIPS", rows, 64) == 0);
    CHECK(bcmp_legacy_rows("benchmark-ac", "nothing measured", rows, 64) == 0);
    CHECK(bcmp_legacy_rows("benchmark-zz", "123456 DMIPS, 23456 MWIPS; x", rows, 64) == 0);

    n = bcmp_legacy_rows("pi", "12.345 s checked-ok", rows, 64);
    CHECK(n == 1 && STREQ(rows[0].row, "time") && rows[0].v == 12.345 && rows[0].dir == -1);
    CHECK(bcmp_legacy_rows("pi", "1.500 s partly-checked", rows, 64) == 1);
    CHECK(bcmp_legacy_rows("pi", "12.345 s WRONG", rows, 64) == 0);

    n = bcmp_legacy_rows("os-latency", "getpid 45 ns, switch same-CPU 1.20 \xc2\xb5s, 2-core 3.5 us, thread 25 \xc2\xb5s, fork 120 \xc2\xb5s,"
                                       " spawn 1.25 ms, futex wake 4.1 \xc2\xb5s, 1ms tick late 12 \xc2\xb5s (99%), 4K fault 250 ns,"
                                       " 2M fault 35.0 \xc2\xb5s (12/12 huge), file create 6.5 \xc2\xb5s", rows, 64);
    CHECK(n == 11);
    if (n == 11) {
        CHECK(STREQ(rows[0].row, "getpid") && rows[0].v == 45 && rows[0].dir == -1);
        CHECK(STREQ(rows[1].row, "sw-thr-same") && NEAR(rows[1].v, 1200, 1e-9));
        CHECK(STREQ(rows[2].row, "sw-thr-diff") && NEAR(rows[2].v, 3500, 1e-9));
        CHECK(STREQ(rows[3].row, "thread") && NEAR(rows[3].v, 25000, 1e-9));
        CHECK(STREQ(rows[4].row, "fork"));
        CHECK(STREQ(rows[5].row, "spawn") && NEAR(rows[5].v, 1250000, 1e-6));
        CHECK(STREQ(rows[6].row, "futex-diff") && NEAR(rows[6].v, 4100, 1e-9));
        CHECK(STREQ(rows[7].row, "tick1ms p99") && NEAR(rows[7].v, 12000, 1e-9));
        CHECK(STREQ(rows[8].row, "fault4k") && rows[8].v == 250);
        CHECK(STREQ(rows[9].row, "fault2m") && NEAR(rows[9].v, 35000, 1e-9));
        CHECK(STREQ(rows[10].row, "create") && NEAR(rows[10].v, 6500, 1e-9));
    }
    CHECK(bcmp_legacy_rows("os-latency", "getpid 45 ns, fork 120 \xc2\xb5s STOPPED", rows, 64) == 0);
    CHECK(bcmp_legacy_rows("os-latency", "nothing measured", rows, 64) == 0);
    CHECK(bcmp_legacy_rows("os-latency", "getpid 0 ns, unknown thing 5 ns, fork - ", rows, 64) == 0);

    /* the other tests have no legacy rows */
    CHECK(bcmp_legacy_rows("ipi-delay", "sibling min/avg/max 30/35/40 ns; cross-core min/avg/max 60/70/80 ns", rows, 64) == 0);
    CHECK(bcmp_legacy_rows("storage", "read 7000 MB/s", rows, 64) == 0);
    CHECK(bcmp_legacy_rows("gpu", "123 GFLOPS", rows, 64) == 0);
    CHECK(bcmp_legacy_rows(NULL, "x", rows, 64) == 0);
    CHECK(bcmp_legacy_rows("crypto", NULL, rows, 64) == 0);
    CHECK(bcmp_legacy_rows("crypto", "aes-hw 1/2 MB/s", rows, 0) == 0);
}

/* the first 4.3 run of a test: its own rows are the only new-format lines, so after it is excluded the old lines are
   used - but only those dated before the first rows line (its own history line, written just after, never counts) */
static void t_legacy_after_self_exclusion(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 104000, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char line[300], t[32];
    time_t now;
    fresh("legacy_after_self_exclusion");
    put_fixture("history-self.tsv", "bench-history.tsv");   /* 100000, 108000, and a 2099 line (after the rows) */
    bcmp_save("crypto", "threads=32 seconds=1.0", &r, 1);
    now = time(NULL);
    strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", localtime(&now));
    snprintf(line, sizeof line, "%s\tcrypto\tthreads=32 seconds=1.0\taes-hw 5000/104000 aes-c 200/3100 sha-hw 2000/40000 sha-c"
                                " 150/2500 MB/s\tbuild\n", t);
    append_file("bench-history.tsv", line);   /* this run's own history line, as bench_history_add writes it after */
    CHECK(bcmp_compare("crypto", "threads=32 seconds=1.0", &r, &c) == 1);
    CHECK(c.legacy && c.have_last && c.have_best);
    CHECK(NEAR(c.vs_last_pct, (104000.0 - 108000) / 108000 * 100, 1e-9));
    CHECK(NEAR(c.vs_best_pct, (104000.0 - 108000) / 108000 * 100, 1e-9));
}

/* old lines match on their recorded options (settings column) and build flavour (build column), each when present */
static void t_legacy_matches_options_build(void)
{
    const char *P = "digits=1000000 method=chudnovsky threads=32";
    bcmp_row r = mkrow("time", 3.0, BCMP_LOWER_BETTER);
    bcmp_cmp c;
    fresh("legacy_matches_options_build");
    /* 1.0 (settings "-"), 3.1 (same settings + build), 500 (100000000 digits), 0.4 (other ISA), 0.5 (other optimisation),
       3.4 (build column not bench_build_tag's: settings only) */
    put_fixture("history-match.tsv", "bench-history.tsv");
    CHECK(bcmp_compare("pi", P, &r, &c) == 1);
    CHECK(c.legacy && c.have_last && c.have_best);
    CHECK(NEAR(c.vs_last_pct, (3.0 - 3.4) / 3.4 * 100, 1e-9));   /* the newest that matches: the unparseable build */
    CHECK(NEAR(c.vs_best_pct, (3.0 - 1.0) / 1.0 * 100, 1e-9));   /* not 0.4 (other ISA), not 0.5 (other optimisation) */
    /* another digit count: only its own line and the one without settings */
    CHECK(bcmp_compare("pi", "digits=100000000 method=chudnovsky threads=32", &r, &c) == 1);
    CHECK(c.legacy && NEAR(c.vs_last_pct, (3.0 - 500) / 500 * 100, 1e-9) && NEAR(c.vs_best_pct, 200.0, 1e-9));

    fresh("legacy_no_build_column");
    put_fixture("history-nobuild.tsv", "bench-history.tsv");
    /* a line with no build column still matches on its settings */
    CHECK(bcmp_compare("pi", P, &r, &c) == 1);
    CHECK(c.legacy && c.have_last && NEAR(c.vs_last_pct, (3.0 - 3.2) / 3.2 * 100, 1e-9));
    /* pi at a different digit count: no match */
    CHECK(bcmp_compare("pi", "digits=50 method=chudnovsky threads=32", &r, &c) == 0);
    CHECK(!c.legacy && !c.have_last && !c.have_best);
    /* a GUI line written with a decimal comma matches the point */
    {
        bcmp_row a = mkrow("aes-hw all threads", 126000, BCMP_HIGHER_BETTER);
        CHECK(bcmp_compare("crypto", "threads=8 seconds=10.0", &a, &c) == 1);
        CHECK(c.legacy && NEAR(c.vs_last_pct, 5.0, 1e-9));
    }
}

static void t_settings_note(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_row r2 = mkrow("aes-c all threads", 3100, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("settings_note");
    put_fixture("rows-settings.tsv", "bench-rows.tsv");   /* boot B1 */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(STREQ(c.settings_note, "settings changed since that run: FCLK, CO"));
    CHECK(g_snap_calls == 2);
    CHECK(STREQ(g_snap_ids[0], B1) || STREQ(g_snap_ids[1], B1));
    CHECK(STREQ(g_snap_ids[0], BNOW) || STREQ(g_snap_ids[1], BNOW));
    /* a line with no boot ID ("-"): no note, and Boot Check is not asked */
    g_snap_calls = 0;
    CHECK(bcmp_compare("crypto", OPT, &r2, &c) == 1);
    CHECK(c.settings_note[0] == 0);
    CHECK(g_snap_calls == 0);
    /* too many names for the field: cut at a name, ", ..." */
    g_long_note = 1;
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(strlen(c.settings_note) < sizeof c.settings_note);
    CHECK(!strncmp(c.settings_note, "settings changed since that run: FCLK, CO, UCLK", 47));
    CHECK(strlen(c.settings_note) > 5 && STREQ(c.settings_note + strlen(c.settings_note) - 5, ", ..."));
    CHECK(strstr(c.settings_note, "interleaving, ...") || strstr(c.settings_note, "timings, ..."));
    g_long_note = 0;
    /* this boot's ID unknown: no note */
    g_boot_ok = 0;
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.settings_note[0] == 0);
}

static void t_settings_note_no_snapshot(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("settings_note_no_snapshot");
    put_fixture("rows-settings.tsv", "bench-rows.tsv");
    g_snaps_ok = 0;
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && c.settings_note[0] == 0);
}

static void t_cells_text(void)
{
    bcmp_cmp c;
    char l[32], b[32], tiny[4];
    fresh("cells_text");
    memset(&c, 0, sizeof c);
    c.have_last = 1; c.vs_last_pct = 4.66;
    c.have_best = 1; c.vs_best_pct = -2.1;
    bcmp_cells(&c, l, sizeof l, b, sizeof b);
    CHECK(STREQ(l, "+4.7 %"));
    CHECK(STREQ(b, "-2.1 %"));
    c.have_best = 0;
    bcmp_cells(&c, l, sizeof l, b, sizeof b);
    CHECK(STREQ(b, "-"));
    c.vs_last_pct = -0.04;   /* rounds to zero: no sign */
    bcmp_cells(&c, l, sizeof l, b, sizeof b);
    CHECK(STREQ(l, "0.0 %"));
    c.vs_last_pct = 0.04;
    bcmp_cells(&c, l, sizeof l, NULL, 0);
    CHECK(STREQ(l, "0.0 %"));
    bcmp_cells(NULL, l, sizeof l, b, sizeof b);
    CHECK(STREQ(l, "-") && STREQ(b, "-"));
    c.vs_last_pct = 123.4;
    bcmp_cells(&c, tiny, sizeof tiny, b, sizeof b);
    CHECK(strlen(tiny) == 3);
}

/* bcmp_save writes the file the way the rulings say, and the run just saved is not compared with itself */
static void t_save_then_compare(void)
{
    bcmp_row a[2], bb[2];
    bcmp_cmp c;
    char buf[4096], expect[256];
    fresh("save_then_compare");
    a[0] = mkrow("aes-hw\tall threads", 100, BCMP_HIGHER_BETTER);
    a[1] = mkrow("latency", 50, -7);   /* dir clamped to -1 */
    bcmp_save("crypto", "threads=8 seconds=10 full=10% max=2GB", a, 2);
    CHECK(read_file("bench-rows.tsv", buf, sizeof buf) > 0);
    CHECK(!strncmp(buf, "time\ttest\toptions\tflavour\tboot_id\tbusy\trow\tvalue\tdir\tcond\n", 57));
    CHECK(count_lines(buf) == 3);
    /* no run conditions known (the empty made-up root, no capture): cond "-" */
    snprintf(expect, sizeof expect, "\tcrypto\tthreads=8 seconds=10\t%s\t%s\t0\taes-hw all threads\t100\t1\t-\n", bcmp_flavour(), BNOW);
    CHECK(strstr(buf, expect) != NULL);
    snprintf(expect, sizeof expect, "\tcrypto\tthreads=8 seconds=10\t%s\t%s\t0\tlatency\t50\t-1\t-\n", bcmp_flavour(), BNOW);
    CHECK(strstr(buf, expect) != NULL);
    if (count_lines(buf) >= 3) {   /* time stamp: "YYYY-MM-DD HH:MM:SS.mmm", the same on both lines */
        const char *l2 = strchr(buf, '\n') + 1, *l3 = strchr(l2, '\n') + 1;
        CHECK(strlen(l2) > 24 && l2[4] == '-' && l2[10] == ' ' && l2[19] == '.' && l2[23] == '\t');
        CHECK(!strncmp(l2, l3, 24));
    }
    /* compare right after the save: the saved run itself is excluded, nothing else is there */
    a[0] = mkrow("aes-hw all threads", 100, BCMP_HIGHER_BETTER);
    CHECK(bcmp_compare("crypto", "threads=8 seconds=10", &a[0], &c) == 0);
    CHECK(!c.have_last && !c.have_best);
    nap_ms(5);
    bb[0] = mkrow("aes-hw all threads", 104, BCMP_HIGHER_BETTER);
    bb[1] = mkrow("latency", 45, BCMP_LOWER_BETTER);
    bcmp_save("crypto", "threads=8 seconds=10", bb, 2);
    CHECK(bcmp_compare("crypto", "threads=8 seconds=10", &bb[0], &c) == 1);
    CHECK(c.have_last && c.have_best && NEAR(c.vs_last_pct, 4.0, 1e-9) && NEAR(c.vs_best_pct, 4.0, 1e-9));
    CHECK(bcmp_compare("crypto", "threads=8 seconds=10", &bb[1], &c) == 1);
    CHECK(NEAR(c.vs_last_pct, -10.0, 1e-9) && !worse(c.vs_last_pct, bb[1].dir));
    /* a save with no boot ID and empty fields writes "-" */
    g_boot_ok = 0;
    nap_ms(5);
    a[0] = mkrow("", 7.25, BCMP_NO_DIRECTION);
    bcmp_save("", "", a, 1);
    read_file("bench-rows.tsv", buf, sizeof buf);
    snprintf(expect, sizeof expect, "\t-\t-\t%s\t-\t0\t-\t7.25\t0\t-\n", bcmp_flavour());
    CHECK(strstr(buf, expect) != NULL);
    /* rows that are not results are not written */
    a[0] = mkrow("bad", 0, 1);
    a[1] = mkrow("bad2", NAN, 1);
    bcmp_save("crypto", OPT, a, 2);
    bcmp_save("crypto", OPT, NULL, 2);
    bcmp_save(NULL, OPT, a, 1);
    read_file("bench-rows.tsv", buf, sizeof buf);
    CHECK(count_lines(buf) == 6);
    CHECK(!strstr(buf, "bad"));
    {   /* values round-trip exactly */
        bcmp_row x = mkrow("pi row", 0.1 + 0.2, BCMP_HIGHER_BETTER), y = x;
        nap_ms(5);
        bcmp_save("pi", "digits=1000", &x, 1);
        nap_ms(5);
        y.v = nextafter(x.v, 1.0);   /* the next double up: a different run */
        bcmp_save("pi", "digits=1000", &y, 1);
        CHECK(bcmp_compare("pi", "digits=1000", &y, &c) == 1);
        CHECK(c.have_last && c.vs_last_pct != 0);
    }
}

/* a fresh process (no save in it) reading a file whose newest group is the run it shows: still excluded */
static void t_fresh_state_newest_is_run(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_row r2 = mkrow("aes-hw all threads", 106, BCMP_HIGHER_BETTER);
    bcmp_row r3 = mkrow("aes-c all threads", 3100, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("fresh_state_newest_is_run");
    put_fixture("rows-newest-is-run.tsv", "bench-rows.tsv");   /* 100, 104, 105 (newest) */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, (105.0 - 104) / 104 * 100, 1e-9));
    CHECK(c.have_best && NEAR(c.vs_best_pct, (105.0 - 104) / 104 * 100, 1e-9));
    /* a value that is not the newest group's: nothing excluded */
    CHECK(bcmp_compare("crypto", OPT, &r2, &c) == 1);
    CHECK(NEAR(c.vs_last_pct, (106.0 - 105) / 105 * 100, 1e-9));
    /* a row whose only line is the run itself: nothing left */
    CHECK(bcmp_compare("crypto", OPT, &r3, &c) == 0);
    CHECK(!c.have_last && !c.have_best);
    /* another SRS process saved the same test and options (103) after this run's save and before its compare: the run's
       own lines are known by their time stamp, so they are dropped although they are no longer the newest group. Without
       the stamp the run (105) stayed a candidate and was its own best: "vs best 0.0 %" */
    {
        char line[300];
        snprintf(line, sizeof line, "2026-12-10 12:00:01.000\tcrypto\t%s\t%s\t-\t0\taes-hw all threads\t103\t1\t-\n", OPT, bcmp_flavour());
        append_file("bench-rows.tsv", line);
        CHECK(bcmp_compare_at("crypto", OPT, &r, "2026-12-10 12:00:00.000", &c) == 1);
        CHECK(c.have_last && NEAR(c.vs_last_pct, (105.0 - 103) / 103 * 100, 1e-9));   /* the other process's run */
        CHECK(c.have_best && NEAR(c.vs_best_pct, (105.0 - 104) / 104 * 100, 1e-9));   /* 104, not itself */
        CHECK(NEAR(c.noise_pct, BCMP_NOISE_DEFAULT_PCT, 1e-12));
        /* its other row has only its own line: still nothing left */
        CHECK(bcmp_compare_at("crypto", OPT, &r3, "2026-12-10 12:00:00.000", &c) == 0);
        /* no stamp = the run is not in the file: nothing dropped (105 is then its own last but one) */
        CHECK(bcmp_compare_at("crypto", OPT, &r, NULL, &c) == 1);
        CHECK(c.have_best && NEAR(c.vs_best_pct, 0, 1e-12));
        CHECK(bcmp_compare_at("crypto", OPT, &r, "", &c) == 1);
        CHECK(c.have_best && NEAR(c.vs_best_pct, 0, 1e-12));
    }
}

/* bcmp_save_at gives back the stamp on the run's lines; a save right after it, then the compare by that stamp */
static void t_save_at_stamp(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 100, BCMP_HIGHER_BETTER), o = mkrow("aes-hw all threads", 90, BCMP_HIGHER_BETTER);
    bcmp_row bad = mkrow("bad", 0, 1);
    bcmp_cmp c;
    char at[24] = "x", at2[24] = "x", buf[2048], *l2;
    fresh("save_at_stamp");
    bcmp_save_at("crypto", OPT, &bad, 1, -1, at);
    CHECK(at[0] == 0);                                     /* no row was a result: nothing written, no stamp */
    bcmp_save_at("crypto", OPT, &o, 1, -1, at2);          /* an earlier run: 90 */
    nap_ms(5);
    bcmp_save_at("crypto", OPT, &r, 1, -1, at);           /* this run: 100 */
    CHECK(strlen(at) == 23 && at[19] == '.' && strcmp(at, at2));
    CHECK(read_file("bench-rows.tsv", buf, sizeof buf) > 0 && count_lines(buf) == 3);
    l2 = strrchr(buf, '\n');
    if (l2) { *l2 = 0; l2 = strrchr(buf, '\n'); }
    CHECK(l2 && !strncmp(l2 + 1, at, 23) && l2[24] == '\t');   /* the stamp is the one on this run's line */
    nap_ms(5);
    bcmp_save("crypto", OPT, &o, 1);                       /* "another process": 90 again, newer */
    CHECK(bcmp_compare_at("crypto", OPT, &r, at, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, (100.0 - 90) / 90 * 100, 1e-9));
    CHECK(c.have_best && NEAR(c.vs_best_pct, (100.0 - 90) / 90 * 100, 1e-9));   /* never 0.0 % against itself */
    CHECK(bcmp_compare_at("crypto", OPT, &r, NULL, &c) == 1);
    {   /* a caller's own buffer may be NULL */
        bcmp_save_at("crypto", OPT, &r, 1, 0, NULL);
        CHECK(read_file("bench-rows.tsv", buf, sizeof buf) > 0 && count_lines(buf) == 5);
    }
}

/* two SRS processes (the window and a terminal) end a run at the same moment: each run's lines are appended in one piece,
   so no line is torn and none is lost. Each run here is about 40 KB (40 rows, a 900-byte options key): written line by
   line through a 4 KB buffer it was flushed in ten or so pieces, and the other process's pieces landed between them */
#define TW_RUNS 60
#define TW_ROWS 40
static void t_two_writers(void)
{
    static char opt[2][900];
    static const char *const name[2] = { "writer-a", "writer-b" };
    char path[900], *line = NULL;
    size_t cap = 0;
    pid_t pid[2] = { -1, -1 };
    int w, i, run, st, go[2], bad = 0, headers = 0, cnt[2] = { 0, 0 }, next[2] = { 0, 0 }, prev_w = -1;
    FILE *f;
    fresh("two_writers");
    for (w = 0; w < 2; w++) {
        memset(opt[w], 'a' + w, sizeof opt[w] - 1);
        for (i = 63; i + 1 < (int)sizeof opt[w]; i += 64) opt[w][i] = ' ';
    }
    if (pipe(go)) { perror("pipe"); g_fail++; return; }
    fflush(stdout);
    fflush(stderr);
    for (w = 0; w < 2; w++) {
        if ((pid[w] = fork()) < 0) { perror("fork"); g_fail++; break; }
        if (!pid[w]) {
            char ch;
            close(go[1]);
            if (read(go[0], &ch, 1) < 0) _exit(3);   /* both start together: the parent closes its end */
            for (run = 0; run < TW_RUNS; run++) {
                bcmp_row rows[TW_ROWS];
                for (i = 0; i < TW_ROWS; i++) {
                    char nm[24];
                    snprintf(nm, sizeof nm, "row %02d", i);
                    rows[i] = mkrow(nm, w * 1000000.0 + run * 1000.0 + i + 1, BCMP_HIGHER_BETTER);
                }
                bcmp_save(name[w], opt[w], rows, TW_ROWS);
            }
            _exit(0);
        }
    }
    close(go[0]);
    close(go[1]);
    for (w = 0; w < 2; w++)
        if (pid[w] > 0) CHECK(waitpid(pid[w], &st, 0) == pid[w] && WIFEXITED(st) && WEXITSTATUS(st) == 0);
    snprintf(path, sizeof path, "%s/bench-rows.tsv", g_srs);
    if (!(f = fopen(path, "r"))) { perror(path); g_fail++; return; }
    while (getline(&line, &cap, f) >= 0) {
        char *fl[12], *p = line, *t;
        int nf = 0, k;
        long v;
        if (!strcmp(line, "time\ttest\toptions\tflavour\tboot_id\tbusy\trow\tvalue\tdir\tcond\n")) { headers++; prev_w = -1; continue; }
        if (!strchr(line, '\n')) { bad++; continue; }                        /* the file ends inside a line */
        line[strcspn(line, "\n")] = 0;
        while (nf < 12 && (t = strsep(&p, "\t"))) fl[nf++] = t;
        if (nf != 10) { bad++; prev_w = -1; continue; }                      /* a torn line */
        w = STREQ(fl[1], name[0]) ? 0 : STREQ(fl[1], name[1]) ? 1 : -1;
        if (w < 0 || strlen(fl[0]) != 23 || strcmp(fl[2], opt[w]) || strcmp(fl[3], bcmp_flavour()) || strcmp(fl[8], "1")) { bad++; prev_w = -1; continue; }
        v = atol(fl[7]);
        k = (int)(v % 1000) - 1;
        run = (int)(v / 1000 % 1000);
        if (v / 1000000 != w || k < 0 || k >= TW_ROWS || run >= TW_RUNS || strncmp(fl[6], "row ", 4) || atoi(fl[6] + 4) != k) { bad++; prev_w = -1; continue; }
        /* in one piece: a writer's lines come in its own order, and a run's 40 lines have nothing between them */
        if (run * TW_ROWS + k != next[w] || (k > 0 && prev_w != w)) bad++;
        next[w] = run * TW_ROWS + k + 1;
        prev_w = w;
        cnt[w]++;
    }
    free(line);
    fclose(f);
    CHECK(bad == 0);
    CHECK(cnt[0] == TW_RUNS * TW_ROWS && cnt[1] == TW_RUNS * TW_ROWS);
    CHECK(headers == 1 || headers == 2);   /* both may find the file empty: a second header line is skipped by every reader */
    if (bad || cnt[0] != TW_RUNS * TW_ROWS || cnt[1] != TW_RUNS * TW_ROWS)
        fprintf(stderr, "  two writers: %d bad lines, %d + %d of %d + %d good lines, %d headers\n", bad, cnt[0], cnt[1], TW_RUNS * TW_ROWS,
                TW_RUNS * TW_ROWS, headers);
}

/* the busy mark: bcmp_save takes busy_last's (the benchmarks' run), bcmp_save_busy the caller's own. The Efficiency check
   has its own busy window, so a benchmark that ended busy in the last minute must not mark its row. LAST case of main():
   it leaves a busy result behind */
static void t_save_busy(void)
{
    bcmp_row r = mkrow("work per joule", 12.5, BCMP_HIGHER_BETTER);
    busy_result br;
    char hook[PATH_MAX], buf[4096], expect[200];
    fresh("save_busy");
    if (!realpath("tests/busy_fixtures/run", hook)) { perror("tests/busy_fixtures/run"); g_fail++; return; }
    setenv("SRS_TEST_BUSY_PROC", hook, 1);
    busy_begin(BUSY_IO_RUN);                                /* a benchmark during which amiberry kept 58 % of a core */
    memset(&br, 0, sizeof br);
    busy_end(&br);
    unsetenv("SRS_TEST_BUSY_PROC");
    CHECK(br.valid && br.warn == 2);
    CHECK(busy_last(&br) && br.warn == 2);
    bcmp_save("crypto", OPT, &r, 1);                        /* the benchmark's own row: busy */
    nap_ms(5);
    bcmp_save_busy("efficiency", "seconds=5 threads=8", &r, 1, 0);   /* a quiet Efficiency check right after it */
    nap_ms(5);
    r.v = 13;
    bcmp_save_busy("efficiency", "seconds=5 threads=8", &r, 1, 1);   /* and the caller's own 1 is written as 1 */
    CHECK(read_file("bench-rows.tsv", buf, sizeof buf) > 0 && count_lines(buf) == 4);
    snprintf(expect, sizeof expect, "\tcrypto\t%s\t%s\t%s\t1\twork per joule\t12.5\t1\t", OPT, bcmp_flavour(), BNOW);
    CHECK(strstr(buf, expect) != NULL);
    snprintf(expect, sizeof expect, "\tefficiency\tseconds=5 threads=8\t%s\t%s\t0\twork per joule\t12.5\t1\t", bcmp_flavour(), BNOW);
    CHECK(strstr(buf, expect) != NULL);                     /* not the benchmark's mark */
    snprintf(expect, sizeof expect, "\tefficiency\tseconds=5 threads=8\t%s\t%s\t1\twork per joule\t13\t1\t", bcmp_flavour(), BNOW);
    CHECK(strstr(buf, expect) != NULL);
    {   /* so the quiet check can be a best: the next run is compared with it */
        bcmp_cmp c;
        r.v = 12;
        CHECK(bcmp_compare_at("efficiency", "seconds=5 threads=8", &r, NULL, &c) == 1);
        CHECK(c.have_best && NEAR(c.vs_best_pct, (12 - 12.5) / 12.5 * 100, 1e-9));
        CHECK(c.have_last && c.last_busy);
    }
    busy_test_age_ms = 61000;                               /* the benchmark's result is older than a minute: no mark */
    r.v = 14;
    bcmp_save("crypto", "threads=1", &r, 1);
    busy_test_age_ms = 0;
    read_file("bench-rows.tsv", buf, sizeof buf);
    snprintf(expect, sizeof expect, "\tcrypto\tthreads=1\t%s\t%s\t0\twork per joule\t14\t1\t", bcmp_flavour(), BNOW);
    CHECK(strstr(buf, expect) != NULL);
}

static void t_two_saves_in_a_row(void)
{
    bcmp_row r;
    bcmp_cmp c;
    fresh("two_saves_in_a_row");
    r = mkrow("aes-hw all threads", 100, BCMP_HIGHER_BETTER);
    bcmp_save("crypto", OPT, &r, 1);
    nap_ms(5);
    r.v = 110;
    bcmp_save("crypto", OPT, &r, 1);
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(NEAR(c.vs_last_pct, 10.0, 1e-9) && NEAR(c.vs_best_pct, 10.0, 1e-9));
    nap_ms(5);
    r.v = 99;
    bcmp_save("crypto", OPT, &r, 1);
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(NEAR(c.vs_last_pct, -10.0, 1e-9) && NEAR(c.vs_best_pct, -10.0, 1e-9));
    /* the same value twice in a row: the second run compares with the first (only the newest group is dropped) */
    nap_ms(5);
    bcmp_save("crypto", OPT, &r, 1);
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, 0, 1e-12));
    CHECK(c.settings_note[0] == 0 || strstr(c.settings_note, "settings changed since that run: ") == c.settings_note);
}

static void t_home_follows_env(void)
{
    /* the rows file path follows $HOME exactly (as bench.c's cache_dir does), so a compare never reads anything else */
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char buf[64];
    fresh("home_follows_env");
    bcmp_save("crypto", OPT, &r, 1);
    CHECK(read_file("bench-rows.tsv", buf, sizeof buf) > 0);
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 0);
}

/* ------------------------------------------------------------------ run conditions (Task 35) */
#define TOK_PS "gov=powersave;epp=balance_performance;boost=1;min=426;max=5053;hwmax=5053;tuned=powersave;sched=scx_lavd;thp=always;io=-"
#define TOK_TP "gov=powersave;epp=balance_performance;boost=1;min=426;max=5053;hwmax=5053;tuned=throughput-performance;sched=scx_lavd;thp=always;io=-"
#define NOTE_PS_TP "conditions differed: tuned profile powersave \xe2\x86\x92 throughput-performance"

/* a made-up "/" under the scratch folder where tuned runs with this profile (etc/tuned/active_profile + run/tuned/tuned.pid)
   and sched_ext runs scx_lavd (sys/kernel/sched_ext); no CPU folders, so rc_read knows only those two (THP only through
   SRS_TEST_THP_DIR). Returns the root (one of 4 static buffers). */
static const char *tuned_tree(const char *name, const char *profile)
{
    static char roots[4][600];
    static int next;
    char *r = roots[next++ % 4], p[700];
    FILE *f;
    snprintf(r, 600, "%s/tree-%s", g_root, name);
    mkdir(r, 0755);
    snprintf(p, sizeof p, "%s/etc", r); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/etc/tuned", r); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/run", r); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/run/tuned", r); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/etc/tuned/active_profile", r);
    if ((f = fopen(p, "w"))) { fprintf(f, "%s\n", profile); fclose(f); } else g_fail++;
    snprintf(p, sizeof p, "%s/run/tuned/tuned.pid", r);
    if ((f = fopen(p, "w"))) { fputs("1234\n", f); fclose(f); } else g_fail++;
    snprintf(p, sizeof p, "%s/sys", r); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/sys/kernel", r); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/sys/kernel/sched_ext", r); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/sys/kernel/sched_ext/root", r); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/sys/kernel/sched_ext/state", r);
    if ((f = fopen(p, "w"))) { fputs("enabled\n", f); fclose(f); } else g_fail++;
    snprintf(p, sizeof p, "%s/sys/kernel/sched_ext/root/ops", r);
    if ((f = fopen(p, "w"))) { fputs("lavd_1.1.4_x86_64_linux_gnu\n", f); fclose(f); } else g_fail++;
    return r;
}

/* the last field of the last line of a file's text */
static void last_field(const char *buf, char *out, size_t n)
{
    size_t l = strlen(buf);
    const char *end, *start;
    out[0] = 0;
    if (!l) return;
    end = buf + l;
    if (end[-1] == '\n') end--;
    for (start = end; start > buf && start[-1] != '\t' && start[-1] != '\n'; start--) {}
    snprintf(out, n, "%.*s", (int)(end - start), start);
}

/* the newest group is this run (tuned throughput-performance); the last other run had powersave */
static void t_cond_note(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_row r1 = mkrow("aes-hw 1 thread", 55, BCMP_HIGHER_BETTER);
    bcmp_row other = mkrow("aes-hw all threads", 106, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("cond_note");
    put_fixture("rows-cond.tsv", "bench-rows.tsv");
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, (105.0 - 104) / 104 * 100, 1e-9));
    CHECK(STREQ(c.cond_note, NOTE_PS_TP));
    CHECK(strlen(c.cond_note) < sizeof c.cond_note);
    /* the settings note is separate and unchanged (boot B1 against this boot) */
    CHECK(STREQ(c.settings_note, "settings changed since that run: FCLK, CO"));
    /* the run itself has no conditions ("-"): no note, even with a capture in the process (the self group decides) */
    setenv("SRS_TEST_SYSFS_ROOT", tuned_tree("tp", "throughput-performance"), 1);
    rc_capture(NULL);
    CHECK(rc_last(NULL) == 1);
    CHECK(bcmp_compare("crypto", OPT, &r1, &c) == 1);
    CHECK(c.have_last && c.cond_note[0] == 0);
    /* a value that is not the newest group's: the run is not in the file, its conditions are rc_last's copy */
    CHECK(bcmp_compare("crypto", OPT, &other, &c) == 1);
    CHECK(NEAR(c.vs_last_pct, (106.0 - 105) / 105 * 100, 1e-9));   /* last = 105, throughput-performance: same */
    CHECK(c.cond_note[0] == 0);
    setenv("SRS_TEST_SYSFS_ROOT", tuned_tree("ps", "powersave"), 1);
    rc_capture(NULL);
    CHECK(bcmp_compare("crypto", OPT, &other, &c) == 1);
    CHECK(STREQ(c.cond_note, "conditions differed: tuned profile throughput-performance \xe2\x86\x92 powersave"));
    /* no copy kept: rc_read now (the made-up root says powersave) */
    setenv("SRS_TEST_SYSFS_ROOT", g_noroot, 1);
    rc_capture(NULL);
    CHECK(rc_last(NULL) == 0);
    setenv("SRS_TEST_SYSFS_ROOT", tuned_tree("ps", "powersave"), 1);
    CHECK(bcmp_compare("crypto", OPT, &other, &c) == 1);
    CHECK(STREQ(c.cond_note, "conditions differed: tuned profile throughput-performance \xe2\x86\x92 powersave"));
    /* nothing known now either: no note */
    setenv("SRS_TEST_SYSFS_ROOT", g_noroot, 1);
    CHECK(bcmp_compare("crypto", OPT, &other, &c) == 1);
    CHECK(c.have_last && c.cond_note[0] == 0);
}

/* many differences: the note keeps whole parts only (never cut inside the arrow), ends with "; ..." when parts were left
   out (like settings_note's ", ..."), and fits its field; a note that fits whole has no mark */
static void t_cond_note_long(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_row r1 = mkrow("aes-hw 1 thread", 55, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char line[1200], *p, *part, *save = NULL, body[200];
    size_t len;
    int parts = 0, whole = 1, mark = 0;
    fresh("cond_note_long");
    snprintf(line, sizeof line, "2026-12-15 12:00:00.000\tcrypto\t%s\t%s\t-\t0\taes-hw all threads\t100\t1\t"
             "gov=powersave;epp=power;boost=0;min=400;max=3000;hwmax=5053;tuned=a-very-long-made-up-tuned-profile-name-one;"
             "sched=scx_bpfland;thp=never;io=-\n", OPT, bcmp_flavour());
    append_file("bench-rows.tsv", line);
    snprintf(line, sizeof line, "2026-12-15 13:00:00.000\tcrypto\t%s\t%s\t-\t0\taes-hw all threads\t105\t1\t"
             "gov=performance;epp=performance;boost=1;min=3000;max=5053;hwmax=5053;tuned=a-very-long-made-up-tuned-profile-name-two;"
             "sched=scx_lavd;thp=always;io=-\n", OPT, bcmp_flavour());
    append_file("bench-rows.tsv", line);
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    len = strlen(c.cond_note);
    CHECK(len < sizeof c.cond_note);
    CHECK(!strncmp(c.cond_note, "conditions differed: tuned profile a-very-long-made-up-tuned-profile-name-one \xe2\x86\x92 "
                   "a-very-long-made-up-tuned-profile-name-two; governor powersave \xe2\x86\x92 performance", 150));
    /* the mark: parts were left out (the full text is far longer) */
    CHECK(len > 5 && STREQ(c.cond_note + len - 5, "; ..."));
    CHECK(!strstr(c.cond_note, "THP"));   /* the last kind in the order did not fit */
    /* every part before the mark is whole: "<what> <then> → <now>" */
    snprintf(body, sizeof body, "%s", c.cond_note + strlen("conditions differed: "));
    for (part = strtok_r(body, ";", &save); part; part = strtok_r(NULL, ";", &save)) {
        if (STREQ(part, " ...")) { mark++; continue; }
        if (mark) whole = 0;   /* nothing after the mark */
        parts++;
        p = strstr(part, " \xe2\x86\x92 ");
        if (!p || !p[5] || p[5] == ' ') whole = 0;
    }
    CHECK(whole && mark == 1 && parts >= 2 && parts < 8);
    /* a two-part note that fits: no mark */
    snprintf(line, sizeof line, "2026-12-15 12:00:00.000\tcrypto\t%s\t%s\t-\t0\taes-hw 1 thread\t50\t1\t%s\n", OPT, bcmp_flavour(),
             "gov=powersave;epp=-;boost=1;min=-;max=-;hwmax=-;tuned=powersave;sched=-;thp=-;io=-");
    append_file("bench-rows.tsv", line);
    snprintf(line, sizeof line, "2026-12-15 13:00:00.000\tcrypto\t%s\t%s\t-\t0\taes-hw 1 thread\t55\t1\t%s\n", OPT, bcmp_flavour(),
             "gov=performance;epp=-;boost=1;min=-;max=-;hwmax=-;tuned=throughput-performance;sched=-;thp=-;io=-");
    append_file("bench-rows.tsv", line);
    CHECK(bcmp_compare("crypto", OPT, &r1, &c) == 1);
    CHECK(STREQ(c.cond_note, NOTE_PS_TP "; governor powersave \xe2\x86\x92 performance"));
}

/* a file from before Task 35 (9 columns): read as before, no note, no error */
static void t_cond_old_rows(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("cond_old_rows");
    put_fixture("rows-last-best.tsv", "bench-rows.tsv");
    setenv("SRS_TEST_SYSFS_ROOT", tuned_tree("tp", "throughput-performance"), 1);
    rc_capture(NULL);   /* this run's conditions are known; the old lines' are not */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && c.have_best && !c.legacy);
    CHECK(NEAR(c.vs_last_pct, (105.0 - 104) / 104 * 100, 1e-9));
    CHECK(NEAR(c.vs_best_pct, (105.0 - 110) / 110 * 100, 1e-9));
    CHECK(c.cond_note[0] == 0);
}

static void t_cond_same(void)
{
    bcmp_row r = mkrow("aes-c all threads", 3100, BCMP_HIGHER_BETTER);
    bcmp_row g = mkrow("sha-hw all threads", 210, BCMP_HIGHER_BETTER);
    bcmp_row d = mkrow("sha-c all threads", 310, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char line[1200];
    fresh("cond_same");
    put_fixture("rows-cond.tsv", "bench-rows.tsv");
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);   /* powersave both times */
    CHECK(c.have_last && NEAR(c.vs_last_pct, (3100.0 - 3000) / 3000 * 100, 1e-9));
    CHECK(c.cond_note[0] == 0);
    /* a 10-column line whose cond does not decode is still a run; no note */
    CHECK(bcmp_compare("crypto", OPT, &g, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, 5.0, 1e-9) && c.cond_note[0] == 0);
    /* a "-" cond: no note */
    CHECK(bcmp_compare("crypto", OPT, &d, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, (310.0 - 300) / 300 * 100, 1e-9) && c.cond_note[0] == 0);
    /* a cond too long to keep whole is not cut (a cut token could decode with wrong values): read as "-", no note */
    {
        bcmp_row lr = mkrow("sha-hw 1 thread", 21, BCMP_HIGHER_BETTER);
        char pad[400];
        memset(pad, 'a', sizeof pad - 1);
        pad[sizeof pad - 1] = 0;
        snprintf(line, sizeof line, "2026-12-15 12:00:00.000\tcrypto\t%s\t%s\t-\t0\tsha-hw 1 thread\t20\t1\t%s;zz=%s\n",
                 OPT, bcmp_flavour(), TOK_PS, pad);
        append_file("bench-rows.tsv", line);
        snprintf(line, sizeof line, "2026-12-15 13:00:00.000\tcrypto\t%s\t%s\t-\t0\tsha-hw 1 thread\t21\t1\t%s\n",
                 OPT, bcmp_flavour(), TOK_TP);
        append_file("bench-rows.tsv", line);
        CHECK(bcmp_compare("crypto", OPT, &lr, &c) == 1);
        CHECK(c.have_last && NEAR(c.vs_last_pct, 5.0, 1e-9) && c.cond_note[0] == 0);
    }
}

/* conditions are a note, not an option: runs under other conditions still match, for last, best and the noise band */
static void t_cond_does_not_split_matches(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 105, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char line[600];
    int i;
    fresh("cond_does_not_split_matches");
    put_fixture("rows-cond.tsv", "bench-rows.tsv");   /* 100 PS, 110 TP, 104 PS, then this run 105 TP */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, (105.0 - 104) / 104 * 100, 1e-9));   /* the powersave run */
    CHECK(c.have_best && NEAR(c.vs_best_pct, (105.0 - 110) / 110 * 100, 1e-9));   /* the throughput-performance run */
    CHECK(NEAR(c.noise_pct, BCMP_NOISE_DEFAULT_PCT, 1e-12));
    /* 5 earlier runs under mixed conditions: the band comes from all of them */
    fresh("cond_does_not_split_matches2");
    for (i = 0; i < 5; i++) {
        static const double v[5] = { 100, 102, 98, 101, 99 };
        snprintf(line, sizeof line, "2026-12-15 1%d:00:00.000\tcrypto\t%s\t%s\t-\t0\taes-hw all threads\t%g\t1\t%s\n", i,
                 OPT, bcmp_flavour(), v[i], i % 2 ? TOK_TP : (i == 4 ? "-" : TOK_PS));
        append_file("bench-rows.tsv", line);
    }
    r.v = 100;
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(NEAR(c.noise_pct, 3 * 1.0 * 1.4826 / 100 * 100, 1e-9));   /* median 100, MAD 1: 3 sigma */
    CHECK(c.have_last && NEAR(c.vs_last_pct, (100.0 - 99) / 99 * 100, 1e-9));
    CHECK(c.have_best && NEAR(c.vs_best_pct, (100.0 - 102) / 102 * 100, 1e-9));
    CHECK(c.cond_note[0] == 0);   /* the last run's cond is "-" */
}

/* bcmp_save writes the 10th column from rc_last, else rc_read now, else "-"; the next compare reads it back */
static void t_cond_save_roundtrip(void)
{
    bcmp_row a = mkrow("aes-hw all threads", 100, BCMP_HIGHER_BETTER), b = a;
    bcmp_cmp c;
    char buf[4096], last[600], thp[700];
    FILE *f;
    fresh("cond_save_roundtrip");
    /* a capture at the run's start (tuned powersave, THP madvise through thp_info.c's hook) */
    setenv("SRS_TEST_SYSFS_ROOT", tuned_tree("ps", "powersave"), 1);
    snprintf(thp, sizeof thp, "%s/thp", g_root);
    mkdir(thp, 0755);
    setenv("SRS_TEST_THP_DIR", thp, 1);
    snprintf(thp, sizeof thp, "%s/thp/enabled", g_root);
    if ((f = fopen(thp, "w"))) { fputs("always [madvise] never\n", f); fclose(f); } else g_fail++;
    rc_capture(NULL);
    /* ... and by the time of the save the tree says throughput-performance: the copy wins */
    setenv("SRS_TEST_SYSFS_ROOT", tuned_tree("tp", "throughput-performance"), 1);
    bcmp_save("crypto", OPT, &a, 1);
    CHECK(read_file("bench-rows.tsv", buf, sizeof buf) > 0);
    CHECK(!strncmp(buf, "time\ttest\toptions\tflavour\tboot_id\tbusy\trow\tvalue\tdir\tcond\n", 57));
    last_field(buf, last, sizeof last);
    CHECK(STREQ(last, "gov=-;epp=-;boost=-;min=-;max=-;hwmax=-;tuned=powersave;sched=scx_lavd;thp=madvise;io=-"));
    CHECK(bcmp_compare("crypto", OPT, &a, &c) == 0);   /* only the run itself */
    /* the next run, no copy kept: rc_read now (throughput-performance) */
    unsetenv("SRS_TEST_THP_DIR");
    setenv("SRS_TEST_SYSFS_ROOT", g_noroot, 1);
    rc_capture(NULL);
    setenv("SRS_TEST_SYSFS_ROOT", tuned_tree("tp", "throughput-performance"), 1);
    nap_ms(5);
    b.v = 104;
    bcmp_save("crypto", OPT, &b, 1);
    read_file("bench-rows.tsv", buf, sizeof buf);
    last_field(buf, last, sizeof last);
    CHECK(STREQ(last, "gov=-;epp=-;boost=-;min=-;max=-;hwmax=-;tuned=throughput-performance;sched=scx_lavd;thp=-;io=-"));
    /* compared in a fresh state too (nothing known now): this run's cond is its saved line's */
    setenv("SRS_TEST_SYSFS_ROOT", g_noroot, 1);
    CHECK(bcmp_compare("crypto", OPT, &b, &c) == 1);
    CHECK(NEAR(c.vs_last_pct, 4.0, 1e-9));
    /* rc_diff: THP madvise then, not known now = no difference; tuned differs */
    CHECK(STREQ(c.cond_note, NOTE_PS_TP));
    /* nothing readable, no copy: "-" */
    nap_ms(5);
    b.v = 103;
    bcmp_save("crypto", OPT, &b, 1);
    read_file("bench-rows.tsv", buf, sizeof buf);
    last_field(buf, last, sizeof last);
    CHECK(STREQ(last, "-"));
    CHECK(count_lines(buf) == 4);
    CHECK(bcmp_compare("crypto", OPT, &b, &c) == 1);
    CHECK(c.have_last && c.cond_note[0] == 0);
}

/* an old file (9-column header and lines) that 4.3 then adds 10-column lines to: never rewritten, both kinds read */
static void t_cond_mixed_file(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 104, BCMP_HIGHER_BETTER);
    bcmp_row r2 = mkrow("aes-c all threads", 3100, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char buf[4096], last[600];
    const char *l2;
    fresh("cond_mixed_file");
    put_fixture("rows-mixed.tsv", "bench-rows.tsv");   /* 9-col header, 100 and 3000 (9 col), 110 (10 col, powersave) */
    setenv("SRS_TEST_SYSFS_ROOT", tuned_tree("tp", "throughput-performance"), 1);
    rc_capture(NULL);
    bcmp_save("crypto", OPT, &r, 1);
    bcmp_save("crypto", OPT, &r2, 1);
    CHECK(read_file("bench-rows.tsv", buf, sizeof buf) > 0);
    CHECK(!strncmp(buf, "time\ttest\toptions\tflavour\tboot_id\tbusy\trow\tvalue\tdir\n", 52));   /* the old header kept */
    CHECK(strstr(buf + 1, "time\t") == NULL);   /* and no second one */
    CHECK(count_lines(buf) == 6);
    last_field(buf, last, sizeof last);
    CHECK(STREQ(last, "gov=-;epp=-;boost=-;min=-;max=-;hwmax=-;tuned=throughput-performance;sched=scx_lavd;thp=-;io=-"));
    l2 = strchr(buf, '\n') + 1;   /* the first data line is still the 9-column one */
    CHECK(!strncmp(l2, "2026-12-14 10:00:00.000\t", 24) && strstr(l2, "\t100\t1\n") == strchr(l2, '\n') - 6);
    /* the last run is the 10-column powersave line: a note; the best is the same run */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(NEAR(c.vs_last_pct, (104.0 - 110) / 110 * 100, 1e-9) && NEAR(c.vs_best_pct, (104.0 - 110) / 110 * 100, 1e-9));
    CHECK(STREQ(c.cond_note, NOTE_PS_TP));
    /* the last run of this row is a 9-column line: no note */
    CHECK(bcmp_compare("crypto", OPT, &r2, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, (3100.0 - 3000) / 3000 * 100, 1e-9) && c.cond_note[0] == 0);
}

/* ------------------------------------------------------------------ after the merge (Task 23 step 1b) */
/* the settings note through the real Boot Check functions (hooks left NULL): bc_boot_id from SRS_TEST_BOOTCHECK_BOOT_ID,
   bc_snap_for_boot reading two snapshots stored in the scratch XDG folders (written with bc_snap_write where bc_update
   keeps them), bc_setting_changes naming what changed */
static void t_settings_note_real_hooks(void)
{
    char cache[1024], data[1024], boots[1100], path[1300], xdg[900];
    bc_snap *then = calloc(1, sizeof *then), *now = calloc(1, sizeof *now);
    bcmp_row r = mkrow("aes-hw all threads", 100, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    const char *od = getenv("XDG_DATA_HOME");
    char *old_data = od ? strdup(od) : NULL;
    fresh("settings_note_real_hooks");
    bcmp_set_hooks(NULL);
    snprintf(xdg, sizeof xdg, "%s/.local/share", g_home);
    setenv("XDG_DATA_HOME", xdg, 1);
    CHECK(then && now);
    if (!then || !now) { free(then); free(now); free(old_data); return; }
    CHECK(bc_dirs(cache, sizeof cache, data, sizeof data) == 0);
    snprintf(boots, sizeof boots, "%s/boots", cache);
    mkdir(boots, 0700);
    then->format = now->format = BC_FORMAT;
    CHECK(bc_snap_set(then, "mem.fclk", BC_PART_ROOT, 1, "2000") == 0);
    CHECK(bc_snap_set(then, "mem.uclk", BC_PART_ROOT, 1, "3000") == 0);
    CHECK(bc_snap_set(now, "mem.fclk", BC_PART_ROOT, 1, "2100") == 0);   /* FCLK changed, UCLK the same */
    CHECK(bc_snap_set(now, "mem.uclk", BC_PART_ROOT, 1, "3000") == 0);
    then->parts = now->parts = BC_PART_ROOT;
    snprintf(then->boot_id, sizeof then->boot_id, "%s", B1);
    snprintf(now->boot_id, sizeof now->boot_id, "%s", BNOW);
    snprintf(path, sizeof path, "%s/000001-%s.snap", boots, B1);
    CHECK(bc_snap_write(path, then) == 0);
    snprintf(path, sizeof path, "%s/000002-%s.snap", boots, BNOW);
    CHECK(bc_snap_write(path, now) == 0);
    /* the last run in boot B1, this run in the boot now: the real boot ID goes into the boot_id column */
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", B1, 1);
    bcmp_save("crypto", OPT, &r, 1);
    nap_ms(5);
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", BNOW, 1);
    r.v = 104;
    bcmp_save("crypto", OPT, &r, 1);
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, 4.0, 1e-9));
    CHECK(STREQ(c.settings_note, "settings changed since that run: FCLK"));
    /* a later run in the same boot: nothing changed, no note */
    nap_ms(5);
    r.v = 103;
    bcmp_save("crypto", OPT, &r, 1);
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && c.settings_note[0] == 0);
    unsetenv("SRS_TEST_BOOTCHECK_BOOT_ID");
    if (old_data) setenv("XDG_DATA_HOME", old_data, 1);
    else unsetenv("XDG_DATA_HOME");
    free(old_data);
    free(then);
    free(now);
}

/* ------------------------------------------------------------------ 4.3 Task 23 follow-ups */
/* a result marked "NOT-VALID" (Cache & Memory's " RAM-NOT-VALID", before or without " STOPPED") is no whole result: no
   legacy rows, so an old line like that is never a last or a best */
static void t_legacy_not_valid(void)
{
    bcmp_row rows[64], r = mkrow("mem latency", 76, BCMP_LOWER_BETTER), rw = mkrow("mem write", 30000, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    char line[400];
    fresh("legacy_not_valid");
    CHECK(bcmp_legacy_rows("cachemem", "mem 60000 30000 35000 80.5ns | L1 2000000 1000000 900000 0.8ns RAM-NOT-VALID", rows, 64) == 0);
    CHECK(bcmp_legacy_rows("cachemem", "mem 60000 30000 35000 80.5ns RAM-NOT-VALID STOPPED", rows, 64) == 0);
    CHECK(bcmp_legacy_rows("cachemem", "mem 60000 30000 35000 80.5ns", rows, 64) == 1);   /* the control: its latency row */
    /* two old lines of the same settings: 80.0 ns (whole) and 70.0 ns (not valid, newer): only 80.0 counts */
    snprintf(line, sizeof line, "2020-01-01 10:00:00\tcachemem\tthreads=1\tmem 50000 29000 31000 80.0ns\t-\n"
                                "2020-01-02 10:00:00\tcachemem\tthreads=1\tmem 99000 90000 95000 70.0ns RAM-NOT-VALID\t-\n");
    append_file("bench-history.tsv", line);
    CHECK(bcmp_compare("cachemem", "threads=1", &r, &c) == 1);
    CHECK(c.legacy && c.have_last && c.have_best);
    CHECK(NEAR(c.vs_last_pct, (76.0 - 80) / 80 * 100, 1e-9));
    CHECK(NEAR(c.vs_best_pct, (76.0 - 80) / 80 * 100, 1e-9));
    /* the old line's write figure (29000, unit not known) is not compared with any more */
    CHECK(bcmp_compare("cachemem", "threads=1", &rw, &c) == 0);
    CHECK(!c.have_last && !c.have_best && !c.legacy);
}

/* a Cache & Memory line as 4.2.2 wrote it for a --mib run (MiB/s, no unit in the line): 4.3's rows are always MB/s, so its
   read / write / copy numbers are not compared (they read 4.86 % too low and showed "+4.9 %" in green); its latency is */
static void t_legacy_cachemem_mib(void)
{
    static const char opt[] = "threads=16 seconds=1.0 code=avx2";
    bcmp_row copy = mkrow("mem copy", 67442, BCMP_HIGHER_BETTER), l3r = mkrow("L3 read", 398459, BCMP_HIGHER_BETTER);
    bcmp_row lat = mkrow("mem latency", 72.5, BCMP_LOWER_BETTER);
    bcmp_cmp c;
    fresh("legacy_cachemem_mib");
    put_fixture("history-cachemem-422-mib.tsv", "bench-history.tsv");
    CHECK(bcmp_compare("cachemem", opt, &copy, &c) == 0);   /* 67442 MB/s is the old run's 64318 MiB/s: no "+4.9 %" */
    CHECK(!c.have_last && !c.have_best);
    CHECK(bcmp_compare("cachemem", opt, &l3r, &c) == 0);
    CHECK(bcmp_compare("cachemem", opt, &lat, &c) == 1);    /* ns: the same in both */
    CHECK(c.legacy && c.have_last && NEAR(c.vs_last_pct, 0, 1e-12));
}

/* options longer than the old 512-byte key (gpucompare's params run up to 4 KB): a difference after byte 511 is another
   key, saved and read back whole; a short key is written exactly as before */
static void t_long_options_key(void)
{
    static char o1[3200], o2[3200];
    static char buf[16384];
    bcmp_row r = mkrow("gemm32 GFLOPS", 100, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    size_t i;
    fresh("long_options_key");
    for (i = 0; i + 1 < sizeof o1; i++) o1[i] = (char)('a' + i % 26);
    o1[sizeof o1 - 1] = 0;
    for (i = 63; i + 1 < sizeof o1; i += 64) o1[i] = ' ';   /* words of 63 characters */
    memcpy(o2, o1, sizeof o1);
    o2[3000] = o2[3000] == 'z' ? 'y' : 'z';                 /* differs after byte 511 only */
    bcmp_save("gpucompare", o1, &r, 1);
    CHECK(read_file("bench-rows.tsv", buf, sizeof buf) > 0);
    CHECK(strstr(buf, o1) != NULL);                         /* the whole options key is written */
    nap_ms(5);
    r.v = 110;
    CHECK(bcmp_compare("gpucompare", o2, &r, &c) == 0);    /* another key: nothing to compare with */
    CHECK(!c.have_last && !c.have_best);
    CHECK(bcmp_compare("gpucompare", o1, &r, &c) == 1);    /* the same key: the saved run */
    CHECK(c.have_last && NEAR(c.vs_last_pct, 10.0, 1e-9));
}

/* a run that is NOT saved (Stopped; a busy Efficiency check) whose value equals the last saved run's exactly: that run is
   still its last (the newest group in the file is not this run, so it is never dropped as "the run itself") */
static void t_unsaved_equal_to_last(void)
{
    bcmp_row r = mkrow("aes-hw all threads", 100, BCMP_HIGHER_BETTER);
    bcmp_cmp c;
    fresh("unsaved_equal_to_last");
    bcmp_save("crypto", OPT, &r, 1);
    nap_ms(5);
    r.v = 90;
    bcmp_save("crypto", OPT, &r, 1);
    nap_ms(5);
    r.v = 90;                                              /* the new run, the same value, not saved */
    CHECK(bcmp_compare_run("crypto", OPT, &r, 0, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, 0, 1e-12));
    CHECK(c.have_best && NEAR(c.vs_best_pct, -10.0, 1e-9));
    /* a saved run (bcmp_compare = saved 1) still drops itself: the newest group is this run, the one before is its last */
    CHECK(bcmp_compare("crypto", OPT, &r, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, -10.0, 1e-9));
    /* not saved, nothing in the file but other values: the same answer as a saved compare of a value not in the file */
    r.v = 95;
    CHECK(bcmp_compare_run("crypto", OPT, &r, 0, &c) == 1);
    CHECK(c.have_last && NEAR(c.vs_last_pct, (95.0 - 90) / 90 * 100, 1e-9));
    CHECK(c.have_best && NEAR(c.vs_best_pct, -5.0, 1e-9));
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    /* first: a scratch home, so nothing below can touch the real ~/.cache/srs */
    snprintf(g_root, sizeof g_root, "%s/bcmp-unit-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (!mkdtemp(g_root)) { perror("mkdtemp"); return 2; }
    setenv("HOME", g_root, 1);
    setenv("XDG_CACHE_HOME", g_root, 1);
    /* the run conditions: a made-up, empty "/" (runcond.c reads /sys and /etc only under it), THP not read */
    snprintf(g_noroot, sizeof g_noroot, "%s/no-root", g_root);
    /* runcond.c takes a test root only under 200 characters (else it reads the real "/"); the trees add up to ~40 */
    if (strlen(g_noroot) + 40 >= 200) { fprintf(stderr, "TMPDIR too long for the made-up roots: %s\n", g_root); return 2; }
    if (mkdir(g_noroot, 0755)) { perror(g_noroot); return 2; }
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", g_noroot, 1);
    unsetenv("SRS_TEST_THP_DIR");
    printf("bench-cmp-unit: scratch %s, flavour \"%s\"\n", g_root, bcmp_flavour());

    t_cmp_last_best();
    t_cmp_lower_better();
    t_cmp_empty();
    t_cmp_malformed_rows();
    t_cmp_no_direction();
    t_cmp_busy_never_best();
    t_cmp_last_busy_marked();
    t_noise_default_until_5();
    t_noise_from_spread();
    t_noise_floor();
    t_options_key_drops_full();
    t_options_differ_no_match();
    t_options_ccd_differs();
    t_ccd_run_skips_legacy();
    t_flavour_differs_no_match();
    t_flavour_token();
    t_legacy_crypto();
    t_legacy_formats();
    t_legacy_after_self_exclusion();
    t_legacy_matches_options_build();
    t_settings_note();
    t_settings_note_no_snapshot();
    t_cells_text();
    t_save_then_compare();
    t_fresh_state_newest_is_run();
    t_save_at_stamp();
    t_two_writers();
    t_two_saves_in_a_row();
    t_home_follows_env();
    t_cond_note();
    t_cond_note_long();
    t_cond_old_rows();
    t_cond_same();
    t_cond_does_not_split_matches();
    t_cond_save_roundtrip();
    t_cond_mixed_file();
    t_settings_note_real_hooks();
    t_legacy_not_valid();
    t_legacy_cachemem_mib();
    t_long_options_key();
    t_unsaved_equal_to_last();
    t_save_busy();   /* last: leaves a busy result behind */

    bcmp_set_hooks(NULL);
    printf("bench-cmp-unit: %d checks, %d failed\n", g_checks, g_fail);
    if (g_fail) { printf("bench-cmp-unit: FAILED\n"); return 1; }
    printf("bench-cmp-unit: ALL OK\n");
    return 0;
}
