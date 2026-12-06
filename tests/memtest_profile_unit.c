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
#include "memtest_profile.h"

static int fails, checks;
static const char *fixdir = "tests/memtest_fixtures";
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
           a->wait_s == b->wait_s && !strcmp(a->unavailable, b->unavailable);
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

int main(int argc, char **argv)
{
    if (argc > 1) fixdir = argv[1];
    void (*const t[])(void) = { t_mtp_standard, t_mtp_builtins_parse, t_mtp_roundtrip, t_mtp_bad_number, t_mtp_unknown_keys,
                                t_mtp_unknown_test, t_mtp_limits, t_mtp_crlf_nofinal };
    static const char *const nm[] = { "t_mtp_standard", "t_mtp_builtins_parse", "t_mtp_roundtrip", "t_mtp_bad_number",
                                      "t_mtp_unknown_keys", "t_mtp_unknown_test", "t_mtp_limits", "t_mtp_crlf_nofinal" };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) { int f0 = fails; t[i](); printf("%s %s\n", fails == f0 ? "ok  " : "FAIL", nm[i]); }
    printf("memtest-profile-unit: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
