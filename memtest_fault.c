/* memtest_fault.c - Memory Test (SRS 4.0): fault injection for the tests (spec 11.1); the models and their exact meaning
 * are in memtest_fault.h. Inert unless SRS_TESTING=1 and SRS_TEST_MEMTEST_FAULT are both set: SRS itself only ever calls
 * mf_from_env, and the kernels call the hooks only when a job carries faults.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "memtest_fault.h"
#include "memtest_algo.h"

enum { MFM_STUCK, MFM_TRANSITION, MFM_COUPLING, MFM_ALIAS, MFM_RETENTION, MFM_READFLIP, MFM_BURST, MFM_SIGBUS, MFM_HANG,
       MFM_OOM, MFM_N };
static const struct { const char *name; int nparam; } models[MFM_N] = {
    { "stuck", 3 }, { "transition", 2 }, { "coupling", 3 }, { "alias", 2 }, { "retention", 3 }, { "readflip", 3 },
    { "burst", 1 }, { "sigbus", 1 }, { "hang", 1 }, { "oom", 0 } };

typedef struct {
    int model;
    long p[3];
    long left;                  /* readflip: reads still to flip */
    uint64_t snap;              /* transition: word w before the current write phase */
    int have_snap;
} mf_one;
struct mf_faults {
    int n;
    mf_one f[MF_MAX];
    pthread_mutex_t mu;         /* a cross-check verifier may read worker 0's area while worker 0 writes */
    int burst_done;             /* the burst of this step has fired */
    int nburst;
    unsigned long long *boff; int *bbit;
    int burst_short; char burst_why[120];   /* the last burst landed on fewer words than asked, and why */
    void (*sigbus_fn)(void *u, size_t word); void *sigbus_u; int sigbus_fired;   /* sigbus:<w> (the engine's handler) */
};

#ifdef MTEST_COUNTERS
#define HOOK() __atomic_fetch_add(&mtest_cnt.mf_calls, 1, __ATOMIC_RELAXED)
#else
#define HOOK() ((void)0)
#endif

static int model_of(const char *s, size_t len)
{
    for (int m = 0; m < MFM_N; m++)
        if (strlen(models[m].name) == len && !strncasecmp(s, models[m].name, len)) return m;
    return -1;
}
/* a whole decimal number, 0..max */
static int num(const char *s, long max, long *out)
{
    if (!*s || *s == '-' || *s == '+') return -1;
    char *e; errno = 0;
    long v = strtol(s, &e, 10);
    if (errno || *e || v < 0 || v > max) return -1;
    *out = v;
    return 0;
}

static mf_faults *fail(mf_faults *f, char *why, size_t n, const char *fmt, const char *a)
{
    if (why && n) snprintf(why, n, fmt, a);
    mf_free(f);
    return NULL;
}

mf_faults *mf_parse(const char *spec, char *why, size_t n)
{
    if (why && n) why[0] = 0;
    if (!spec || !*spec) return fail(NULL, why, n, "SRS_TEST_MEMTEST_FAULT is empty%s", "");
    mf_faults *f = calloc(1, sizeof *f);
    if (!f) return fail(NULL, why, n, "out of memory%s", "");
    pthread_mutex_init(&f->mu, NULL);
    char item[96], shown[96];
    const char *s = spec;
    for (;;) {
        const char *e = strchr(s, ',');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        if (!len) return fail(f, why, n, "empty fault in '%.60s'", spec);
        if (len >= sizeof item) return fail(f, why, n, "fault too long in '%.60s'", spec);
        if (f->n >= MF_MAX) return fail(f, why, n, "more than 8 faults in '%.60s'", spec);
        memcpy(item, s, len); item[len] = 0;
        memcpy(shown, item, len + 1);                                /* item is cut up below */
        char *colon = strchr(item, ':');
        int m = model_of(item, colon ? (size_t)(colon - item) : len);
        if (m < 0) return fail(f, why, n, "unknown fault model in '%.60s'", shown);
        mf_one *o = &f->f[f->n];
        o->model = m;
        int np = 0;
        char *q = colon ? colon + 1 : NULL;
        while (q) {
            char *c = strchr(q, ':');
            if (c) *c = 0;
            if (np >= models[m].nparam) return fail(f, why, n, "too many numbers in '%.60s'", shown);
            long v = 0;
            int bad;
            if (m == MFM_HANG) {                                     /* hang:<test id> */
                int t = 0;
                while (t < MT_NTESTS && strcasecmp(q, mtest_test_id[t])) t++;
                bad = t >= MT_NTESTS; v = t;
            } else {
                long max = 0x7fffffffL;
                if ((m == MFM_STUCK || m == MFM_TRANSITION || m == MFM_RETENTION || m == MFM_READFLIP) && np == 1) max = 63;
                if (m == MFM_COUPLING && np == 2) max = 63;
                if (m == MFM_STUCK && np == 2) max = 1;
                if (m == MFM_BURST) max = MF_BURST_MAX;
                bad = num(q, max, &v);
            }
            if (bad) return fail(f, why, n, "bad number in '%.60s'", shown);
            o->p[np++] = v;
            q = c ? c + 1 : NULL;
        }
        if (np != models[m].nparam) return fail(f, why, n, "wrong count of numbers in '%.60s'", shown);
        if (m == MFM_READFLIP && o->p[2] < 1) return fail(f, why, n, "readflip needs at least 1 read in '%.60s'", shown);
        if (m == MFM_BURST && o->p[0] < 1) return fail(f, why, n, "burst needs at least 1 word in '%.60s'", shown);
        if ((m == MFM_COUPLING || m == MFM_ALIAS) && o->p[0] == o->p[1])
            return fail(f, why, n, "the two words or pages must differ in '%.60s'", shown);
        if (m == MFM_READFLIP) o->left = o->p[2];
        f->n++;
        if (!e) break;
        s = e + 1;
    }
    return f;
}

mf_faults *mf_from_env(char *why, size_t n)
{
    if (why && n) why[0] = 0;
    const char *t = getenv("SRS_TESTING"), *s = getenv("SRS_TEST_MEMTEST_FAULT");
    if (!t || strcmp(t, "1") || !s || !*s) return NULL;
    return mf_parse(s, why, n);
}

void mf_free(mf_faults *f)
{
    if (!f) return;
    pthread_mutex_destroy(&f->mu);
    free(f->boff); free(f->bbit);
    free(f);
}

static const mf_one *first(const mf_faults *f, const char *model)
{
    if (!f || !model) return NULL;
    int m = model_of(model, strlen(model));
    for (int i = 0; m >= 0 && i < f->n; i++) if (f->f[i].model == m) return &f->f[i];
    return NULL;
}
int  mf_has(const mf_faults *f, const char *model) { return first(f, model) != NULL; }
long mf_param(const mf_faults *f, const char *model, int i)
{
    const mf_one *o = first(f, model);
    return o && i >= 0 && i < models[o->model].nparam ? o->p[i] : -1;
}

/* ---------------------------------------------------------------- the hooks (worker 0's area only) */

static int in(long w, size_t lo, size_t hi) { return w >= 0 && (size_t)w >= lo && (size_t)w < hi; }

void mf_begin_step(mf_faults *f, int worker)
{
    HOOK();
    if (!f || worker) return;
    pthread_mutex_lock(&f->mu);
    f->burst_done = 0;
    f->burst_short = 0; f->burst_why[0] = 0;                 /* the flag is this step's */
    pthread_mutex_unlock(&f->mu);
}

void mf_pre_write(mf_faults *f, int worker, const uint64_t *area, size_t lo, size_t hi)
{
    HOOK();
    if (!f || worker || !area) return;
    pthread_mutex_lock(&f->mu);
    for (int i = 0; i < f->n; i++) {
        mf_one *o = &f->f[i];
        if (o->model == MFM_TRANSITION && in(o->p[0], lo, hi)) { o->snap = area[o->p[0]]; o->have_snap = 1; }
    }
    pthread_mutex_unlock(&f->mu);
}

void mf_post_write(mf_faults *f, int worker, uint64_t *area, size_t lo, size_t hi)
{
    HOOK();
    if (!f || worker || !area) return;
    long bus = -1;
    pthread_mutex_lock(&f->mu);
    for (int i = 0; i < f->n; i++) {
        mf_one *o = &f->f[i];
        if (o->model == MFM_STUCK && in(o->p[0], lo, hi)) {
            uint64_t bit = 1ULL << o->p[1];
            area[o->p[0]] = o->p[2] ? area[o->p[0]] | bit : area[o->p[0]] & ~bit;
        } else if (o->model == MFM_TRANSITION && in(o->p[0], lo, hi) && o->have_snap) {
            uint64_t bit = 1ULL << o->p[1];
            if (!(o->snap & bit) && (area[o->p[0]] & bit)) area[o->p[0]] &= ~bit;
            o->have_snap = 0;
        } else if (o->model == MFM_COUPLING && in(o->p[0], lo, hi) && in(o->p[1], lo, hi)) {
            area[o->p[1]] ^= 1ULL << o->p[2];                /* word B: only in the range just written (same chunk) */
        } else if (o->model == MFM_SIGBUS && in(o->p[0], lo, hi) && f->sigbus_fn && !f->sigbus_fired) {
            f->sigbus_fired = 1;
            bus = o->p[0];
        }
    }
    pthread_mutex_unlock(&f->mu);
    if (bus >= 0) f->sigbus_fn(f->sigbus_u, (size_t)bus);   /* outside the lock: the engine's handler body may siglongjmp */
}

void mf_on_sigbus(mf_faults *f, void (*fn)(void *u, size_t word), void *u)
{
    if (!f) return;
    pthread_mutex_lock(&f->mu);
    f->sigbus_fn = fn; f->sigbus_u = u;
    pthread_mutex_unlock(&f->mu);
}

int mf_read_words(const mf_faults *f, int worker, size_t lo, size_t hi, size_t *idx, int max)
{
    HOOK();
    if (!f || worker || !idx || max <= 0) return 0;
    mf_faults *w = (mf_faults *)f;                           /* the lock only; nothing is changed */
    int n = 0;
    pthread_mutex_lock(&w->mu);
    for (int i = 0; i < f->n; i++) {
        const mf_one *o = &f->f[i];
        if (o->model != MFM_READFLIP || o->left <= 0 || !in(o->p[0], lo, hi)) continue;
        size_t x = (size_t)o->p[0];
        int dup = 0;
        for (int k = 0; k < n; k++) dup |= idx[k] == x;
        if (dup || n >= max) continue;
        int k = n++;
        while (k > 0 && idx[k - 1] > x) { idx[k] = idx[k - 1]; k--; }   /* ascending */
        idx[k] = x;
    }
    pthread_mutex_unlock(&w->mu);
    return n;
}

uint64_t mf_on_read(mf_faults *f, int worker, size_t idx, uint64_t v)
{
    HOOK();
    if (!f || worker) return v;
    pthread_mutex_lock(&f->mu);
    for (int i = 0; i < f->n; i++) {
        mf_one *o = &f->f[i];
        if (o->model == MFM_READFLIP && o->left > 0 && (size_t)o->p[0] == idx) { v ^= 1ULL << o->p[1]; o->left--; }
    }
    pthread_mutex_unlock(&f->mu);
    return v;
}

void mf_before_verify(mf_faults *f, int worker, int test, uint64_t *area, size_t lo, size_t hi)
{
    HOOK();
    if (!f || worker || !area || hi <= lo) return;
    if (test != MT_RANDOM && test != MT_BLOCK_MOVE && test != MT_WIDE_MOVE) return;
    const mf_one *o = first(f, "burst");
    if (!o) return;
    pthread_mutex_lock(&f->mu);
    if (f->burst_done) { pthread_mutex_unlock(&f->mu); return; }
    f->burst_done = 1;
    size_t n = hi - lo, want = (size_t)o->p[0] < n ? (size_t)o->p[0] : n;   /* never more than the words there */
    unsigned char *used = calloc(n, 1);
    unsigned long long *off = realloc(f->boff, want * sizeof *off);
    int *bit = off ? realloc(f->bbit, want * sizeof *bit) : NULL;
    if (off) f->boff = off;
    if (bit) f->bbit = bit;
    f->nburst = 0;
    f->burst_short = 0; f->burst_why[0] = 0;
    if (want < (size_t)o->p[0]) {                            /* clamped: recorded, never silent */
        f->burst_short = 1;
        snprintf(f->burst_why, sizeof f->burst_why, "burst %ld landed on %zu words: only %zu words were verified",
                 o->p[0], want, n);
    }
    if (!used || !off || !bit) {
        f->burst_short = 1;
        snprintf(f->burst_why, sizeof f->burst_why, "burst %ld not fired: out of memory for its word list", o->p[0]);
    }
    if (used && off && bit) {
        for (uint64_t k = 0; (size_t)f->nburst < want; k++) {
            uint64_t g = mtest_gen(0xB0B5, k);
            size_t x = (size_t)(g % n);
            if (used[x]) continue;                           /* drawn already: draw again with the next k */
            used[x] = 1;
            int b = (int)(g >> 58);
            area[lo + x] ^= 1ULL << b;
            off[f->nburst] = (unsigned long long)(lo + x) * 8; bit[f->nburst] = b; f->nburst++;
        }
    }
    free(used);
    pthread_mutex_unlock(&f->mu);
}

void mf_in_hold(mf_faults *f, int worker, uint64_t *area, size_t words, double hold_s)
{
    HOOK();
    if (!f || worker || !area) return;
    pthread_mutex_lock(&f->mu);
    for (int i = 0; i < f->n; i++) {
        const mf_one *o = &f->f[i];
        if (o->model == MFM_RETENTION && in(o->p[0], 0, words) && hold_s >= (double)o->p[2]) area[o->p[0]] ^= 1ULL << o->p[1];
    }
    pthread_mutex_unlock(&f->mu);
}

int mf_burst_list(const mf_faults *f, unsigned long long *off, int *bit, int max)
{
    if (!f) return 0;
    int n = f->nburst < max ? f->nburst : max;
    for (int i = 0; i < n; i++) { if (off) off[i] = f->boff[i]; if (bit) bit[i] = f->bbit[i]; }
    return f->nburst;
}

int mf_burst_short(const mf_faults *f, char *why, size_t n)
{
    if (why && n) why[0] = 0;
    if (!f) return 0;
    mf_faults *w = (mf_faults *)f;                           /* the lock only */
    pthread_mutex_lock(&w->mu);
    int r = f->burst_short;
    if (r && why && n) snprintf(why, n, "%s", f->burst_why);
    pthread_mutex_unlock(&w->mu);
    return r;
}
