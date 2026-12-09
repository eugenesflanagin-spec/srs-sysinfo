/* tests/memtest_profile_unit.c - Memory Test profiles (SRS 4.0, chain B Task 1): the INI reader, the .srsmt format and
 * the five built-in profiles. Parsing only: no memory is tested. Run from the source folder (or give the fixtures folder
 * as the first argument).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include "memtest_profile.h"
#include "memtest_algo.h"          /* mtest_mix64, mtest_fade_wait_s */
#include "bench_cachemem.h"       /* CM_ISA_* */

static int fails, checks;
static const char *fixdir = "tests/memtest_fixtures";
static const char *golden_out;                /* --write-golden DIR: write the summaries instead of comparing */
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_STR(a, b) do { checks++; const char *a_ = (a), *b_ = (b); if (strcmp(a_, b_)) { fails++; \
    printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, a_, b_); } } while (0)
#define CHECK_HAS(h, n) do { checks++; if (!strstr((h), (n))) { fails++; \
    printf("FAIL %s:%d: \"%s\" lacks \"%s\"\n", __FILE__, __LINE__, (h), (n)); } } while (0)

static char *slurp(const char *name, size_t *n)
{
    char path[600]; snprintf(path, sizeof path, "%s/%s", fixdir, name);
    FILE *f = fopen(path, "rb");
    if (!f) { printf("FAIL cannot open %s\n", path); fails++; *n = 0; return NULL; }
    size_t cap = 1 << 16, len = 0; char *b = malloc(cap);
    for (;;) { size_t r = fread(b + len, 1, cap - len, f); len += r; if (len < cap) break; cap *= 2; b = realloc(b, cap); }
    fclose(f); *n = len; return b;
}
/* parse a fixture: returns the parse result; p is only filled on 0 */
static int parse_fix(const char *name, mtest_profile *p, char *why, size_t wn)
{
    size_t n; char *t = slurp(name, &n); if (!t) return -2;
    int r = mtp_parse_srs(t, n, name, p, why, wn); free(t); return r;
}
static int has_note(const mtest_profile *p, const char *s)
{
    for (int i = 0; i < p->nnote; i++) if (!strcmp(p->note[i], s)) return 1;
    return 0;
}
static int seqnum(const mtest_profile *p, int i) { return p->step[p->seq[i]].num; }

static int same_step(const mtest_step *a, const mtest_step *b)
{
    return a->num == b->num && a->test == b->test && a->enabled == b->enabled && a->time_pct == b->time_pct &&
           a->chunk_mb == b->chunk_mb && a->seed == b->seed && a->pattern == b->pattern && a->have_pattern == b->have_pattern &&
           a->rot == b->rot && a->reverse_verify == b->reverse_verify && a->cross == b->cross && a->isa == b->isa &&
           a->shift_k == b->shift_k && a->start_bit == b->start_bit && a->rounds == b->rounds && a->stride_s == b->stride_s &&
           a->wait_s == b->wait_s && !strcmp(a->unavailable, b->unavailable) && !strcmp(a->test_id, b->test_id);
}
static int same_profile(const mtest_profile *a, const mtest_profile *b)
{
    if (a->cycles != b->cycles || a->time_pct != b->time_pct || a->workers != b->workers || a->nstep != b->nstep ||
        a->nseq != b->nseq || a->per_worker_max_mb != b->per_worker_max_mb || a->headroom_mb != b->headroom_mb ||
        a->lock_gran_mb != b->lock_gran_mb || a->lock != b->lock || a->huge != b->huge || strcmp(a->name, b->name) ||
        strcmp(a->author, b->author) || strcmp(a->desc, b->desc)) return 0;
    for (int i = 0; i < a->nstep; i++) if (!same_step(&a->step[i], &b->step[i])) return 0;
    for (int i = 0; i < a->nseq; i++) if (seqnum(a, i) != seqnum(b, i)) return 0;
    return 1;
}

static void t_mtp_standard(void)
{
    mtest_profile *p = calloc(1, sizeof *p);
    CHECK(mtp_builtin("standard", p) == 0);
    CHECK(p->kind == MTK_BUILTIN);
    CHECK(p->nstep == 6); CHECK(p->nseq == 7);
    static const int want[7] = { 1, 2, 3, 4, 5, 1, 0 };
    for (int i = 0; i < 7 && i < p->nseq; i++) CHECK(seqnum(p, i) == want[i]);
    CHECK(p->cycles == 3); CHECK(p->time_pct == 100);
    CHECK(p->step[0].test == MT_FADE && p->step[0].wait_s == 30);
    CHECK(p->step[1].test == MT_RANDOM && p->step[1].chunk_mb == 16);
    CHECK(p->step[2].test == MT_RANDOM_INV && p->step[2].chunk_mb == 32);
    CHECK(p->step[3].test == MT_BLOCK_MOVE && p->step[3].shift_k == 0);
    CHECK(p->step[4].test == MT_WIDE_MOVE);
    CHECK(p->step[5].test == MT_BLOCK_MOVE && p->step[5].shift_k == 512);
    for (int i = 0; i < 6; i++) CHECK(p->step[i].num == i && p->step[i].time_pct == 100);
    CHECK(mtp_runnable(p) == 7);
    CHECK(p->hash != 0 && p->text && p->textlen == strlen(p->text));
    CHECK_STR(p->name, "Standard");
    mtp_free(p);
    CHECK(mtp_builtin("nope", p) == -1);
    /* the fixture copy of Standard is the same profile */
    mtest_profile *q = calloc(1, sizeof *q); char why[256] = "";
    CHECK(parse_fix("ok-standard-copy.srsmt", q, why, sizeof why) == 0);
    CHECK(mtp_builtin("standard", p) == 0);
    CHECK(same_profile(p, q)); CHECK(q->kind == MTK_SRS); CHECK(q->nnote == 0);
    mtp_free(p); mtp_free(q); free(p); free(q);
}

static void t_mtp_builtins_parse(void)
{
    const char *const *ids; int n = mtp_builtin_ids(&ids);
    CHECK(n == 5);
    static const char *const order[5] = { "quick", "light", "standard", "heavy", "extreme" };
    for (int i = 0; i < n && i < 5; i++) CHECK_STR(ids[i], order[i]);
    mtest_profile *p = calloc(1, sizeof *p);
    for (int i = 0; i < n && i < 5; i++) {
        memset(p, 0, sizeof *p);
        CHECK(mtp_builtin(ids[i], p) == 0);
        CHECK(p->nnote == 0); CHECK(p->nstep >= 4); CHECK(p->nseq >= 4);
        CHECK(mtp_runnable(p) == p->nseq);
        int used[MT_NTESTS] = { 0 };
        for (int s = 0; s < p->nseq; s++) used[p->step[p->seq[s]].test]++;
        int all = 1, cross = 0;
        for (int t = 0; t < MT_NTESTS; t++) if (!used[t]) all = 0;
        for (int s = 0; s < p->nstep; s++) if (p->step[s].cross == 1) cross = 1;
        if (!strcmp(ids[i], "heavy") || !strcmp(ids[i], "extreme")) CHECK(all);
        if (!strcmp(ids[i], "extreme")) { CHECK(cross); CHECK(p->cycles == 6 && p->time_pct == 1500); }
        if (!strcmp(ids[i], "heavy")) CHECK(p->cycles == 3 && p->time_pct == 500);
        if (!strcmp(ids[i], "quick") || !strcmp(ids[i], "light")) CHECK(p->cycles == 1 && p->time_pct == 100);
        mtp_free(p);
    }
    free(p);
}

static void t_mtp_roundtrip(void)
{
    const char *const *ids; int n = mtp_builtin_ids(&ids);
    mtest_profile *a = calloc(1, sizeof *a), *b = calloc(1, sizeof *b);
    for (int i = 0; i < n; i++) {
        memset(a, 0, sizeof *a); memset(b, 0, sizeof *b);
        CHECK(mtp_builtin(ids[i], a) == 0);
        char *t = mtp_to_srs(a); CHECK(t != NULL);
        char why[256] = "";
        int r = t ? mtp_parse_srs(t, strlen(t), "roundtrip", b, why, sizeof why) : -1;
        if (r) printf("  roundtrip %s: %s\n", ids[i], why);
        CHECK(r == 0);
        if (!r) { CHECK(same_profile(a, b)); CHECK(b->nnote == 0); mtp_free(b); }
        free(t); mtp_free(a);
    }
    /* an imported-style profile with an unavailable step and odd values survives too */
    CHECK(parse_fix("unknown-test.srsmt", a, (char[256]){ 0 }, 256) == 0);
    char *t = mtp_to_srs(a); CHECK(t != NULL);
    CHECK(t && mtp_parse_srs(t, strlen(t), "rt2", b, (char[256]){ 0 }, 256) == 0);
    CHECK(same_profile(a, b));
    CHECK(mtp_runnable(b) == 1);
    free(t); mtp_free(a); mtp_free(b); free(a); free(b);
}

static void t_mtp_bad_number(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(parse_fix("bad-number.srsmt", p, why, sizeof why) == -1);
    CHECK_STR(why, "Step3 ChunkMB=abc: not a number");
    /* a number with trailing junk is not a number either */
    const char *t = "[Profile]\nSequence=0\n[Step0]\nTest=random\nChunkMB=12x\n";
    CHECK(mtp_parse_srs(t, strlen(t), "x", p, why, sizeof why) == -1);
    CHECK_STR(why, "Step0 ChunkMB=12x: not a number");
    free(p);
}

static void t_mtp_unknown_keys(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(parse_fix("unknown-keys.srsmt", p, why, sizeof why) == 0);
    CHECK(has_note(p, "Profile Foo=1: not used by this SRS version"));
    CHECK(has_note(p, "Step0 Colour=blue: not used by this SRS version"));
    CHECK(p->nnote == 2);
    mtp_free(p);
    /* a duplicate key: the last one wins, and it is noted */
    const char *t = "[Profile]\nCycles=2\nCycles=5\nSequence=0\n[Step0]\nTest=random\n";
    CHECK(mtp_parse_srs(t, strlen(t), "x", p, why, sizeof why) == 0);
    CHECK(p->cycles == 5);
    int dup = 0; for (int i = 0; i < p->nnote; i++) if (strstr(p->note[i], "Cycles") && strstr(p->note[i], "twice")) dup = 1;
    CHECK(dup);
    mtp_free(p);
    /* an unknown section's keys are listed too, and many notes never overflow */
    char *big = malloc(40000); int l = snprintf(big, 40000, "[Profile]\nSequence=0\n[Step0]\nTest=random\n[Extra]\n");
    for (int i = 0; i < 200; i++) l += snprintf(big + l, 40000 - l, "K%d=%d\n", i, i);
    CHECK(mtp_parse_srs(big, l, "x", p, why, sizeof why) == 0);
    CHECK(p->nnote == MTP_MAX_NOTES);
    CHECK(has_note(p, "Extra K0=0: not used by this SRS version"));
    mtp_free(p); free(big); free(p);
}

static void t_mtp_unknown_test(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(parse_fix("unknown-test.srsmt", p, why, sizeof why) == 0);
    CHECK(p->nstep == 2);
    CHECK(p->step[0].unavailable[0] == 0 && p->step[0].test == MT_RANDOM);
    CHECK(p->step[1].unavailable[0] != 0 && p->step[1].test == MT_NONE);
    CHECK_HAS(p->step[1].unavailable, "hammer");
    CHECK(p->nseq == 2); CHECK(mtp_runnable(p) == 1);
    int noted = 0; for (int i = 0; i < p->nnote; i++) if (strstr(p->note[i], "hammer")) noted = 1;
    CHECK(noted);
    mtp_free(p); free(p);
}

static void expect_fail(const char *fix, const char *needle1, const char *needle2)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    int r = parse_fix(fix, p, why, sizeof why);
    if (r != -1) { printf("FAIL %s: expected -1, got %d\n", fix, r); fails++; if (r == 0) mtp_free(p); }
    else { printf("  %s -> %s\n", fix, why); CHECK_HAS(why, needle1); if (needle2) CHECK_HAS(why, needle2); }
    free(p);
}
static void expect_text_fail(const char *text, size_t n, const char *needle)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    int r = mtp_parse_srs(text, n, "mem", p, why, sizeof why);
    if (r != -1) { printf("FAIL: expected -1, got %d\n", r); fails++; if (r == 0) mtp_free(p); }
    else { printf("  -> %s\n", why); CHECK_HAS(why, needle); }
    free(p);
}

static void t_mtp_limits(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    expect_fail("limits-cycles-negative.srsmt", "Cycles=-1", "out of range");
    expect_fail("limits-cycles-negative.srsmt", "(line 4)", NULL);
    expect_fail("limits-cycles-10000.srsmt", "Cycles=10000", "out of range");
    expect_fail("limits-time-zero.srsmt", "Time=0", "out of range");
    expect_fail("limits-workers-big.srsmt", "Workers=1025", "out of range");
    expect_fail("limits-chunk-big.srsmt", "ChunkMB=65537", "out of range");
    expect_fail("limits-wait-zero.srsmt", "Wait=0", "out of range");
    expect_fail("limits-seq-257.srsmt", "256", "line 3");
    expect_fail("limits-step-64.srsmt", "Step64", "0..63");
    expect_fail("limits-seq-missing-step.srsmt", "Step9", "does not exist");
    expect_fail("limits-seed-overflow.srsmt", "Seed=0x1FFFFFFFFFFFFFFFFF", "too large");
    /* the edges themselves are fine */
    CHECK(parse_fix("limits-edges-ok.srsmt", p, why, sizeof why) == 0);
    if (!p->nstep) { printf("  edges: %s\n", why); free(p); return; }
    CHECK(p->cycles == 9999 && p->time_pct == 10000 && p->workers == 1024);
    CHECK(p->step[0].chunk_mb == 65536 && p->step[0].wait_s == 600 && p->step[0].time_pct == 1); mtp_free(p);
    CHECK(parse_fix("limits-seq-256-ok.srsmt", p, why, sizeof why) == 0 && p->nseq == 256);
    mtp_free(p);
    CHECK(parse_fix("limits-bom.srsmt", p, why, sizeof why) == 0 && !strcmp(p->name, "BOM") && p->nnote == 0);
    mtp_free(p);
    /* generated cases */
    static const char nul[] = "[Profile]\nName=a\0b\nSequence=0\n[Step0]\nTest=random\n";
    expect_text_fail(nul, sizeof nul - 1, "not a text file");
    char *line = malloc(6000);
    int l = snprintf(line, 6000, "[Profile]\nSequence=0\nDescription=");
    memset(line + l, 'x', 5000); l += 5000; l += snprintf(line + l, 6000 - l, "\n[Step0]\nTest=random\n");
    expect_text_fail(line, l, "line 3");
    expect_text_fail(line, l, "4096");
    /* exactly 4096 bytes is allowed (a long description is cut, noted) */
    l = snprintf(line, 6000, "[Profile]\nSequence=0\nDescription=");
    memset(line + l, 'y', 4096 - 12); l += 4096 - 12; l += snprintf(line + l, 6000 - l, "\n[Step0]\nTest=random\n");
    CHECK(mtp_parse_srs(line, l, "x", p, why, sizeof why) == 0);
    CHECK(p->nnote >= 1); CHECK(strlen(p->desc) < sizeof p->desc); mtp_free(p);
    free(line);
    size_t big = 300 * 1024; char *b = malloc(big); memset(b, ';', big);
    for (size_t i = 79; i < big; i += 80) b[i] = '\n';
    expect_text_fail(b, big, "256 KiB");
    /* exactly 256 KiB of comments + a valid profile at the front is accepted */
    const char *head = "[Profile]\nSequence=0\n[Step0]\nTest=random\n";
    size_t hl = strlen(head); memcpy(b, head, hl); size_t exact = 256 * 1024;
    CHECK(mtp_parse_srs(b, exact, "x", p, why, sizeof why) == 0); mtp_free(p);
    free(b);
    /* malformed lines name the line */
    expect_text_fail("[Profile\nSequence=0\n", 20, "line 1");
    expect_text_fail("[Profile]\nSequence=0\nbogus line\n", 31, "line 3");
    expect_text_fail("Cycles=1\n[Profile]\n", 19, "line 1");
    expect_text_fail("[Profile]\nFormat=other-9\nSequence=0\n[Step0]\nTest=random\n", 56, "Format");
    expect_text_fail("[Profile]\nName=empty\n", 21, "step");
    free(p);
}

static void t_mtp_crlf_nofinal(void)
{
    size_t n; char *lf = slurp("ok-standard-copy.srsmt", &n);
    char *crlf = malloc(n * 2 + 1); size_t m = 0;
    for (size_t i = 0; i < n; i++) { if (lf[i] == '\n') crlf[m++] = '\r'; crlf[m++] = lf[i]; }
    while (m && (crlf[m - 1] == '\n' || crlf[m - 1] == '\r')) m--;      /* no final newline */
    mtest_profile *a = calloc(1, sizeof *a), *b = calloc(1, sizeof *b); char why[256] = "";
    CHECK(mtp_parse_srs(lf, n, "lf", a, why, sizeof why) == 0);
    CHECK(mtp_parse_srs(crlf, m, "crlf", b, why, sizeof why) == 0);
    CHECK(same_profile(a, b)); CHECK(b->nnote == 0);
    mtp_free(a); mtp_free(b); free(a); free(b); free(lf); free(crlf);
    /* junk after a section name is ignored and noted; ';' after whitespace is a comment, '#' only at line start */
    mtest_profile *p = calloc(1, sizeof *p);
    const char *t = "# top\n[Profile] junk\nName=A;B  ; comment\nSequence=0\n  ; indented\n[Step0]\nTest = random\nSeed = 7 ;x\n";
    CHECK(mtp_parse_srs(t, strlen(t), "x", p, why, sizeof why) == 0);
    CHECK_STR(p->name, "A;B"); CHECK(p->step[0].test == MT_RANDOM && p->step[0].seed == 7);
    CHECK(has_note(p, "line 2: junk after section name"));
    mtp_free(p); free(p);
}


/* ---------------------------------------------------------------- Task 2: reader strictness, TM5 import, lists */

static char *rd_log; static size_t rd_n;
static int rd_cb(void *ud, int what, int line, const char *sec, const char *key, const char *val)
{
    (void)ud;
    char b[400];
    if (what == MTI_SECTION) snprintf(b, sizeof b, "S[%s]@%d;", sec, line);
    else if (what == MTI_KEY) snprintf(b, sizeof b, "K[%s]%s=%s@%d;", sec, key, val, line);
    else snprintf(b, sizeof b, "N[%s]%s@%d;", sec ? sec : "-", val, line);
    rd_log = realloc(rd_log, rd_n + strlen(b) + 1); memcpy(rd_log + rd_n, b, strlen(b) + 1); rd_n += strlen(b);
    return 0;
}
static int rd_run(int lenient, const char *t, size_t n, char *why, size_t wn)
{
    free(rd_log); rd_log = NULL; rd_n = 0; rd_log = strdup("");
    return lenient ? mtini_read_lenient(t, n, rd_cb, NULL, why, wn) : mtini_read(t, n, rd_cb, NULL, why, wn);
}
static void t_mtini_strict_lenient(void)
{
    char why[256];
    struct { const char *text, *msg; } bad[] = {
        { "[S]\nA=1\n[Bad\nB=2\n", "line 3: section name has no closing ]" },
        { "[S]\nA=1\nbogus line\nB=2\n", "line 3: not a Key=Value line" },
        { "[S]\nA=1\n=5\nB=2\n", "line 3: empty key before '='" },
        { "[S]\nA=1\n[ ]\nB=2\n", "line 3: empty section name" },
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        why[0] = 0;
        CHECK(rd_run(0, bad[i].text, strlen(bad[i].text), why, sizeof why) == -1);        /* strict: exactly today's */
        CHECK_STR(why, bad[i].msg);
        why[0] = 0;
        CHECK(rd_run(1, bad[i].text, strlen(bad[i].text), why, sizeof why) == 0);         /* lenient: noted, goes on */
        char want[200]; snprintf(want, sizeof want, "N[%s]%s, skipped@3;", i == 0 || i == 3 ? "?" : "S", bad[i].msg);
        CHECK_HAS(rd_log, want);
        CHECK_HAS(rd_log, "K[S]A=1@2;");
        if (i == 0 || i == 3) CHECK_HAS(rd_log, "K[?]B=2@4;");          /* after a skipped section line: not the old section */
        else CHECK_HAS(rd_log, "K[S]B=2@4;");
    }
    /* before any section the note says so (section ""); keys there still arrive */
    const char *t = "Header line\ne-mail=x\n[S]\nA=1\n";
    CHECK(rd_run(1, t, strlen(t), why, sizeof why) == 0);
    CHECK_HAS(rd_log, "N[]line 1: not a Key=Value line, skipped@1;"); CHECK_HAS(rd_log, "K[]e-mail=x@2;");
    CHECK(rd_run(0, t, strlen(t), why, sizeof why) == -1); CHECK_STR(why, "line 1: not a Key=Value line");
    /* the hard errors stay hard in both modes */
    static const char nul[] = "[S]\nA=1\0\n";
    CHECK(rd_run(1, nul, sizeof nul - 1, why, sizeof why) == -1); CHECK_HAS(why, "NUL byte");
    char *line = malloc(5100); memset(line, 'x', 5099); line[5099] = 0; memcpy(line, "[S]\nA=", 6); line[5000] = '\n';
    CHECK(rd_run(1, line, 5001, why, sizeof why) == -1); CHECK_HAS(why, "line 2: longer than 4096");
    free(line);
    /* the .srsmt parser itself stays strict; the TM5 parser does not (below) */
    mtest_profile *p = calloc(1, sizeof *p);
    const char *srs = "[Profile]\nSequence=0\nbogus\n[Step0]\nTest=random\n";
    CHECK(mtp_parse_srs(srs, strlen(srs), "x", p, why, sizeof why) == -1); CHECK_STR(why, "line 3: not a Key=Value line");
    free(p); free(rd_log); rd_log = NULL;
}

static const mtest_step *stp(const mtest_profile *p, int num)
{
    for (int i = 0; i < p->nstep; i++) if (p->step[i].num == num) return &p->step[i];
    return NULL;
}
static int parse_tm5_fix(const char *name, mtest_profile *p, char *why, size_t wn)
{
    size_t n; char *t = slurp(name, &n); if (!t) return -2;
    char path[600]; snprintf(path, sizeof path, "%s/%s", fixdir, name);
    int r = mtp_parse_tm5(t, n, path, p, why, wn); free(t); return r;
}
static char *tm5_text(int tests, const char *seq, const char *globals, const char *testsecs)
{
    char *b = malloc(20000);
    snprintf(b, 20000, "Memory Test config file v0.02\n\n[Main Section]\nConfig Name=Inline\nConfig Author=srs-tests\nCores=2\n"
             "Tests=%d\nTime (%%)=100\nCycles=1\nTest Sequence=%s\n\n[Global Memory Setup]\n%s\n\n%s", tests, seq, globals, testsecs);
    return b;
}
static int parse_inline(const char *t, mtest_profile *p, char *why, size_t wn) { return mtp_parse_tm5(t, strlen(t), "inline.cfg", p, why, wn); }

static void t_tm5_quirks(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(parse_tm5_fix("tm5-quirks.cfg", p, why, sizeof why) == 0);
    if (!p->nstep) { printf("  quirks: %s\n", why); free(p); return; }
    CHECK(p->kind == MTK_TM5);
    CHECK_STR(p->name, "Fixture Quirks @srs-tests (TM5 file tm5-quirks.cfg)");
    static const int want[5] = { 2, 1, 3, 1, 0 };
    CHECK(p->nseq == 5);
    for (int i = 0; i < 5 && i < p->nseq; i++) CHECK(seqnum(p, i) == want[i]);
    CHECK(has_note(p, "Sequence entries 9, 7 skipped: this profile defines tests 0-4 only"));
    CHECK(has_note(p, "Sequence entry 4 skipped: Test4 has Enable=0"));
    int junk = 0; for (int i = 0; i < p->nnote; i++) if (strstr(p->note[i], "junk after section name")) junk = 1;
    CHECK(junk);
    CHECK(p->workers == 4); CHECK(p->time_pct == 300); CHECK(p->cycles == 2);
    CHECK(p->per_worker_max_mb == 512); CHECK(p->headroom_mb == 1024); CHECK(p->lock_gran_mb == 16);
    for (int i = 0; i < p->nstep; i++) CHECK(p->step[i].mapping == MTM_APPROX);
    CHECK(mtp_runnable(p) == 5);
    CHECK(p->text && p->textlen > 0 && p->hash != 0);
    const mtest_step *t3 = stp(p, 3);
    CHECK(t3 && t3->test == MT_WIDE_MOVE && t3->shift_k == 7 && t3->isa == CM_ISA_AUTO);
    const mtest_step *t4 = stp(p, 4);
    CHECK(t4 && t4->test == MT_BLOCK_MOVE && t4->enabled == 0 && t4->shift_k == 3);
    mtp_free(p); free(p);
}

static void t_tm5_pattern_rule(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(parse_tm5_fix("tm5-quirks.cfg", p, why, sizeof why) == 0);
    const mtest_step *t = stp(p, 2);
    CHECK(t != NULL);
    if (t) {
        CHECK(t->test == MT_PATTERN); CHECK(t->pattern == 0x00FF00FF0F0F0F0FULL && t->have_pattern);
        CHECK(t->rot == 44); CHECK(t->reverse_verify == 1); CHECK(t->chunk_mb == 2);
    }
    mtp_free(p); free(p);
}

static void t_tm5_random_seed(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(parse_tm5_fix("tm5-quirks.cfg", p, why, sizeof why) == 0);
    const mtest_step *t = stp(p, 1);
    CHECK(t != NULL);
    if (t) {
        CHECK(t->test == MT_RANDOM); CHECK(t->seed == (mtest_mix64(0x89ABCDEFULL) ^ 0x1234ULL)); CHECK(t->chunk_mb == 8);
        CHECK(t->rot == 0 && t->reverse_verify == 0);
    }
    mtp_free(p);
    /* both params 0: the seed comes from the test number; Par 256+ = reverse verify, low 6 bits = rotation */
    char *x = tm5_text(4, "3", "", "[Test3]\nEnable=1\nTime (%)=100\nFunction=SimpleTest\nPattern Mode=1\nPattern Param0=0\nPattern Param1=0\n"
                                   "Parameter=257\nTest Block Size (Mb)=0\n");
    CHECK(parse_inline(x, p, why, sizeof why) == 0);
    t = stp(p, 3);
    CHECK(t && t->test == MT_RANDOM && t->seed == mtest_mix64(0x544D35ULL ^ 3) && t->rot == 1 && t->reverse_verify == 1);
    mtp_free(p); free(x);
    /* a full 64-bit P1 is the seed input (the pattern rule's 32-bit cut does not apply) */
    x = tm5_text(1, "0", "", "[Test0]\nFunction=SimpleTest\nPattern Mode=1\nPattern Param0=0x5\nPattern Param1=0x1F00000001\n");
    CHECK(parse_inline(x, p, why, sizeof why) == 0);
    t = stp(p, 0);
    CHECK(t && t->seed == (mtest_mix64(0x1F00000001ULL) ^ 5ULL));
    mtp_free(p); free(x); free(p);
}

static void t_tm5_wide_hex(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(parse_tm5_fix("tm5-wide-hex.cfg", p, why, sizeof why) == 0);
    const mtest_step *t = stp(p, 0);
    CHECK(t != NULL);
    if (t) { CHECK(t->test == MT_PATTERN); CHECK(t->pattern == 0x0000000100000002ULL); CHECK_HAS(t->src_line, "0x1F00000001"); }
    int up = 0; for (int i = 0; i < p->nnote; i++) if (strstr(p->note[i], "upper bits not used")) up = 1;
    CHECK(up);
    CHECK(has_note(p, "Tests 1-3 are defined but not in the sequence.") == 0);   /* 1 is in the sequence */
    CHECK(has_note(p, "Tests 2-3 are defined but not in the sequence."));
    mtp_free(p); free(p);
}

static void t_tm5_zero_params(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(parse_tm5_fix("tm5-zero-params.cfg", p, why, sizeof why) == 0);
    const mtest_step *t = stp(p, 0);
    CHECK(t != NULL);
    if (t) { CHECK(t->test == MT_MOVING_INV); CHECK(t->rot == 2); CHECK(t->chunk_mb == 4); CHECK(t->reverse_verify == 0); }
    mtp_free(p); free(p);
}

static void t_tm5_refresh(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(parse_tm5_fix("tm5-quirks.cfg", p, why, sizeof why) == 0);
    const mtest_step *t = stp(p, 0);
    CHECK(t != NULL);
    if (t) {
        CHECK(t->test == MT_FADE); CHECK(t->wait_s == 60); CHECK(t->time_pct == 50); CHECK(mtest_fade_wait_s(t) == 30);
        CHECK(t->have_pattern && t->pattern == 0x5555555555555555ULL);
        mtest_step c = *t; c.time_pct = 2000; CHECK(mtest_fade_wait_s(&c) == 600);
    }
    char sum[8192]; int w = mtp_summary(p, 16, "AVX-512", sum, sizeof sum);
    CHECK(w == (int)strlen(sum)); CHECK_HAS(sum, "Refresh hold, 2 x 30 s");
    mtp_free(p); free(p);
}

static void t_tm5_unknown_fn(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(parse_tm5_fix("tm5-unknown-fn.cfg", p, why, sizeof why) == 0);
    const mtest_step *t = stp(p, 0);
    CHECK(t != NULL);
    if (t) { CHECK_STR(t->unavailable, "TM5 test 'FooTest' has no SRS version - skipped"); CHECK(t->test == MT_NONE); }
    CHECK(p->nseq == 3); CHECK(mtp_runnable(p) == 1);                    /* 0,1,0: only Test1 can run */
    const mtest_step *u = stp(p, 1);
    CHECK(u && u->test == MT_RANDOM_INV && u->seed == (mtest_mix64(0) ^ 0x77ULL) && u->rot == 2 && u->chunk_mb == 1);
    CHECK(p->per_worker_max_mb == 0); CHECK(p->lock_gran_mb == 1024); CHECK(p->headroom_mb == 4096);
    int clamp = 0; for (int i = 0; i < p->nnote; i++) if (strstr(p->note[i], "Lock Memory Granularity") && strstr(p->note[i], "1024")) clamp = 1;
    CHECK(clamp);
    mtp_free(p); free(p);
}

static const char *const golden_fix[] = { "tm5-quirks", "tm5-wide-hex", "tm5-unknown-fn", "tm5-zero-params" };
static void t_tm5_golden(void)
{
    for (size_t i = 0; i < sizeof golden_fix / sizeof *golden_fix; i++) {
        char cfg[80], gold[80], why[256] = "", sum[16384];
        snprintf(cfg, sizeof cfg, "%s.cfg", golden_fix[i]); snprintf(gold, sizeof gold, "%s.golden", golden_fix[i]);
        mtest_profile *p = calloc(1, sizeof *p);
        CHECK(parse_tm5_fix(cfg, p, why, sizeof why) == 0);
        if (!p->nstep) { free(p); continue; }
        int w = mtp_summary(p, 16, "AVX-512", sum, sizeof sum);
        CHECK(w == (int)strlen(sum));
        if (golden_out) {
            char path[700]; snprintf(path, sizeof path, "%s/%s", golden_out, gold);
            FILE *f = fopen(path, "wb"); if (f) { fwrite(sum, 1, strlen(sum), f); fclose(f); }
        } else {
            size_t gn; char *g = slurp(gold, &gn);
            if (g) {
                CHECK(gn == strlen(sum) && !memcmp(g, sum, gn));
                if (gn != strlen(sum) || memcmp(g, sum, gn)) printf("--- %s expected\n%.*s\n--- got\n%s\n---\n", gold, (int)gn, g, sum);
            }
            free(g);
        }
        mtp_free(p); free(p);
    }
}

static void expect_tm5_fail(const char *fix, const char *needle)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    int r = parse_tm5_fix(fix, p, why, sizeof why);
    if (r != -1) { printf("FAIL %s: expected -1, got %d\n", fix, r); fails++; if (r == 0) mtp_free(p); }
    else { printf("  %s -> %s\n", fix, why); CHECK_HAS(why, needle); }
    free(p);
}
static void t_tm5_limits(void)
{
    expect_tm5_fail("tm5-limits-tests-100000.cfg", "Tests=100000");
    expect_tm5_fail("tm5-limits-tests-100000.cfg", "out of range (1..64)");
    expect_tm5_fail("tm5-limits-seq-10000.cfg", "line 13: longer than 4096 bytes");     /* 10 000 entries on one line: the line limit stops it first */
    expect_tm5_fail("tm5-limits-nul.cfg", "not a text file");
    expect_tm5_fail("tm5-limits-longline.cfg", "longer than 4096 bytes");
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    char *big = malloc(1 << 20); memset(big, 'x', 1 << 20); memcpy(big, "Memory Test config file v0.02\n[Main Section]\nX=", 45);
    CHECK(mtp_parse_tm5(big, 1 << 20, "big.cfg", p, why, sizeof why) == -1); CHECK_HAS(why, "256 KiB"); free(big);
    /* 257 entries fit in a line (and the limit is the profile's own: 256) */
    { char seq[1200] = ""; for (int i = 0; i < 257; i++) strcat(seq, i ? ",0" : "0");
      char *y = tm5_text(1, seq, "", "[Test0]\nFunction=MirrorMove\n");
      CHECK(parse_inline(y, p, why, sizeof why) == -1); CHECK_HAS(why, "more than 256 entries"); free(y);
      seq[strlen(seq) - 2] = 0;
      y = tm5_text(1, seq, "", "[Test0]\nFunction=MirrorMove\n");
      CHECK(parse_inline(y, p, why, sizeof why) == 0 && p->nseq == 256); mtp_free(p); free(y); }
    /* not a TM5 file at all */
    CHECK(mtp_parse_tm5("[Profile]\nName=x\n", 17, "x.cfg", p, why, sizeof why) == -1); CHECK_HAS(why, "Memory Test config file");
    /* bad numbers name key, value and line; nothing to free after an error */
    char *x = tm5_text(1, "0", "", "[Test0]\nFunction=MirrorMove\nParameter=zz\n");
    CHECK(parse_inline(x, p, why, sizeof why) == -1); CHECK_HAS(why, "Parameter=zz"); CHECK_HAS(why, "not a number"); free(x);
    x = tm5_text(1, "0", "", "[Test0]\nFunction=MirrorMove\nParameter=0x1FFFFFFFFFFFFFFFFF\n");
    CHECK(parse_inline(x, p, why, sizeof why) == -1); CHECK_HAS(why, "too large"); free(x);
    x = tm5_text(1, "0", "", "[Test0]\nFunction=MirrorMove\nParameter=-3\n");
    CHECK(parse_inline(x, p, why, sizeof why) == -1); CHECK_HAS(why, "Parameter=-3"); free(x);
    x = tm5_text(1, "0", "", "[Test0]\nFunction=MirrorMove\nTime (%)=0\n");
    CHECK(parse_inline(x, p, why, sizeof why) == -1); CHECK_HAS(why, "out of range"); free(x);
    x = tm5_text(0, "0", "", "[Test0]\nFunction=MirrorMove\n");
    CHECK(parse_inline(x, p, why, sizeof why) == -1); CHECK_HAS(why, "Tests=0"); free(x);
    x = tm5_text(1, "0", "", "");
    CHECK(parse_inline(x, p, why, sizeof why) == -1); CHECK_HAS(why, "no [Test"); free(x);
    x = tm5_text(1, "0,x", "", "[Test0]\nFunction=MirrorMove\n");
    CHECK(parse_inline(x, p, why, sizeof why) == -1); CHECK_HAS(why, "Test Sequence"); free(x);
    /* clamps with a note: a huge shift, a granularity of 0 */
    x = tm5_text(1, "0", "Lock Memory Granularity (Mb)=0", "[Test0]\nFunction=MirrorMove\nParameter=0xFFFFFFFFFF\n");
    CHECK(parse_inline(x, p, why, sizeof why) == 0);
    CHECK(p->step[0].shift_k == (1L << 30)); CHECK(p->lock_gran_mb == 1);
    int a = 0, b = 0;
    for (int i = 0; i < p->nnote; i++) { if (strstr(p->note[i], "Parameter=0xFFFFFFFFFF")) a = 1; if (strstr(p->note[i], "kept within 1..1024")) b = 1; }
    CHECK(a); CHECK(b);
    mtp_free(p); free(x);
    /* a missing sequence runs every enabled test once; an unsupported pattern mode is "no SRS version" */
    x = tm5_text(2, "", "", "[Test0]\nFunction=SimpleTest\nPattern Mode=7\n[Test1]\nFunction=MirrorMove\nParameter=1\n");
    CHECK(parse_inline(x, p, why, sizeof why) == 0);
    CHECK(p->nseq == 2 && mtp_runnable(p) == 1); CHECK_HAS(p->step[0].unavailable, "no SRS version");
    mtp_free(p); free(x); free(p);
}

static void t_tm5_lenient(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    char *x = tm5_text(2, "0,1", "Capable=0\nstray words here",
        "[Test0]\nFunction=MirrorMove\nParameter=5\nnot a setting\n[Test1\nParameter=99\nFunction=MirrorMove\n[]\n=3\n");
    CHECK(parse_inline(x, p, why, sizeof why) == 0);
    if (p->nstep) {
        const mtest_step *t0 = stp(p, 0);
        CHECK(t0 && t0->shift_k == 5);                              /* the keys after the broken [Test1 did not leak into Test0 */
        CHECK(stp(p, 1) == NULL);                                   /* ... and Test1 never existed */
        int n1 = 0, n2 = 0, n3 = 0, n4 = 0;
        for (int i = 0; i < p->nnote; i++) {
            if (strstr(p->note[i], ": not a Key=Value line, skipped") && strstr(p->note[i], "line ")) n1++;
            if (strstr(p->note[i], "section name has no closing ]")) n2++;
            if (strstr(p->note[i], "empty section name")) n3++;
            if (strstr(p->note[i], "empty key before")) n4++;
        }
        CHECK(n1 == 2); CHECK(n2 == 1); CHECK(n3 == 1); CHECK(n4 == 1);
    }
    mtp_free(p); free(x); free(p);
}

static void write_file(const char *path, const char *text) { FILE *f = fopen(path, "wb"); if (f) { fputs(text, f); fclose(f); } }
static void t_mtp_load_detect(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "", path[700];
    snprintf(path, sizeof path, "%s/detect-as-srs.cfg", fixdir);
    CHECK(mtp_load(path, p, why, sizeof why) == 0); CHECK(p->kind == MTK_SRS); CHECK(p->nstep == 2); mtp_free(p);
    snprintf(path, sizeof path, "%s/detect-as-tm5.srsmt", fixdir);
    CHECK(mtp_load(path, p, why, sizeof why) == 0); CHECK(p->kind == MTK_TM5);
    CHECK_STR(p->name, "Fixture Zero Params @srs-tests (TM5 file detect-as-tm5.srsmt)"); mtp_free(p);
    snprintf(path, sizeof path, "%s/ok-standard-copy.srsmt", fixdir);
    CHECK(mtp_load(path, p, why, sizeof why) == 0); CHECK(p->kind == MTK_SRS); CHECK_STR(p->source, path); mtp_free(p);
    snprintf(path, sizeof path, "%s/no-such-file.srsmt", fixdir);
    CHECK(mtp_load(path, p, why, sizeof why) == -1); CHECK_HAS(why, "cannot open");
    snprintf(path, sizeof path, "%s/limits-cycles-negative.srsmt", fixdir);
    CHECK(mtp_load(path, p, why, sizeof why) == -1); CHECK_HAS(why, "Cycles=-1");
    /* a file over the limit is refused without reading it all */
    char tmp[] = "/tmp/srs-mtp-load-XXXXXX"; int fd = mkstemp(tmp);
    if (fd >= 0) {
        close(fd); FILE *f = fopen(tmp, "wb"); char blk[4096]; memset(blk, ';', sizeof blk);
        for (int i = 0; i < 70; i++) fwrite(blk, 1, sizeof blk, f);
        fclose(f);
        CHECK(mtp_load(tmp, p, why, sizeof why) == -1); CHECK_HAS(why, "256 KiB");
        unlink(tmp);
    }
    free(p);
}

static void t_mtp_recent(void)
{
    char dir[] = "/tmp/srs-mtp-recent-XXXXXX";
    if (!mkdtemp(dir)) { printf("FAIL mkdtemp\n"); fails++; return; }
    char (*list)[512] = calloc(16, 512); char path[16][512]; int n = 0;
    for (int i = 0; i < 12; i++) { snprintf(path[i], 512, "%s/p%d.cfg", dir, i); write_file(path[i], "x"); n = mtp_recent_push(list, n, 10, path[i]); }
    CHECK(n == 10);
    for (int i = 0; i < n; i++) { CHECK_STR(list[i], path[11 - i]); }
    n = mtp_recent_push(list, n, 10, path[0]);                              /* not in the list: pushes the oldest out */
    CHECK(n == 10); CHECK_STR(list[0], path[0]); CHECK_STR(list[1], path[11]); CHECK_STR(list[9], path[3]);
    n = mtp_recent_push(list, n, 10, path[9]);                              /* in the list: moves to the front, no duplicate */
    CHECK(n == 10); CHECK_STR(list[0], path[9]); CHECK_STR(list[1], path[0]); CHECK_STR(list[2], path[11]);
    int dup = 0; for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (!strcmp(list[i], list[j])) dup = 1;
    CHECK(!dup);
    unlink(path[11]);                                                       /* a deleted file is dropped by prune */
    n = mtp_recent_prune(list, n);
    CHECK(n == 9); for (int i = 0; i < n; i++) CHECK(strcmp(list[i], path[11]) != 0);
    CHECK_STR(list[0], path[9]); CHECK_STR(list[1], path[0]); CHECK_STR(list[2], path[10]);
    char longp[700]; memset(longp, 'a', 600); longp[0] = '/'; longp[600] = 0;      /* too long for a slot: ignored */
    CHECK(mtp_recent_push(list, n, 10, longp) == n); CHECK(mtp_recent_push(list, n, 10, "") == n);
    for (int i = 0; i < 12; i++) unlink(path[i]);
    rmdir(dir); free(list);
}

static void t_mtp_user_dir(void)
{
    char base[] = "/tmp/srs-mtp-user-XXXXXX";
    if (!mkdtemp(base)) { printf("FAIL mkdtemp\n"); fails++; return; }
    char b[512], want[600];
    setenv("XDG_CONFIG_HOME", base, 1);
    snprintf(want, sizeof want, "%s/srs/memtest", base);
    CHECK(mtp_user_dir(b, sizeof b, 0) == 0); CHECK_STR(b, want);
    struct stat st; CHECK(stat(want, &st) != 0);                           /* mk = 0 creates nothing */
    CHECK(mtp_user_dir(b, sizeof b, 1) == 0);
    CHECK(stat(want, &st) == 0 && S_ISDIR(st.st_mode) && (st.st_mode & 0777) == 0700);
    char p1[700], p2[700], p3[700];
    snprintf(p1, sizeof p1, "%s/b.srsmt", want); snprintf(p2, sizeof p2, "%s/a.srsmt", want); snprintf(p3, sizeof p3, "%s/notes.txt", want);
    write_file(p1, "x"); write_file(p2, "x"); write_file(p3, "x");
    char (*l)[512] = calloc(8, 512);
    CHECK(mtp_user_list(l, 8) == 2); CHECK_STR(l[0], p2); CHECK_STR(l[1], p1);
    CHECK(mtp_user_list(l, 1) == 1);
    unlink(p1); unlink(p2); unlink(p3); rmdir(want);
    char tmp[700]; snprintf(tmp, sizeof tmp, "%s/srs", base); rmdir(tmp);
    CHECK(mtp_user_list(l, 8) == 0);                                        /* no folder: empty, not an error */
    /* without XDG_CONFIG_HOME: ~/.config/srs/memtest; a relative XDG value is ignored (the spec says absolute) */
    char *oldhome = getenv("HOME") ? strdup(getenv("HOME")) : NULL;
    setenv("HOME", base, 1); unsetenv("XDG_CONFIG_HOME");
    snprintf(want, sizeof want, "%s/.config/srs/memtest", base);
    CHECK(mtp_user_dir(b, sizeof b, 0) == 0); CHECK_STR(b, want);
    setenv("XDG_CONFIG_HOME", "relative/dir", 1);
    CHECK(mtp_user_dir(b, sizeof b, 0) == 0); CHECK_STR(b, want);
    char tiny[8]; CHECK(mtp_user_dir(tiny, sizeof tiny, 0) == -1);          /* too small: refuses, never cuts */
    unsetenv("XDG_CONFIG_HOME");
    if (oldhome) { setenv("HOME", oldhome, 1); free(oldhome); }
    rmdir(base); free(l);
}

static void t_mtp_roundtrip_unavailable(void)
{
    /* Task 1 review: a step with no Test= line writes none (not "Test=none"); an unknown id comes back as written */
    const char *t = "[Profile]\nName=RT\nSequence=0,1,2\n[Step0]\nTest=random\n[Step1]\nChunkMB=4\n[Step2]\nTest=Hammer-9\n";
    mtest_profile *a = calloc(1, sizeof *a), *b = calloc(1, sizeof *b); char why[256] = "";
    CHECK(mtp_parse_srs(t, strlen(t), "x", a, why, sizeof why) == 0);
    CHECK(a->step[1].test == MT_NONE && a->step[1].test_id[0] == 0 && a->step[1].unavailable[0] != 0);
    CHECK_STR(a->step[2].test_id, "Hammer-9");
    char *o = mtp_to_srs(a); CHECK(o != NULL);
    if (o) {
        CHECK(!strstr(o, "Test=none"));
        int lines = 0; for (const char *q = o; (q = strstr(q, "\nTest=")); q++) lines++;
        CHECK(lines == 2);                                                  /* Step0 and Step2 only */
        CHECK(strstr(o, "Test=Hammer-9") != NULL);
        CHECK(mtp_parse_srs(o, strlen(o), "x", b, why, sizeof why) == 0);
        CHECK(same_profile(a, b));
        CHECK(b->step[1].test_id[0] == 0 && !strcmp(b->step[1].unavailable, a->step[1].unavailable));
        char *o2 = mtp_to_srs(b); CHECK(o2 && !strcmp(o, o2)); free(o2);     /* and the text itself is stable */
        mtp_free(b);
    }
    free(o); mtp_free(a); free(a); free(b);
}

static void t_mtp_oversize_srs(void)
{
    /* the size limit is checked before anything is allocated or hashed: nothing is left in p */
    size_t n = MTP_MAX_FILE + 1; char *b = malloc(n); memset(b, ';', n);
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "";
    CHECK(mtp_parse_srs(b, n, "x", p, why, sizeof why) == -1); CHECK_HAS(why, "256 KiB");
    CHECK(p->text == NULL && p->hash == 0 && p->textlen == 0 && p->nstep == 0);
    free(p); free(b);
}

/* Carried from Task 2's review (Task 3): one check per item. Item 1 (the mtest_mix64 / mtest_fade_wait_s stand-ins gone)
 * is the link itself: this program links memtest_algo.c, and a second copy would be a duplicate symbol. */
static int sheet(mtest_profile *p, char *sum, size_t n) { return mtp_summary(p, 16, "AVX-512", sum, n); }
static void t_tm5_carried(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "", sum[16384];
    CHECK(mtest_mix64(1) == 0xB456BCFC34C2CB2CULL);                       /* (1) the real one, from memtest_algo.c */
    /* (2) the window note is neutral at parse time; the RAM-aware warning is the precheck's (Task 5) */
    CHECK(parse_tm5_fix("tm5-quirks.cfg", p, why, sizeof why) == 0);
    sheet(p, sum, sizeof sum);
    CHECK_HAS(sum, " This profile limits memory per worker (512 MB); SRS checks against your RAM before the start.\n");
    CHECK(!strstr(sum, "Less memory tested")); CHECK(!strstr(sum, "Heavy or Extreme"));
    mtp_free(p);
    /* (5) a TM5 test with no SRS version: the exact wording, once, no second "skipped" */
    CHECK(parse_tm5_fix("tm5-unknown-fn.cfg", p, why, sizeof why) == 0);
    sheet(p, sum, sizeof sum);
    CHECK_HAS(sum, "-> TM5 test 'FooTest' has no SRS version - skipped\n");
    CHECK(!strstr(sum, "not available")); CHECK(!strstr(sum, "skipped  "));
    mtp_free(p);
    /* (3) absent Pattern Param0 / Param1 / Parameter show 0 in the as-written column */
    char *x = tm5_text(2, "0,1", "", "[Test0]\nFunction=SimpleTest\nPattern Mode=1\n[Test1]\nFunction=MirrorMove\n");
    CHECK(parse_inline(x, p, why, sizeof why) == 0);
    const mtest_step *t = stp(p, 0);
    CHECK(t && !strcmp(t->src_line, "SimpleTest PM 1, P0 0, P1 0, Par 0, whole area"));
    if (t) printf("  absent keys: %s\n", t->src_line);
    t = stp(p, 1);
    CHECK(t && !strcmp(t->src_line, "MirrorMove, Parameter 0"));
    mtp_free(p); free(x);
    /* (4) near-duplicate steps: random and random-inv steps with different seeds are not near-duplicates */
    static const char *const two[] = {
        "[Test0]\nFunction=SimpleTest\nPattern Mode=1\nPattern Param0=1\nTest Block Size (Mb)=4\n"
        "[Test1]\nFunction=SimpleTest\nPattern Mode=1\nPattern Param0=2\nTest Block Size (Mb)=8\n",
        "[Test0]\nFunction=SimpleTest\nPattern Mode=2\nPattern Param0=1\nTest Block Size (Mb)=4\n"
        "[Test1]\nFunction=SimpleTest\nPattern Mode=2\nPattern Param0=2\nTest Block Size (Mb)=8\n" };
    for (int i = 0; i < 2; i++) {
        x = tm5_text(2, "0,1", "", two[i]);
        CHECK(parse_inline(x, p, why, sizeof why) == 0);
        sheet(p, sum, sizeof sum);
        CHECK(!strstr(sum, "Several steps differ only"));
        mtp_free(p); free(x);
        char *same = strdup(two[i]); char *q = strstr(same, "Param0=2"); q[7] = '1';     /* the same seed: near-duplicates */
        x = tm5_text(2, "0,1", "", same);
        CHECK(parse_inline(x, p, why, sizeof why) == 0);
        sheet(p, sum, sizeof sum);
        CHECK_HAS(sum, "Several steps differ only in rotation or chunk size.");
        mtp_free(p); free(x); free(same);
    }
    /* (6) lists and names cut for length end with "..." */
    static const char *const nm = "A configuration name that is much longer than sixty characters, to be cut",
                             *au = "an author name longer than thirty characters",
                             *fn = "a-file-name-that-is-longer-than-forty-characters-for-sure.cfg";
    char big[4000], seq[400], exp[200]; size_t l = 0;
    l += (size_t)snprintf(seq + l, sizeof seq - l, "0");
    for (int i = 10; i < 70; i++) l += (size_t)snprintf(seq + l, sizeof seq - l, ",%d", i);
    snprintf(big, sizeof big, "Memory Test config file v0.02\n[Main Section]\nConfig Name=%s\nConfig Author=%s\nTests=1\n"
             "Test Sequence=%s\n[Test0]\nFunction=%s\n", nm, au, seq,
             "AnUnknownFunctionNameThatIsLongerThanFiftyCharactersSoItIsCutShort");
    snprintf(exp, sizeof exp, "/x/%s", fn);
    CHECK(mtp_parse_tm5(big, strlen(big), exp, p, why, sizeof why) == 0);
    printf("  cut name: %s\n", p->name);
    snprintf(exp, sizeof exp, "%.60s... @%.30s... (TM5 file %.40s...)", nm, au, fn);
    CHECK(!strcmp(p->name, exp));
    int cut = 0;
    for (int i = 0; i < p->nnote; i++) if (strstr(p->note[i], "Sequence entries 10, 11") && strstr(p->note[i], "...")) cut = 1;
    CHECK(cut);
    t = stp(p, 0);
    CHECK(t && strstr(t->unavailable, "...' has no SRS version - skipped"));
    if (t) printf("  cut test: %s\n", t->unavailable);
    mtp_free(p); free(p);
}

/* Fix round 1 (Task 3): the cut sites t_tm5_carried does not reach, UTF-8 safe cuts, the fade Wait default */
static int utf8_ok(const char *s)
{
    const unsigned char *u = (const unsigned char *)s;
    while (*u) {
        int n = *u < 0x80 ? 0 : (*u & 0xE0) == 0xC0 ? 1 : (*u & 0xF0) == 0xE0 ? 2 : (*u & 0xF8) == 0xF0 ? 3 : -1;
        if (n < 0) return 0;
        u++;
        for (int i = 0; i < n; i++, u++) if ((*u & 0xC0) != 0x80) return 0;
    }
    return 1;
}
static int ends_with(const char *s, const char *e) { size_t a = strlen(s), b = strlen(e); return a >= b && !strcmp(s + a - b, e); }
static void t_mtp_cut_sites(void)
{
    mtest_profile *p = calloc(1, sizeof *p); char why[256] = "", big[8000];
    /* mtp_ranges: whole and cut */
    unsigned char fl[MTP_MAX_STEPS] = { 0 }; char rg[160];
    fl[0] = fl[2] = fl[3] = fl[7] = 1;
    mtp_ranges(fl, MTP_MAX_STEPS, rg, sizeof rg); CHECK(!strcmp(rg, "0, 2-3, 7"));
    memset(fl, 0, sizeof fl); for (int i = 0; i < MTP_MAX_STEPS; i += 2) fl[i] = 1;
    char small[20]; mtp_ranges(fl, MTP_MAX_STEPS, small, sizeof small);
    CHECK(!strcmp(small, "0, 2, 4, 6, 8, ...")); if (strcmp(small, "0, 2, 4, 6, 8, ...")) printf("  ranges: %s\n", small);
    /* the raw P0 / P1 / Par columns (24) and the function column (80) */
    const char *lng = "0x0000000000000000000000000001";                              /* 30 characters, value 1 */
    char fn[100]; memset(fn, 'F', 90); fn[90] = 0;
    snprintf(big, sizeof big, "Memory Test config file v0.02\n[Main Section]\nTests=3\nTest Sequence=0,1,2\n"
             "[Test0]\nFunction=SimpleTest\nPattern Mode=1\nPattern Param0=%s\nPattern Param1=%s\nParameter=%s\n"
             "[Test1]\nFunction=MirrorMove\nParameter=%s\n[Test2]\nFunction=%s\n", lng, lng, lng, lng, fn);
    CHECK(mtp_parse_tm5(big, strlen(big), "cut.cfg", p, why, sizeof why) == 0);
    const mtest_step *t = stp(p, 0);
    CHECK(t && !strcmp(t->src_line, "SimpleTest PM 1, P0 0x0000000000000000000000..., P1 0x0000000000000000000000..., "
                                     "Par 0x0000000000000000000000..., whole area"));
    if (t) printf("  raw columns: %s\n", t->src_line);
    t = stp(p, 1); CHECK(t && !strcmp(t->src_line, "MirrorMove, Parameter 0x0000000000000000000000..."));
    char want[100]; snprintf(want, sizeof want, "%.80s...", fn);
    t = stp(p, 2); CHECK(t && !strcmp(t->src_line, want));
    mtp_free(p);
    /* a note longer than 160 characters is cut to 159 and ends with "..." */
    char seq[600]; size_t l = (size_t)snprintf(seq, sizeof seq, "0");
    for (int i = 1; i < MTP_MAX_STEPS; i += 2) l += (size_t)snprintf(seq + l, sizeof seq - l, ",%d", i);
    l = (size_t)snprintf(big, sizeof big, "Memory Test config file v0.02\n[Main Section]\nTests=64\nTest Sequence=%s\n", seq);
    for (int i = 0; i < MTP_MAX_STEPS; i += 2) l += (size_t)snprintf(big + l, sizeof big - l, "[Test%d]\nFunction=MirrorMove\n", i);
    CHECK(mtp_parse_tm5(big, strlen(big), "note.cfg", p, why, sizeof why) == 0);
    int cut = 0;
    for (int i = 0; i < p->nnote; i++)
        if (!strncmp(p->note[i], "Sequence entries 1, 3", 21)) { cut = strlen(p->note[i]) == 159 && ends_with(p->note[i], "..."); printf("  note: %s\n", p->note[i]); }
    CHECK(cut);
    mtp_free(p);
    /* the .srsmt unknown test name is cut with "..." (50) */
    char tn[80]; memset(tn, 'x', 70); tn[70] = 0;
    snprintf(big, sizeof big, "[Profile]\nFormat=srs-memtest-1\nSequence=0\n[Step0]\nTest=%s\n", tn);
    CHECK(mtp_parse_srs(big, strlen(big), "u.srsmt", p, why, sizeof why) == 0);
    snprintf(want, sizeof want, "Test '%.50s...' is not known to this SRS version", tn);
    CHECK(!strcmp(p->step[0].unavailable, want));
    mtp_free(p);
    /* UTF-8: no cut splits a character (é = 2 bytes; "a" + 40 x é puts byte 60 inside one) */
    char ut[200] = "a"; for (int i = 0; i < 40; i++) strcat(ut, "\xC3\xA9");
    snprintf(big, sizeof big, "Memory Test config file v0.02\n[Main Section]\nConfig Name=%s\nConfig Author=%s\nTests=1\n"
             "Test Sequence=0\nOdd Key=%s\n[Test0]\nFunction=%s\n", ut, ut, ut, ut);
    CHECK(mtp_parse_tm5(big, strlen(big), ut, p, why, sizeof why) == 0);
    CHECK(utf8_ok(p->name)); CHECK(strstr(p->name, "...") != NULL); CHECK(utf8_ok(p->author));
    CHECK(utf8_ok(p->step[0].unavailable)); CHECK(utf8_ok(p->step[0].src_line));
    for (int i = 0; i < p->nnote; i++) { if (!utf8_ok(p->note[i])) printf("  bad UTF-8 note: %s\n", p->note[i]); CHECK(utf8_ok(p->note[i])); }
    char sum[16384]; mtp_summary(p, 4, "AVX2", sum, sizeof sum); CHECK(utf8_ok(sum));
    mtp_free(p);
    /* the name of a test SRS does not know, kept for the round trip (63 bytes) and written back to .srsmt: 40 x é, so the
     * 63-byte cut lands inside the 32nd é (TM5 Function= and .srsmt Test=) */
    char ue[100] = ""; for (int i = 0; i < 40; i++) strcat(ue, "\xC3\xA9");
    snprintf(big, sizeof big, "Memory Test config file v0.02\n[Main Section]\nTests=1\nTest Sequence=0\n[Test0]\nFunction=%s\n", ue);
    CHECK(mtp_parse_tm5(big, strlen(big), "f.cfg", p, why, sizeof why) == 0);
    if (!utf8_ok(p->step[0].test_id)) printf("  TM5 test_id cut inside a character (%zu bytes)\n", strlen(p->step[0].test_id));
    CHECK(utf8_ok(p->step[0].test_id)); CHECK(strlen(p->step[0].test_id) == 62);
    char *w = mtp_to_srs(p); CHECK(w && utf8_ok(w)); free(w);
    mtp_free(p);
    snprintf(big, sizeof big, "[Profile]\nFormat=srs-memtest-1\nSequence=0\n[Step0]\nTest=%s\n", ue);
    CHECK(mtp_parse_srs(big, strlen(big), "t.srsmt", p, why, sizeof why) == 0);
    if (!utf8_ok(p->step[0].test_id)) printf("  .srsmt test_id cut inside a character (%zu bytes)\n", strlen(p->step[0].test_id));
    CHECK(utf8_ok(p->step[0].test_id)); CHECK(!strncmp(p->step[0].test_id, ue, strlen(p->step[0].test_id)));
    CHECK(strlen(p->step[0].test_id) == 62);
    w = mtp_to_srs(p); CHECK(w && utf8_ok(w));
    mtest_profile *p2 = calloc(1, sizeof *p2);
    if (w) { CHECK(mtp_parse_srs(w, strlen(w), "t2.srsmt", p2, why, sizeof why) == 0); CHECK(!strcmp(p2->step[0].test_id, p->step[0].test_id)); mtp_free(p2); }
    free(p2); free(w);
    mtp_free(p);
    /* a note cut at 160 inside a character: a long key of é's in [Main Section] */
    char uk[400] = ""; for (int i = 0; i < 100; i++) strcat(uk, "\xC3\xA9");
    snprintf(big, sizeof big, "Memory Test config file v0.02\n[Main Section]\nTests=1\nTest Sequence=0\n%s=%s\n[Test0]\nFunction=MirrorMove\n", uk, uk);
    CHECK(mtp_parse_tm5(big, strlen(big), "k.cfg", p, why, sizeof why) == 0);
    for (int i = 0; i < p->nnote; i++) CHECK(utf8_ok(p->note[i]));
    mtp_free(p);
    snprintf(big, sizeof big, "[Profile]\nFormat=srs-memtest-1\nSequence=0\n[Step0]\nTest=fade\n%s=%s\n", uk, uk);
    CHECK(mtp_parse_srs(big, strlen(big), "k.srsmt", p, why, sizeof why) == 0);
    for (int i = 0; i < p->nnote; i++) CHECK(utf8_ok(p->note[i]));
    /* the fade Wait default is 60 (spec 5.2) */
    CHECK(p->step[0].wait_s == 60); CHECK(mtest_fade_wait_s(&p->step[0]) == 60);
    CHECK(MTEST_FADE_WAIT_DEFAULT_S == 60);
    p->step[0].wait_s = 0; CHECK(mtest_fade_wait_s(&p->step[0]) == MTEST_FADE_WAIT_DEFAULT_S);
    mtp_free(p); free(p);
}

static void t_mtp_builtin_null(void)
{
    mtest_profile *p = calloc(1, sizeof *p);
    CHECK(mtp_builtin(NULL, p) == -1); CHECK(p->nstep == 0);
    CHECK(mtp_builtin("standard", NULL) == -1);
    CHECK(mtp_builtin("", p) == -1);
    free(p);
}

int main(int argc, char **argv)
{
    if (argc > 1) fixdir = argv[1];
    if (argc > 3 && !strcmp(argv[2], "--write-golden")) golden_out = argv[3];
    if (argc > 2 && !strcmp(argv[1], "--import-check")) {          /* owner-files-check.sh: pass or fail only, no contents printed */
        mtest_profile *p = calloc(1, sizeof *p); char why[256]; int r = mtp_load(argv[2], p, why, sizeof why);
        if (r == 0) mtp_free(p);
        free(p); return r ? 1 : 0;
    }
    void (*const t[])(void) = { t_mtp_standard, t_mtp_builtins_parse, t_mtp_roundtrip, t_mtp_bad_number, t_mtp_unknown_keys,
                                t_mtp_unknown_test, t_mtp_limits, t_mtp_crlf_nofinal,
                                t_mtini_strict_lenient, t_tm5_quirks, t_tm5_pattern_rule, t_tm5_random_seed, t_tm5_wide_hex, t_tm5_zero_params, t_tm5_refresh, t_tm5_unknown_fn, t_tm5_golden, t_tm5_limits, t_tm5_lenient, t_mtp_load_detect, t_mtp_recent, t_mtp_user_dir, t_mtp_roundtrip_unavailable, t_mtp_oversize_srs, t_mtp_builtin_null, t_tm5_carried, t_mtp_cut_sites };
    static const char *const nm[] = { "t_mtp_standard", "t_mtp_builtins_parse", "t_mtp_roundtrip", "t_mtp_bad_number",
                                      "t_mtp_unknown_keys", "t_mtp_unknown_test", "t_mtp_limits", "t_mtp_crlf_nofinal",
                                      "t_mtini_strict_lenient", "t_tm5_quirks", "t_tm5_pattern_rule", "t_tm5_random_seed", "t_tm5_wide_hex", "t_tm5_zero_params", "t_tm5_refresh", "t_tm5_unknown_fn", "t_tm5_golden", "t_tm5_limits", "t_tm5_lenient", "t_mtp_load_detect", "t_mtp_recent", "t_mtp_user_dir", "t_mtp_roundtrip_unavailable", "t_mtp_oversize_srs", "t_mtp_builtin_null", "t_tm5_carried", "t_mtp_cut_sites" };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) { int f0 = fails; t[i](); printf("%s %s\n", fails == f0 ? "ok  " : "FAIL", nm[i]); }
    printf("memtest-profile-unit: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
