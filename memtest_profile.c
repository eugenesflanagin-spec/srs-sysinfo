/* memtest_profile.c - Memory Test (SRS 4.0) profiles: the INI reader (shared with the TM5 import), the .srsmt format and
 * the five built-in profiles. Parsing only: nothing here touches memory under test.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "memtest_profile.h"
#include "bench_cachemem.h"      /* CM_ISA_* */
#include "cpu_topo.h"            /* CT_MAX_CORES, CT_MAX_SMT: the Workers limit */

const char *const mtest_test_id[MT_NTESTS] = { "own-address", "walking", "pattern", "march", "moving-inv", "random",
    "random-inv", "block-move", "wide-move", "scatter", "stride", "fade" };
const char *const mtest_test_name[MT_NTESTS] = { "Own address", "Walking ones and zeros", "Fixed pattern", "March",
    "Moving inversions", "Random data", "Random and inverse", "Block move", "Wide move", "Random order", "Row hopping",
    "Refresh hold" };

#define MAX_WORKERS (CT_MAX_CORES * CT_MAX_SMT)
#define MAX_TIME_PCT 10000

/* ---------------------------------------------------------------- the INI reader */

static void put(char *why, size_t wn, const char *fmt, ...)
{
    if (!why || !wn) return;
    va_list ap; va_start(ap, fmt); vsnprintf(why, wn, fmt, ap); va_end(ap);
}
static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

int mtini_read(const char *text, size_t n, mtini_cb cb, void *ud, char *why, size_t wn)
{
    if (n > MTP_MAX_FILE) { put(why, wn, "not a profile: the file is larger than 256 KiB"); return -1; }
    if (n && memchr(text, 0, n)) { put(why, wn, "not a text file (it contains a NUL byte)"); return -1; }
    size_t pos = 0;
    if (n >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3)) pos = 3;                 /* UTF-8 BOM */
    char sect[MTP_MAX_LINE + 1] = "";
    char buf[MTP_MAX_LINE + 2];
    for (int line = 1; pos < n; line++) {
        const char *s = text + pos, *nl = memchr(s, '\n', n - pos);
        size_t len = nl ? (size_t)(nl - s) : n - pos;
        pos += nl ? len + 1 : len;
        if (len && s[len - 1] == '\r') len--;
        if (len > MTP_MAX_LINE) { put(why, wn, "line %d: longer than %d bytes", line, MTP_MAX_LINE); return -1; }
        memcpy(buf, s, len); buf[len] = 0;
        char *l = trim(buf);
        if (!*l || *l == ';' || *l == '#') continue;
        if (*l == '[') {
            char *close = strchr(l, ']');
            if (!close) { put(why, wn, "line %d: section name has no closing ]", line); return -1; }
            *close = 0;
            char *name = trim(l + 1), *rest = trim(close + 1);
            if (!*name) { put(why, wn, "line %d: empty section name", line); return -1; }
            if (*rest && *rest != ';' && *rest != '#') {
                char note[64]; snprintf(note, sizeof note, "line %d: junk after section name", line);
                if (cb(ud, MTI_NOTE, line, NULL, NULL, note)) return -1;
            }
            snprintf(sect, sizeof sect, "%s", name);
            if (cb(ud, MTI_SECTION, line, sect, NULL, NULL)) return -1;
            continue;
        }
        char *eq = strchr(l, '=');
        if (!eq) { put(why, wn, "line %d: not a Key=Value line", line); return -1; }
        *eq = 0;
        char *key = trim(l);
        if (!*key) { put(why, wn, "line %d: empty key before '='", line); return -1; }
        char *raw = eq + 1;
        for (char *c = raw; *c; c++)                                         /* ';' after whitespace starts a comment */
            if (*c == ';' && c > eq && isspace((unsigned char)c[-1])) { *c = 0; break; }
        if (cb(ud, MTI_KEY, line, sect, key, trim(raw))) return -1;
    }
    return 0;
}

/* ---------------------------------------------------------------- the .srsmt reader */

enum { S_NONE, S_PROFILE, S_MEMORY, S_STEP, S_OTHER };
enum { PK_FORMAT, PK_NAME, PK_AUTHOR, PK_DESC, PK_CYCLES, PK_TIME, PK_WORKERS, PK_SEQ, PK_N };
static const char *const prof_keys[PK_N] = { "Format", "Name", "Author", "Description", "Cycles", "Time", "Workers", "Sequence" };
enum { MK_PWMAX, MK_HEAD, MK_GRAN, MK_LOCK, MK_HUGE, MK_N };
static const char *const mem_keys[MK_N] = { "PerWorkerMaxMB", "HeadroomMB", "LockGranMB", "Lock", "HugePages" };
enum { SK_ENABLED, SK_TEST, SK_TIME, SK_CHUNK, SK_SEED, SK_PATTERN, SK_ROT, SK_REVV, SK_CROSS, SK_ISA, SK_SHIFT, SK_STARTBIT,
       SK_ROUNDS, SK_STRIDE, SK_WAIT, SK_N };
static const char *const step_keys[SK_N] = { "Enabled", "Test", "Time", "ChunkMB", "Seed", "Pattern", "Rotate", "ReverseVerify",
    "CrossCheck", "ISA", "Shift", "StartBit", "Rounds", "Stride", "Wait" };
static const char *const isa_names[4] = { "auto", "sse2", "avx2", "avx512" };    /* index = CM_ISA_* */

typedef struct {
    mtest_profile *p; char *why; size_t wn;
    int sect, cur;                              /* section kind; step number while in S_STEP */
    int have[MTP_MAX_STEPS]; mtest_step st[MTP_MAX_STEPS];
    unsigned seen_prof, seen_mem, seen_step[MTP_MAX_STEPS];
    int seqnum[MTP_MAX_SEQ], nseqnum, seqline;  /* Sequence= as written: step numbers */
    int have_seq;
} ps_t;

static void note(ps_t *s, const char *fmt, ...)
{
    mtest_profile *p = s->p; char b[160];
    va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (p->nnote < MTP_MAX_NOTES - 1) snprintf(p->note[p->nnote++], sizeof p->note[0], "%s", b);
    else if (p->nnote == MTP_MAX_NOTES - 1) snprintf(p->note[p->nnote++], sizeof p->note[0], "(more notes are not shown)");
}
static int keyidx(const char *const *tab, int n, const char *k)
{
    for (int i = 0; i < n; i++) if (!strcasecmp(tab[i], k)) return i;
    return -1;
}
static void clip(char *d, size_t dn, const char *v) { snprintf(d, dn, "%.60s%s", v, strlen(v) > 60 ? "..." : ""); }

/* A value error: "Step3 ChunkMB=abc: not a number" (+ " (line N)" when line > 0). */
static int vbad(ps_t *s, int line, const char *sec, const char *key, const char *val, const char *msg)
{
    char v[72]; clip(v, sizeof v, val);
    if (line > 0) put(s->why, s->wn, "%s %s=%s: %s (line %d)", sec, key, v, msg, line);
    else put(s->why, s->wn, "%s %s=%s: %s", sec, key, v, msg);
    return -1;
}
/* strtoull base 0, the whole value consumed. 0 ok, 1 not a number, 2 overflow. */
static int pnum(const char *v, unsigned long long *u, int *neg)
{
    *neg = 0; *u = 0;
    const char *q = v;
    if (*q == '-') { *neg = 1; q++; } else if (*q == '+') q++;
    if (!isdigit((unsigned char)*q)) return 1;
    char *e; errno = 0;
    unsigned long long r = strtoull(q, &e, 0);
    if (*e) return 1;
    if (errno == ERANGE) return 2;
    *u = r; return 0;
}
static int get_int(ps_t *s, int line, const char *sec, const char *key, const char *val, long long lo, long long hi, long long *out)
{
    unsigned long long u; int neg, r = pnum(val, &u, &neg);
    if (r == 1) return vbad(s, 0, sec, key, val, "not a number");
    if (r == 2) return vbad(s, line, sec, key, val, "number too large (over 64 bits)");
    char rng[64]; snprintf(rng, sizeof rng, "out of range (%lld..%lld)", lo, hi);
    if (neg ? (u != 0 && lo >= 0) : u > (unsigned long long)hi) return vbad(s, line, sec, key, val, rng);
    long long v = neg ? -(long long)u : (long long)u;
    if (v < lo || v > hi) return vbad(s, line, sec, key, val, rng);
    *out = v; return 0;
}
static int get_u64(ps_t *s, int line, const char *sec, const char *key, const char *val, unsigned long long *out)
{
    unsigned long long u; int neg, r = pnum(val, &u, &neg);
    if (r == 1) return vbad(s, 0, sec, key, val, "not a number");
    if (r == 2) return vbad(s, line, sec, key, val, "number too large (over 64 bits)");
    if (neg && u) return vbad(s, line, sec, key, val, "out of range (0..2^64-1)");
    *out = u; return 0;
}
static void copy_text(ps_t *s, char *d, size_t dn, const char *sec, const char *key, const char *val)
{
    if (strlen(val) >= dn) note(s, "%s %s: longer than %d bytes, cut", sec, key, (int)dn - 1);
    snprintf(d, dn, "%s", val);
}

static int do_sequence(ps_t *s, int line, const char *val)
{
    char *c = strdup(val), *save = NULL; int rc = 0;
    if (!c) { put(s->why, s->wn, "out of memory"); return -1; }
    s->nseqnum = 0; s->have_seq = 1; s->seqline = line;
    for (char *t = strtok_r(c, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
        char *e = trim(t);
        unsigned long long u; int neg;
        if (pnum(e, &u, &neg) || neg || u >= MTP_MAX_STEPS) {
            char v[72]; clip(v, sizeof v, e);
            put(s->why, s->wn, "Profile Sequence=%s: '%s' is not a step number 0..%d (line %d)", val, v, MTP_MAX_STEPS - 1, line);
            rc = -1; break;
        }
        if (s->nseqnum >= MTP_MAX_SEQ) {
            put(s->why, s->wn, "Profile Sequence: more than %d entries (line %d)", MTP_MAX_SEQ, line); rc = -1; break;
        }
        s->seqnum[s->nseqnum++] = (int)u;
    }
    free(c);
    return rc;
}

static int do_profile(ps_t *s, int line, const char *key, const char *val)
{
    mtest_profile *p = s->p; long long v;
    int k = keyidx(prof_keys, PK_N, key);
    if (k < 0) { note(s, "Profile %s=%.60s: not used by this SRS version", key, val); return 0; }
    if (s->seen_prof & (1u << k)) note(s, "Profile %s: given twice (line %d), the last one is used", prof_keys[k], line);
    s->seen_prof |= 1u << k;
    switch (k) {
    case PK_FORMAT:
        if (strcasecmp(val, "srs-memtest-1")) {
            char v2[72]; clip(v2, sizeof v2, val);
            put(s->why, s->wn, "Profile Format=%s: not an SRS Memory Test profile (expected srs-memtest-1) (line %d)", v2, line);
            return -1;
        }
        break;
    case PK_NAME: copy_text(s, p->name, sizeof p->name, "Profile", key, val); break;
    case PK_AUTHOR: copy_text(s, p->author, sizeof p->author, "Profile", key, val); break;
    case PK_DESC: copy_text(s, p->desc, sizeof p->desc, "Profile", key, val); break;
    case PK_CYCLES: if (get_int(s, line, "Profile", key, val, 0, 9999, &v)) return -1; p->cycles = (int)v; break;
    case PK_TIME: if (get_int(s, line, "Profile", key, val, 1, MAX_TIME_PCT, &v)) return -1; p->time_pct = (int)v; break;
    case PK_WORKERS: if (get_int(s, line, "Profile", key, val, 0, MAX_WORKERS, &v)) return -1; p->workers = (int)v; break;
    case PK_SEQ: return do_sequence(s, line, val);
    }
    return 0;
}

#define MAX_MB 4194304LL
static int do_memory(ps_t *s, int line, const char *key, const char *val)
{
    mtest_profile *p = s->p; long long v;
    int k = keyidx(mem_keys, MK_N, key);
    if (k < 0) { note(s, "Memory %s=%.60s: not used by this SRS version", key, val); return 0; }
    if (s->seen_mem & (1u << k)) note(s, "Memory %s: given twice (line %d), the last one is used", mem_keys[k], line);
    s->seen_mem |= 1u << k;
    switch (k) {
    case MK_PWMAX: if (get_int(s, line, "Memory", key, val, 0, MAX_MB, &v)) return -1; p->per_worker_max_mb = (long)v; break;
    case MK_HEAD: if (get_int(s, line, "Memory", key, val, 0, MAX_MB, &v)) return -1; p->headroom_mb = (long)v; break;
    case MK_GRAN: if (get_int(s, line, "Memory", key, val, 0, MAX_MB, &v)) return -1; p->lock_gran_mb = (long)v; break;
    case MK_LOCK: if (get_int(s, line, "Memory", key, val, 0, 1, &v)) return -1; p->lock = (int)v; break;
    case MK_HUGE: if (get_int(s, line, "Memory", key, val, 0, 1, &v)) return -1; p->huge = (int)v; break;
    }
    return 0;
}

static void step_defaults(mtest_step *t, int num)
{
    memset(t, 0, sizeof *t);
    t->num = num; t->test = MT_NONE; t->enabled = 1; t->time_pct = 100; t->isa = CM_ISA_AUTO;
    t->rounds = 4; t->stride_s = 6; t->wait_s = 30;
}

static int do_step(ps_t *s, int line, const char *key, const char *val)
{
    mtest_step *t = &s->st[s->cur]; char sec[16]; long long v; unsigned long long u;
    snprintf(sec, sizeof sec, "Step%d", s->cur);
    int k = keyidx(step_keys, SK_N, key);
    if (k < 0) { note(s, "%s %s=%.60s: not used by this SRS version", sec, key, val); return 0; }
    if (s->seen_step[s->cur] & (1u << k)) note(s, "%s %s: given twice (line %d), the last one is used", sec, step_keys[k], line);
    s->seen_step[s->cur] |= 1u << k;
    switch (k) {
    case SK_ENABLED: if (get_int(s, line, sec, key, val, 0, 1, &v)) return -1; t->enabled = (int)v; break;
    case SK_TEST: {
        int i = 0;
        while (i < MT_NTESTS && strcasecmp(val, mtest_test_id[i])) i++;
        if (i < MT_NTESTS) { t->test = i; t->unavailable[0] = 0; }
        else {
            t->test = MT_NONE;
            snprintf(t->unavailable, sizeof t->unavailable, "Test '%.50s' is not known to this SRS version", val);
            note(s, "%s Test=%.60s: not available in this SRS version, the step is skipped", sec, val);
        }
        break; }
    case SK_TIME: if (get_int(s, line, sec, key, val, 1, MAX_TIME_PCT, &v)) return -1; t->time_pct = (int)v; break;
    case SK_CHUNK: if (get_int(s, line, sec, key, val, 0, 65536, &v)) return -1; t->chunk_mb = (long)v; break;
    case SK_SEED: if (get_u64(s, line, sec, key, val, &u)) return -1; t->seed = u; break;
    case SK_PATTERN: if (get_u64(s, line, sec, key, val, &u)) return -1; t->pattern = u; t->have_pattern = 1; break;
    case SK_ROT: if (get_int(s, line, sec, key, val, 0, 63, &v)) return -1; t->rot = (int)v; break;
    case SK_REVV: if (get_int(s, line, sec, key, val, 0, 1, &v)) return -1; t->reverse_verify = (int)v; break;
    case SK_CROSS: if (get_int(s, line, sec, key, val, 0, 1, &v)) return -1; t->cross = (int)v; break;
    case SK_ISA: {
        int i = 0;
        while (i < 4 && strcasecmp(val, isa_names[i])) i++;
        if (i == 4) return vbad(s, line, sec, key, val, "not one of auto, sse2, avx2, avx512");
        t->isa = i; break; }
    case SK_SHIFT: if (get_int(s, line, sec, key, val, 0, 1LL << 30, &v)) return -1; t->shift_k = (long)v; break;
    case SK_STARTBIT: if (get_int(s, line, sec, key, val, 0, 63, &v)) return -1; t->start_bit = (int)v; break;
    case SK_ROUNDS: if (get_int(s, line, sec, key, val, 1, 64, &v)) return -1; t->rounds = (int)v; break;
    case SK_STRIDE: if (get_int(s, line, sec, key, val, 0, 24, &v)) return -1; t->stride_s = (int)v; break;
    case SK_WAIT: if (get_int(s, line, sec, key, val, 1, 600, &v)) return -1; t->wait_s = (int)v; break;
    }
    return 0;
}

static int ps_cb(void *ud, int what, int line, const char *section, const char *key, const char *value)
{
    ps_t *s = ud;
    if (what == MTI_NOTE) { note(s, "%s", value); return 0; }
    if (what == MTI_SECTION) {
        if (!strcasecmp(section, "Profile")) { s->sect = S_PROFILE; return 0; }
        if (!strcasecmp(section, "Memory")) { s->sect = S_MEMORY; return 0; }
        if (!strncasecmp(section, "Step", 4) && isdigit((unsigned char)section[4])) {
            char *e; unsigned long num = strtoul(section + 4, &e, 10);
            if (*e) { s->sect = S_OTHER; return 0; }                       /* "Step3x": not ours */
            if (strlen(section + 4) > 3 || num >= MTP_MAX_STEPS) {
                put(s->why, s->wn, "%.40s: step numbers are 0..%d (line %d)", section, MTP_MAX_STEPS - 1, line); return -1;
            }
            s->sect = S_STEP; s->cur = (int)num;
            if (s->have[num]) note(s, "line %d: [Step%lu] appears twice, its keys are merged", line, num);
            else { s->have[num] = 1; step_defaults(&s->st[num], (int)num); }
            return 0;
        }
        s->sect = S_OTHER; return 0;
    }
    if (!section[0]) { put(s->why, s->wn, "line %d: Key=Value before any [Section]", line); return -1; }
    switch (s->sect) {
    case S_PROFILE: return do_profile(s, line, key, value);
    case S_MEMORY: return do_memory(s, line, key, value);
    case S_STEP: return do_step(s, line, key, value);
    default: note(s, "%.40s %.60s=%.60s: not used by this SRS version", section, key, value); return 0;
    }
}

static unsigned long long fnv1a(const char *t, size_t n)
{
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)t[i]; h *= 1099511628211ULL; }
    return h;
}

void mtp_free(mtest_profile *p)
{
    if (!p) return;
    free(p->text);
    memset(p, 0, sizeof *p);
}

int mtp_parse_srs(const char *text, size_t n, const char *source, mtest_profile *p, char *why, size_t wn)
{
    if (why && wn) why[0] = 0;
    memset(p, 0, sizeof *p);
    ps_t *s = calloc(1, sizeof *s);
    if (!s) { put(why, wn, "out of memory"); return -1; }
    s->p = p; s->why = why; s->wn = wn;
    p->kind = MTK_SRS; p->cycles = 1; p->time_pct = 100; p->lock = 1; p->huge = 1;
    snprintf(p->source, sizeof p->source, "%s", source ? source : "");
    int bad = 0;
    p->text = malloc(n + 1);
    if (!p->text) { put(why, wn, "out of memory"); bad = 1; }
    else {
        if (n) memcpy(p->text, text, n);
        p->text[n] = 0; p->textlen = n; p->hash = fnv1a(text, n);
        if (mtini_read(p->text, n, ps_cb, s, why, wn)) bad = 1;
    }
    if (!bad) {                                    /* the steps in number order, the sequence as step indices */
        int idx[MTP_MAX_STEPS];
        for (int i = 0; i < MTP_MAX_STEPS; i++) {
            idx[i] = -1;
            if (!s->have[i]) continue;
            mtest_step *t = &s->st[i];
            if (t->test == MT_NONE && !t->unavailable[0]) {
                snprintf(t->unavailable, sizeof t->unavailable, "Step%d has no Test= line", i);
                note(s, "Step%d: no Test= line, the step is skipped", i);
            }
            idx[i] = p->nstep; p->step[p->nstep++] = *t;
        }
        if (!p->nstep) { put(why, wn, "no steps: the file has no [Step0]..[Step63] section (not a Memory Test profile?)"); bad = 1; }
        else if (s->have_seq) {
            for (int i = 0; i < s->nseqnum && !bad; i++) {
                int num = s->seqnum[i];
                if (idx[num] < 0) {
                    put(why, wn, "Profile Sequence: Step%d does not exist (line %d)", num, s->seqline); bad = 1;
                } else if (!p->step[idx[num]].enabled) note(s, "Sequence entry %d skipped: Step%d has Enabled=0", i + 1, num);
                else p->seq[p->nseq++] = idx[num];
            }
        } else {
            note(s, "No Sequence= line: every enabled step runs once, in number order");
            for (int i = 0; i < p->nstep; i++) if (p->step[i].enabled) p->seq[p->nseq++] = i;
        }
    }
    free(s);
    if (bad) { mtp_free(p); return -1; }
    if (!p->name[0]) snprintf(p->name, sizeof p->name, "Unnamed profile");
    return 0;
}

int mtp_runnable(const mtest_profile *p)
{
    int n = 0;
    for (int i = 0; i < p->nseq; i++) {
        const mtest_step *t = &p->step[p->seq[i]];
        if (t->enabled && t->test != MT_NONE && !t->unavailable[0]) n++;
    }
    return n;
}

/* ---------------------------------------------------------------- writing .srsmt */

typedef struct { char *b; size_t n, cap; int oom; } sb_t;
static void sb_add(sb_t *o, const char *fmt, ...)
{
    for (;;) {
        va_list ap; va_start(ap, fmt);
        int r = vsnprintf(o->b ? o->b + o->n : NULL, o->b ? o->cap - o->n : 0, fmt, ap);
        va_end(ap);
        if (r < 0) { o->oom = 1; return; }
        if (o->b && (size_t)r < o->cap - o->n) { o->n += (size_t)r; return; }
        size_t nc = o->cap ? o->cap * 2 : 2048;
        while (nc < o->n + (size_t)r + 1) nc *= 2;
        char *nb = realloc(o->b, nc);
        if (!nb) { o->oom = 1; return; }
        o->b = nb; o->cap = nc;
    }
}
/* a value as the reader gives it back: one line, no " ;" inside (that would start a comment), no edge blanks */
static const char *clean(const char *v, char *out, size_t on)
{
    size_t j = 0;
    for (size_t i = 0; v[i] && j + 1 < on; i++) {
        char c = v[i];
        if (c == '\n' || c == '\r') c = ' ';
        if (c == ';' && j && isspace((unsigned char)out[j - 1])) c = ',';
        out[j++] = c;
    }
    out[j] = 0;
    return trim(out);
}

char *mtp_to_srs(const mtest_profile *p)
{
    sb_t o = { 0 }; char tmp[320];
    sb_add(&o, "; SRS Memory Test profile\n[Profile]\nFormat=srs-memtest-1\n");
    sb_add(&o, "Name=%s\n", clean(p->name, tmp, sizeof tmp));
    sb_add(&o, "Author=%s\n", clean(p->author, tmp, sizeof tmp));
    sb_add(&o, "Description=%s\n", clean(p->desc, tmp, sizeof tmp));
    sb_add(&o, "Cycles=%d\nTime=%d\nWorkers=%d\nSequence=", p->cycles, p->time_pct, p->workers);
    for (int i = 0; i < p->nseq; i++) sb_add(&o, "%s%d", i ? "," : "", p->step[p->seq[i]].num);
    sb_add(&o, "\n\n[Memory]\nPerWorkerMaxMB=%ld\nHeadroomMB=%ld\nLockGranMB=%ld\nLock=%d\nHugePages=%d\n",
           p->per_worker_max_mb, p->headroom_mb, p->lock_gran_mb, p->lock, p->huge);
    for (int i = 0; i < p->nstep; i++) {
        const mtest_step *t = &p->step[i];
        sb_add(&o, "\n[Step%d]\n", t->num);
        if (t->test >= 0 && t->test < MT_NTESTS) sb_add(&o, "Test=%s\n", mtest_test_id[t->test]);
        else {                                       /* unavailable: keep the id that was named, if the text names one */
            char id[64] = "none"; const char *q = strchr(t->unavailable, '\'');
            if (q) { const char *e = strchr(q + 1, '\''); if (e && e > q + 1 && e - q - 1 < (long)sizeof id) {
                memcpy(id, q + 1, (size_t)(e - q - 1)); id[e - q - 1] = 0; } }
            sb_add(&o, "Test=%s\n", clean(id, tmp, sizeof tmp));
        }
        sb_add(&o, "Enabled=%d\nTime=%d\nChunkMB=%ld\nSeed=0x%llX\n", t->enabled, t->time_pct, t->chunk_mb, t->seed);
        if (t->have_pattern) sb_add(&o, "Pattern=0x%llX\n", t->pattern);
        sb_add(&o, "Rotate=%d\nReverseVerify=%d\nCrossCheck=%d\nISA=%s\nShift=%ld\nStartBit=%d\nRounds=%d\nStride=%d\nWait=%d\n",
               t->rot, t->reverse_verify, t->cross, isa_names[t->isa >= 0 && t->isa < 4 ? t->isa : 0], t->shift_k,
               t->start_bit, t->rounds, t->stride_s, t->wait_s);
    }
    if (o.oom) { free(o.b); return NULL; }
    return o.b;
}

/* ---------------------------------------------------------------- the built-ins */

#include "memtest_builtin.inc"

int mtp_builtin_ids(const char *const **ids)
{
    static const char *const list[] = { "quick", "light", "standard", "heavy", "extreme" };
    if (ids) *ids = list;
    return (int)(sizeof list / sizeof *list);
}

int mtp_builtin(const char *id, mtest_profile *p)
{
    for (size_t i = 0; i < sizeof mtp_builtin_tab / sizeof *mtp_builtin_tab; i++) {
        if (strcmp(id, mtp_builtin_tab[i].id)) continue;
        char why[200];
        if (mtp_parse_srs(mtp_builtin_tab[i].text, strlen(mtp_builtin_tab[i].text), id, p, why, sizeof why)) return -1;
        p->kind = MTK_BUILTIN;
        return 0;
    }
    memset(p, 0, sizeof *p);
    return -1;
}
