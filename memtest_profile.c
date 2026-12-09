/* memtest_profile.c - Memory Test (SRS 4.0) profiles: the INI reader (shared with the TM5 import), the .srsmt format and
 * the five built-in profiles. Parsing only: nothing here touches memory under test.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "memtest_profile.h"
#include "memtest_algo.h"        /* mtest_mix64, mtest_fade_wait_s, mtest_resolve_isa */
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

/* A line the lenient reader skips: told to cb as a note, "line N: <what>, skipped". Returns cb's stop request. */
static int lskip(mtini_cb cb, void *ud, int line, const char *sect, const char *what)
{
    char note[96]; snprintf(note, sizeof note, "line %d: %s, skipped", line, what);
    return cb(ud, MTI_NOTE, line, sect, NULL, note);
}

static int rd(const char *text, size_t n, mtini_cb cb, void *ud, char *why, size_t wn, int lenient)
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
            if (!close) {
                if (lenient) { snprintf(sect, sizeof sect, "?"); if (lskip(cb, ud, line, "?", "section name has no closing ]")) return -1; continue; }
                put(why, wn, "line %d: section name has no closing ]", line); return -1;
            }
            *close = 0;
            char *name = trim(l + 1), *rest = trim(close + 1);
            if (!*name) {
                if (lenient) { snprintf(sect, sizeof sect, "?"); if (lskip(cb, ud, line, "?", "empty section name")) return -1; continue; }
                put(why, wn, "line %d: empty section name", line); return -1;
            }
            if (*rest && *rest != ';' && *rest != '#') {
                char note[64]; snprintf(note, sizeof note, "line %d: junk after section name", line);
                if (cb(ud, MTI_NOTE, line, NULL, NULL, note)) return -1;
            }
            snprintf(sect, sizeof sect, "%s", name);
            if (cb(ud, MTI_SECTION, line, sect, NULL, NULL)) return -1;
            continue;
        }
        char *eq = strchr(l, '=');
        if (!eq) {
            if (lenient) { if (lskip(cb, ud, line, sect, "not a Key=Value line")) return -1; continue; }
            put(why, wn, "line %d: not a Key=Value line", line); return -1;
        }
        *eq = 0;
        char *key = trim(l);
        if (!*key) {
            if (lenient) { if (lskip(cb, ud, line, sect, "empty key before '='")) return -1; continue; }
            put(why, wn, "line %d: empty key before '='", line); return -1;
        }
        char *raw = eq + 1;
        for (char *c = raw; *c; c++)                                         /* ';' after whitespace starts a comment */
            if (*c == ';' && c > eq && isspace((unsigned char)c[-1])) { *c = 0; break; }
        if (cb(ud, MTI_KEY, line, sect, key, trim(raw))) return -1;
    }
    return 0;
}
int mtini_read(const char *text, size_t n, mtini_cb cb, void *ud, char *why, size_t wn) { return rd(text, n, cb, ud, why, wn, 0); }
int mtini_read_lenient(const char *text, size_t n, mtini_cb cb, void *ud, char *why, size_t wn) { return rd(text, n, cb, ud, why, wn, 1); }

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
    /* TM5 import (the same context type, so the value helpers are shared) */
    int t5;                                     /* 1 = reading a TM5 file: numbers are decimal or 0x hex */
    int t5sect, t5seen, t5tests, t5have_tests, t5maxn;
    char t5name[96];
    int t5seq[MTP_MAX_SEQ], t5nseq, t5have_seq, t5seqline;
    struct t5test { int line, enable, time_pct, pm; char func[128]; unsigned long long p0, p1, par; char rp0[32], rp1[32], rpar[32]; long blk; } t5x[MTP_MAX_STEPS];
} ps_t;

/* UTF-8: the length of s[0..max) moved back so it never ends inside a multi-byte character */
static size_t u8_cut(const char *s, size_t len, size_t max)
{
    if (len <= max) return len;
    while (max > 0 && ((unsigned char)s[max] & 0xC0) == 0x80) max--;
    return max;
}
/* drop any multi-byte character a "%.Ns" cut has left incomplete (lead byte without all its continuation bytes) */
static void u8_fix(char *s)
{
    unsigned char *r = (unsigned char *)s, *w = r;
    while (*r) {
        int n = *r < 0x80 ? 0 : (*r & 0xE0) == 0xC0 ? 1 : (*r & 0xF0) == 0xE0 ? 2 : (*r & 0xF8) == 0xF0 ? 3 : -1;
        int ok = n >= 0;
        for (int i = 1; ok && i <= n; i++) if ((r[i] & 0xC0) != 0x80) ok = 0;
        if (n < 0 && (*r & 0xC0) == 0x80) { r++; continue; }               /* a stray continuation byte */
        if (!ok) { r++; while ((*r & 0xC0) == 0x80) r++; continue; }    /* an incomplete character */
        for (int i = 0; i <= n; i++) *w++ = *r++;
    }
    *w = 0;
}
static void note(ps_t *s, const char *fmt, ...)
{
    mtest_profile *p = s->p; char b[160];
    va_list ap; va_start(ap, fmt); int r = vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (r >= (int)sizeof b) memcpy(b + u8_cut(b, sizeof b - 1, sizeof b - 4), "...", 4);   /* a cut note ends with "..." */
    u8_fix(b);
    if (p->nnote < MTP_MAX_NOTES - 1) snprintf(p->note[p->nnote++], sizeof p->note[0], "%s", b);
    else if (p->nnote == MTP_MAX_NOTES - 1) snprintf(p->note[p->nnote++], sizeof p->note[0], "(more notes are not shown)");
}
static int keyidx(const char *const *tab, int n, const char *k)
{
    for (int i = 0; i < n; i++) if (!strcasecmp(tab[i], k)) return i;
    return -1;
}
/* v cut to max bytes, never inside a UTF-8 character; a cut one ends with "..." */
static const char *cut(char *d, size_t dn, const char *v, int max)
{
    size_t l = strlen(v), k = u8_cut(v, l, (size_t)max);
    snprintf(d, dn, "%.*s%s", (int)k, v, k < l ? "..." : "");
    return d;
}
static void clip(char *d, size_t dn, const char *v) { cut(d, dn, v, 60); }
/* v copied into d[dn] whole or cut at a character boundary, without "...": test_id, written back to .srsmt as it is */
static void u8_copy(char *d, size_t dn, const char *v)
{
    if (!dn) return;
    size_t k = u8_cut(v, strlen(v), dn - 1);
    memcpy(d, v, k); d[k] = 0;
}

/* A value error: "Step3 ChunkMB=abc: not a number" (+ " (line N)" when line > 0). */
static int vbad(ps_t *s, int line, const char *sec, const char *key, const char *val, const char *msg)
{
    char v[72]; clip(v, sizeof v, val);
    if (line > 0) put(s->why, s->wn, "%s %s=%s: %s (line %d)", sec, key, v, msg, line);
    else put(s->why, s->wn, "%s %s=%s: %s", sec, key, v, msg);
    return -1;
}
/* strtoull base 0, the whole value consumed. 0 ok, 1 not a number, 2 overflow. */
static int pnum_x(const char *v, unsigned long long *u, int *neg, int dec)
{
    *neg = 0; *u = 0;
    const char *q = v;
    if (*q == '-') { *neg = 1; q++; } else if (*q == '+') q++;
    if (!isdigit((unsigned char)*q)) return 1;
    if (dec) while (q[0] == '0' && isdigit((unsigned char)q[1])) q++;       /* TM5: 010 is ten, not octal 8 */
    char *e; errno = 0;
    unsigned long long r = strtoull(q, &e, 0);
    if (*e) return 1;
    if (errno == ERANGE) return 2;
    *u = r; return 0;
}
static int pnum(const char *v, unsigned long long *u, int *neg) { return pnum_x(v, u, neg, 0); }
static int get_int(ps_t *s, int line, const char *sec, const char *key, const char *val, long long lo, long long hi, long long *out)
{
    unsigned long long u; int neg, r = pnum_x(val, &u, &neg, s->t5);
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
    unsigned long long u; int neg, r = pnum_x(val, &u, &neg, s->t5);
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
    t->rounds = 4; t->stride_s = 3; t->wait_s = MTEST_FADE_WAIT_DEFAULT_S;   /* stride: s0 = 3 (Task 3 rule); fade Wait 60 (spec 5.2) */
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
        if (i < MT_NTESTS) { t->test = i; t->unavailable[0] = 0; t->test_id[0] = 0; }
        else {
            t->test = MT_NONE; u8_copy(t->test_id, sizeof t->test_id, val);
            char c50[64]; snprintf(t->unavailable, sizeof t->unavailable, "Test '%s' is not known to this SRS version", cut(c50, sizeof c50, val, 50));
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
    if (n > MTP_MAX_FILE) { put(why, wn, "not a profile: the file is larger than 256 KiB"); return -1; }   /* before any malloc or hash */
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
        else if (t->test_id[0]) sb_add(&o, "Test=%s\n", clean(t->test_id, tmp, sizeof tmp));   /* an id SRS does not know, as written */
        /* no Test= line at all: the step had none, and writes none */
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
    if (!p) return -1;
    if (!id) { memset(p, 0, sizeof *p); return -1; }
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


/* ---------------------------------------------------------------- TestMem5 .cfg import (spec 6.3-6.5) */
/* Only the layout of the file is used (clean-room): what a number means is SRS's own reading, written out in 6.4 and
 * labelled "approximated" in the import sheet. */

enum { T5_NONE, T5_MAIN, T5_GLOBAL, T5_TEST, T5_OTHER };
#define MAX_SHIFT (1LL << 30)

/* "0, 2-3, 7": runs of consecutive numbers (flag[] set) */
void mtp_ranges(const unsigned char *flag, int n, char *d, size_t dn)
{
    size_t l = 0;
    if (!d || !dn) return;
    d[0] = 0;
    for (int i = 0; i < n; ) {                      /* whole entries only; a cut list ends with ", ..." */
        if (!flag[i]) { i++; continue; }
        int j = i; while (j + 1 < n && flag[j + 1]) j++;
        char e[32]; int w = j > i ? snprintf(e, sizeof e, "%s%d-%d", l ? ", " : "", i, j) : snprintf(e, sizeof e, "%s%d", l ? ", " : "", i);
        int more = 0; for (int q = j + 1; q < n; q++) if (flag[q]) { more = 1; break; }
        if (l + (size_t)w + (more ? 5 : 0) >= dn) { if (l + 5 < dn) memcpy(d + l, ", ...", 6); else if (dn > 4) memcpy(d + dn - 4, "...", 4); return; }
        memcpy(d + l, e, (size_t)w + 1); l += (size_t)w; i = j + 1;
    }
}

static void t5_timesuffix(char *d, size_t dn, int time_pct)
{
    size_t l = strlen(d);
    if (time_pct != 100 && l + 20 < dn) snprintf(d + l, dn - l, ", Time %d %%", time_pct);
}
static void chunk_text(char *d, size_t dn, long mb)
{
    size_t l = strlen(d);
    if (mb > 0) snprintf(d + l, dn - l, ", %ld MB chunks", mb); else snprintf(d + l, dn - l, ", whole area");
}
/* What SRS runs for a step, in words ("Fixed pattern 0x..., rotation 44, ..."). isa = the name wide-move will run at. */
static void describe_srs(const mtest_step *t, const char *isa, char *d, size_t dn)
{
    d[0] = 0;
    if (t->unavailable[0]) {                        /* "TM5 test 'X' has no SRS version - skipped", as the step says */
        size_t l = strlen(t->unavailable);
        snprintf(d, dn, "%s%s", t->unavailable, l >= 7 && !strcmp(t->unavailable + l - 7, "skipped") ? "" : " - skipped");
        return;
    }
    if (t->test < 0 || t->test >= MT_NTESTS) { snprintf(d, dn, "no test"); return; }
    switch (t->test) {
    case MT_PATTERN:
        snprintf(d, dn, "Fixed pattern 0x%016llX", t->pattern);
        if (t->rot) { size_t l = strlen(d); snprintf(d + l, dn - l, ", rotation %d", t->rot); }
        if (t->reverse_verify) { size_t l = strlen(d); snprintf(d + l, dn - l, ", reverse verify"); }
        chunk_text(d, dn, t->chunk_mb); break;
    case MT_MOVING_INV:
        snprintf(d, dn, "Moving inversions, rotation %d", t->rot);
        if (t->reverse_verify) { size_t l = strlen(d); snprintf(d + l, dn - l, ", reverse verify"); }
        chunk_text(d, dn, t->chunk_mb); break;
    case MT_RANDOM:
        snprintf(d, dn, "Random data, seed 0x%llX", t->seed);
        if (t->rot) { size_t l = strlen(d); snprintf(d + l, dn - l, ", rotation %d", t->rot); }
        if (t->reverse_verify) { size_t l = strlen(d); snprintf(d + l, dn - l, ", reverse verify"); }
        chunk_text(d, dn, t->chunk_mb); break;
    case MT_RANDOM_INV:
        snprintf(d, dn, "Random and inverse, seed 0x%llX, rotation %d", t->seed, t->rot);
        chunk_text(d, dn, t->chunk_mb); break;
    case MT_BLOCK_MOVE:
        if (t->shift_k) snprintf(d, dn, "Block move, shift %ld line%s", t->shift_k, t->shift_k == 1 ? "" : "s"); else snprintf(d, dn, "Block move, mirrored order");
        break;
    case MT_WIDE_MOVE:
        if (t->isa != CM_ISA_AUTO) isa = mtest_isa_name(mtest_resolve_isa(t->isa, NULL, 0));   /* forced: what it runs at (M6) */
        snprintf(d, dn, "Wide move (%s), ", isa && *isa ? isa : "widest ISA");
        { size_t l = strlen(d);
          if (t->shift_k) snprintf(d + l, dn - l, "shift %ld line%s", t->shift_k, t->shift_k == 1 ? "" : "s"); else snprintf(d + l, dn - l, "mirrored order"); }
        break;
    case MT_FADE: snprintf(d, dn, "Refresh hold, 2 x %d s", mtest_fade_wait_s(t)); break;
    default:
        snprintf(d, dn, "%s", mtest_test_name[t->test]);
        if (t->chunk_mb > 0) chunk_text(d, dn, t->chunk_mb);
    }
}

static void unavail(mtest_step *t, const char *id)
{
    char c[64]; snprintf(t->unavailable, sizeof t->unavailable, "TM5 test '%s' has no SRS version - skipped", cut(c, sizeof c, id, 50));
    u8_copy(t->test_id, sizeof t->test_id, id);
    t->test = MT_NONE;
}

/* 6.4, rule by rule. PM = Pattern Mode, P0/P1 = Pattern Param0/1, Par = Parameter, Blk = Test Block Size. */
static void t5_map(ps_t *s, const struct t5test *x, int num, mtest_step *t)
{
    step_defaults(t, num);
    t->enabled = x->enable; t->time_pct = x->time_pct; t->wait_s = MTEST_FADE_WAIT_DEFAULT_S; t->mapping = MTM_APPROX;
    const char *fn = x->func;
    if (!strcasecmp(fn, "SimpleTest")) {
        t->chunk_mb = x->blk;
        int wide = x->p0 > 0xFFFFFFFFULL || x->p1 > 0xFFFFFFFFULL;
        if (x->pm == 0 && (x->p0 || x->p1)) {
            t->test = MT_PATTERN; t->have_pattern = 1;
            t->pattern = (x->p1 & 0xFFFFFFFFULL) << 32 | (x->p0 & 0xFFFFFFFFULL);
            t->rot = (int)(x->par & 63); t->reverse_verify = x->par >= 256;
            if (wide) {
                if (x->p0 > 0xFFFFFFFFULL) note(s, "Test%d Pattern Param0=%s: upper bits not used", num, x->rp0);
                if (x->p1 > 0xFFFFFFFFULL) note(s, "Test%d Pattern Param1=%s: upper bits not used", num, x->rp1);
            }
        } else if (x->pm == 0) {
            t->test = MT_MOVING_INV; t->rot = (int)(x->par & 63); t->reverse_verify = x->par >= 256;
        } else if (x->pm == 1 || x->pm == 2) {
            t->test = x->pm == 1 ? MT_RANDOM : MT_RANDOM_INV;
            t->seed = (x->p0 || x->p1) ? (mtest_mix64(x->p1) ^ x->p0) : mtest_mix64(0x544D35ULL ^ (unsigned)num);
            if (x->pm == 1) { t->rot = (int)(x->par & 63); t->reverse_verify = x->par >= 256; }
            else t->rot = (int)(x->par % 64);
        } else {
            char id[40]; snprintf(id, sizeof id, "SimpleTest PM %d", x->pm); unavail(t, id);
        }
    } else if (!strcasecmp(fn, "MirrorMove") || !strcasecmp(fn, "MirrorMove128")) {
        int wide = !strcasecmp(fn, "MirrorMove128");
        t->test = wide ? MT_WIDE_MOVE : MT_BLOCK_MOVE; t->isa = CM_ISA_AUTO;
        if (x->par > (unsigned long long)MAX_SHIFT) {
            t->shift_k = (long)MAX_SHIFT;
            note(s, "Test%d Parameter=%s: shift kept within 0..%lld (%lld used)", num, x->rpar, MAX_SHIFT, MAX_SHIFT);
        } else t->shift_k = (long)x->par;
    } else if (!strcasecmp(fn, "RefreshStable")) {
        t->test = MT_FADE; t->have_pattern = 1;
        if (x->p0 || x->p1) {
            t->pattern = (x->p1 & 0xFFFFFFFFULL) << 32 | (x->p0 & 0xFFFFFFFFULL);
            if (x->p0 > 0xFFFFFFFFULL) note(s, "Test%d Pattern Param0=%s: upper bits not used", num, x->rp0);
            if (x->p1 > 0xFFFFFFFFULL) note(s, "Test%d Pattern Param1=%s: upper bits not used", num, x->rp1);
        } else t->pattern = 0x5555555555555555ULL;
    } else unavail(t, fn[0] ? fn : "(none)");
    /* the line as written, and the line SRS runs */
    if (!strcasecmp(fn, "SimpleTest")) {
        char blk[24]; if (x->blk > 0) snprintf(blk, sizeof blk, "%ld MB", x->blk); else snprintf(blk, sizeof blk, "whole area");
        char c0[32], c1[32], c2[32];
        snprintf(t->src_line, sizeof t->src_line, "SimpleTest PM %d, P0 %s, P1 %s, Par %s, %s", x->pm, cut(c0, sizeof c0, x->rp0, 24),
                 cut(c1, sizeof c1, x->rp1, 24), cut(c2, sizeof c2, x->rpar, 24), blk);
    } else if (!strcasecmp(fn, "MirrorMove") || !strcasecmp(fn, "MirrorMove128")) {
        char c2[32]; snprintf(t->src_line, sizeof t->src_line, "%s, Parameter %s", fn, cut(c2, sizeof c2, x->rpar, 24));
    } else { char cf[96]; snprintf(t->src_line, sizeof t->src_line, "%s", fn[0] ? cut(cf, sizeof cf, fn, 80) : "(no Function)"); }
    t5_timesuffix(t->src_line, sizeof t->src_line, x->time_pct);
    describe_srs(t, NULL, t->srs_line, sizeof t->srs_line);
}

static int t5_sequence(ps_t *s, int line, const char *val)
{
    char *c = strdup(val), *save = NULL; int rc = 0;
    if (!c) { put(s->why, s->wn, "out of memory"); return -1; }
    s->t5nseq = 0; s->t5have_seq = 1; s->t5seqline = line;
    for (char *t = strtok_r(c, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
        char *e = trim(t);
        unsigned long long u; int neg;
        if (pnum_x(e, &u, &neg, 1) || neg || u > 1000000) {
            char v[72]; clip(v, sizeof v, e);
            put(s->why, s->wn, "Main Section Test Sequence: '%s' is not a test number (line %d)", v, line);
            rc = -1; break;
        }
        if (s->t5nseq >= MTP_MAX_SEQ) {
            put(s->why, s->wn, "Main Section Test Sequence: more than %d entries (line %d)", MTP_MAX_SEQ, line); rc = -1; break;
        }
        s->t5seq[s->t5nseq++] = (int)u;
    }
    free(c);
    if (!rc && !s->t5nseq) s->t5have_seq = 0;                    /* "Test Sequence=" with nothing after it = not given */
    return rc;
}

static int t5_u64(ps_t *s, int line, const char *sec, const char *key, const char *val, unsigned long long *u, char *raw)
{
    snprintf(raw, 32, "%.31s", val);
    return get_u64(s, line, sec, key, val, u);
}

static int t5_main(ps_t *s, int line, const char *key, const char *val)
{
    mtest_profile *p = s->p; long long v;
    if (!strcasecmp(key, "Config Name")) { snprintf(s->t5name, sizeof s->t5name, "%s", val); return 0; }   /* cut when shown */
    if (!strcasecmp(key, "Config Author")) { cut(p->author, sizeof p->author, val, (int)sizeof p->author - 4); return 0; }
    if (!strcasecmp(key, "Cores")) { if (get_int(s, line, "Main Section", key, val, 0, MAX_WORKERS, &v)) return -1; p->workers = (int)v; return 0; }
    if (!strcasecmp(key, "Tests")) {
        if (get_int(s, line, "Main Section", key, val, 1, MTP_MAX_STEPS, &v)) return -1;
        s->t5tests = (int)v; s->t5have_tests = 1; return 0;
    }
    if (!strcasecmp(key, "Time (%)")) { if (get_int(s, line, "Main Section", key, val, 1, MAX_TIME_PCT, &v)) return -1; p->time_pct = (int)v; return 0; }
    if (!strcasecmp(key, "Cycles")) { if (get_int(s, line, "Main Section", key, val, 0, 9999, &v)) return -1; p->cycles = (int)v; return 0; }
    if (!strcasecmp(key, "Test Sequence")) return t5_sequence(s, line, val);
    if (!strcasecmp(key, "Language")) return 0;                                     /* listed as not used */
    note(s, "Main Section %.40s=%.60s: not used by this SRS version", key, val);
    return 0;
}

static int t5_global(ps_t *s, int line, const char *key, const char *val)
{
    mtest_profile *p = s->p; long long v;
    static const char *const unused[] = { "Channels", "Interleave Type", "Single DIMM width", "Operation Block", "Capable", "Debug Level" };
    for (size_t i = 0; i < sizeof unused / sizeof *unused; i++) if (!strcasecmp(key, unused[i])) return 0;
    if (!strcasecmp(key, "Testing Window Size (Mb)")) { if (get_int(s, line, "Global Memory Setup", key, val, 0, MAX_MB, &v)) return -1; p->per_worker_max_mb = (long)v; return 0; }
    if (!strcasecmp(key, "Reserved Memory for Windows (Mb)")) { if (get_int(s, line, "Global Memory Setup", key, val, 0, MAX_MB, &v)) return -1; p->headroom_mb = (long)v; return 0; }
    if (!strcasecmp(key, "Lock Memory Granularity (Mb)")) {
        if (get_int(s, line, "Global Memory Setup", key, val, 0, MAX_MB, &v)) return -1;
        long w = v < 1 ? 1 : v > 1024 ? 1024 : (long)v;
        if (w != v) note(s, "Global Memory Setup Lock Memory Granularity (Mb)=%.30s: kept within 1..1024 (%ld used)", val, w);
        p->lock_gran_mb = w; return 0;
    }
    note(s, "Global Memory Setup %.40s=%.60s: not used by this SRS version", key, val);
    return 0;
}

static int t5_test(ps_t *s, int line, const char *key, const char *val)
{
    struct t5test *x = &s->t5x[s->cur]; char sec[16]; long long v;
    snprintf(sec, sizeof sec, "Test%d", s->cur);
    if (!strcasecmp(key, "Enable")) { if (get_int(s, line, sec, key, val, 0, 1000000, &v)) return -1; x->enable = v != 0; return 0; }
    if (!strcasecmp(key, "Time (%)")) { if (get_int(s, line, sec, key, val, 1, MAX_TIME_PCT, &v)) return -1; x->time_pct = (int)v; return 0; }
    if (!strcasecmp(key, "Function")) { snprintf(x->func, sizeof x->func, "%s", val); return 0; }
    if (!strcasecmp(key, "Pattern Mode")) { if (get_int(s, line, sec, key, val, 0, 1000000, &v)) return -1; x->pm = (int)v; return 0; }
    if (!strcasecmp(key, "Pattern Param0")) return t5_u64(s, line, sec, key, val, &x->p0, x->rp0);
    if (!strcasecmp(key, "Pattern Param1")) return t5_u64(s, line, sec, key, val, &x->p1, x->rp1);
    if (!strcasecmp(key, "Parameter")) return t5_u64(s, line, sec, key, val, &x->par, x->rpar);
    if (!strcasecmp(key, "Test Block Size (Mb)")) { if (get_int(s, line, sec, key, val, 0, 65536, &v)) return -1; x->blk = (long)v; return 0; }
    if (!strcasecmp(key, "DLL Name")) return 0;                                      /* listed as not used */
    note(s, "%s %.40s=%.60s: not used by this SRS version", sec, key, val);
    return 0;
}

static int t5_cb(void *ud, int what, int line, const char *section, const char *key, const char *value)
{
    ps_t *s = ud;
    if (what == MTI_NOTE) {
        if (section && !section[0]) return 0;                    /* an odd line before the first section = a header line */
        note(s, "%s", value); return 0;
    }
    if (what == MTI_SECTION) {
        s->t5seen = 1;
        if (!strcasecmp(section, "Main Section")) { s->t5sect = T5_MAIN; return 0; }
        if (!strcasecmp(section, "Global Memory Setup")) { s->t5sect = T5_GLOBAL; return 0; }
        if (!strcasecmp(section, "Window Position")) { s->t5sect = T5_OTHER; return 0; }       /* listed as not used */
        if (!strncasecmp(section, "Test", 4) && isdigit((unsigned char)section[4])) {
            char *e; unsigned long num = strtoul(section + 4, &e, 10);
            if (!*e && strlen(section + 4) <= 3 && num < MTP_MAX_STEPS) {
                s->t5sect = T5_TEST; s->cur = (int)num;
                if (s->have[num]) note(s, "line %d: [Test%lu] appears twice, its keys are merged", line, num);
                else {
                    s->have[num] = 1; struct t5test *x = &s->t5x[num];
                    memset(x, 0, sizeof *x); x->line = line; x->enable = 1; x->time_pct = 100;
                    strcpy(x->rp0, "0"); strcpy(x->rp1, "0"); strcpy(x->rpar, "0");     /* an absent key reads as 0 */
                    if ((int)num > s->t5maxn) s->t5maxn = (int)num;
                }
                return 0;
            }
            if (!*e) { note(s, "line %d: %.40s: only tests 0..%d are read", line, section, MTP_MAX_STEPS - 1); s->t5sect = T5_OTHER; return 0; }
        }
        s->t5sect = T5_OTHER;
        if (strcmp(section, "?")) note(s, "line %d: section [%.40s] is not used by this SRS version", line, section);
        return 0;
    }
    if (!section[0] || !strcmp(section, "?")) return 0;         /* header lines (Key=Value ones too) and keys of a broken section */
    switch (s->t5sect) {
    case T5_MAIN: return t5_main(s, line, key, value);
    case T5_GLOBAL: return t5_global(s, line, key, value);
    case T5_TEST: return t5_test(s, line, key, value);
    default: return 0;
    }
}

static int is_tm5_header(const char *text, size_t n)
{
    size_t i = 0;
    if (n >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3)) i = 3;
    while (i < n && isspace((unsigned char)text[i])) i++;
    return n - i >= 23 && !strncasecmp(text + i, "Memory Test config file", 23);
}

int mtp_parse_tm5(const char *text, size_t n, const char *path, mtest_profile *p, char *why, size_t wn)
{
    if (why && wn) why[0] = 0;
    memset(p, 0, sizeof *p);
    if (n > MTP_MAX_FILE) { put(why, wn, "not a profile: the file is larger than 256 KiB"); return -1; }
    if (!is_tm5_header(text, n)) {
        put(why, wn, "not a TestMem5 config (the first line should start with \"Memory Test config file\")"); return -1;
    }
    ps_t *s = calloc(1, sizeof *s);
    if (!s) { put(why, wn, "out of memory"); return -1; }
    s->p = p; s->why = why; s->wn = wn; s->t5 = 1;
    p->kind = MTK_TM5; p->cycles = 1; p->time_pct = 100; p->lock = 1; p->huge = 1; p->lock_gran_mb = 16;
    snprintf(p->source, sizeof p->source, "%s", path ? path : "");
    int bad = 0;
    p->text = malloc(n + 1);
    if (!p->text) { put(why, wn, "out of memory"); bad = 1; }
    else {
        if (n) memcpy(p->text, text, n);
        p->text[n] = 0; p->textlen = n; p->hash = fnv1a(text, n);
        if (mtini_read_lenient(p->text, n, t5_cb, s, why, wn)) bad = 1;
    }
    if (!bad) {
        int tests = s->t5tests;
        if (!s->t5have_tests) {
            tests = s->t5maxn + 1;
            if (s->t5maxn || s->have[0]) note(s, "No Tests= line: the highest [TestN] section sets the count (%d)", tests);
        }
        int ndef = 0; unsigned char def[MTP_MAX_STEPS] = { 0 };
        for (int i = 0; i < tests && i < MTP_MAX_STEPS; i++) if (s->have[i]) { def[i] = 1; ndef++; }
        if (!ndef) {
            put(why, wn, "no [Test0]..[Test%d] section below Tests=%d (not a TestMem5 config?)", tests > 0 ? tests - 1 : 0, tests); bad = 1;
        } else {
            int idx[MTP_MAX_STEPS];
            for (int i = 0; i < MTP_MAX_STEPS; i++) {
                idx[i] = -1;
                if (!def[i]) continue;
                idx[i] = p->nstep; t5_map(s, &s->t5x[i], i, &p->step[p->nstep]); p->nstep++;
            }
            char rg[160];
            if (s->t5have_seq) {
                char list[120] = ""; int nskip = 0, lcut = 0; unsigned char dis[MTP_MAX_STEPS] = { 0 }, inseq[MTP_MAX_STEPS] = { 0 };
                size_t l = 0;
                for (int i = 0; i < s->t5nseq; i++) {
                    int e = s->t5seq[i];
                    if (e < MTP_MAX_STEPS) inseq[e] = 1;
                    if (e >= tests || e >= MTP_MAX_STEPS || !def[e]) {
                        if (lcut) { nskip++; continue; }
                        if (l + 16 < sizeof list) { int w = snprintf(list + l, sizeof list - l, "%s%d", nskip ? ", " : "", e); l += (size_t)w; }
                        else { snprintf(list + l, sizeof list - l, ", ..."); lcut = 1; }     /* a cut list ends with "..." */
                        nskip++;
                    }
                }
                if (nskip) {
                    mtp_ranges(def, MTP_MAX_STEPS, rg, sizeof rg);
                    note(s, "Sequence %s %s skipped: this profile defines tests %s only", nskip > 1 ? "entries" : "entry", list, rg);
                }
                for (int i = 0; i < s->t5nseq; i++) {
                    int e = s->t5seq[i];
                    if (e >= tests || e >= MTP_MAX_STEPS || !def[e]) continue;
                    if (!s->t5x[e].enable) {
                        if (!dis[e]) { dis[e] = 1; note(s, "Sequence entry %d skipped: Test%d has Enable=0", e, e); }
                    } else p->seq[p->nseq++] = idx[e];
                }
                unsigned char rest[MTP_MAX_STEPS] = { 0 }; int nrest = 0;
                for (int i = 0; i < MTP_MAX_STEPS; i++) if (def[i] && !inseq[i]) { rest[i] = 1; nrest++; }
                if (nrest) {
                    mtp_ranges(rest, MTP_MAX_STEPS, rg, sizeof rg);
                    note(s, nrest > 1 ? "Tests %s are defined but not in the sequence." : "Test %s is defined but not in the sequence.", rg);
                }
            } else {
                note(s, "No Test Sequence line: every enabled test runs once, in number order");
                for (int i = 0; i < p->nstep; i++) if (p->step[i].enabled) p->seq[p->nseq++] = i;
            }
        }
    }
    char cname[96]; snprintf(cname, sizeof cname, "%s", s->t5name[0] ? s->t5name : "Unnamed TM5 profile");
    free(s);
    if (bad) { mtp_free(p); return -1; }
    const char *b = path ? strrchr(path, '/') : NULL; b = b ? b + 1 : (path ? path : "");
    char cn[72], ca[40], cb[48];
    snprintf(p->name, sizeof p->name, "%s%s%s (TM5 file %s)", cut(cn, sizeof cn, cname, 60), p->author[0] ? " @" : "",
             cut(ca, sizeof ca, p->author, 30), cut(cb, sizeof cb, b, 40));
    snprintf(p->desc, sizeof p->desc, "Imported from a TestMem5 config. SRS's tests, laid out like it; not the same tests as TestMem5.");
    return 0;
}

/* ---------------------------------------------------------------- loading by content */

int mtp_load(const char *path, mtest_profile *p, char *why, size_t wn)
{
    if (why && wn) why[0] = 0;
    memset(p, 0, sizeof *p);
    FILE *f = fopen(path, "rb");
    if (!f) { put(why, wn, "cannot open %s: %s", path, strerror(errno)); return -1; }
    char *t = malloc(MTP_MAX_FILE + 1);
    if (!t) { fclose(f); put(why, wn, "out of memory"); return -1; }
    size_t n = fread(t, 1, MTP_MAX_FILE + 1, f);
    int err = ferror(f); fclose(f);
    if (err) { free(t); put(why, wn, "cannot read %s", path); return -1; }
    int r;
    if (n > MTP_MAX_FILE) { put(why, wn, "not a profile: the file is larger than 256 KiB"); r = -1; }
    else if (is_tm5_header(t, n)) r = mtp_parse_tm5(t, n, path, p, why, wn);
    else r = mtp_parse_srs(t, n, path, p, why, wn);
    free(t);
    return r;
}

/* ---------------------------------------------------------------- the import sheet (6.4 layout) */

static void rtrim_lines(char *b)
{
    char *w = b, *r = b;
    while (*r) {
        const char *e = strchr(r, '\n'); size_t len = e ? (size_t)(e - r) : strlen(r), k = len;
        while (k && r[k - 1] == ' ') k--;
        memmove(w, r, k); w += k;
        if (e) *w++ = '\n';
        r += len + (e ? 1 : 0);
    }
    *w = 0;
}

int mtp_summary(const mtest_profile *p, int cpus_allowed, const char *isa_name, char *b, size_t bn)
{
    if (!b || !bn) return 0;
    sb_t o = { 0 };
    int tm5 = p->kind == MTK_TM5;
    sb_add(&o, " %s\n", p->name);
    if (tm5) sb_add(&o, " SRS's tests, laid out like this TestMem5 profile - not the same tests as TestMem5.\n");
    sb_add(&o, " Sequence ");
    for (int i = 0; i < p->nseq; i++) sb_add(&o, "%s%d", i ? "," : "", p->step[p->seq[i]].num);
    if (!p->nseq) sb_add(&o, "(none)");
    if (p->cycles) sb_add(&o, "  x %d cycle%s", p->cycles, p->cycles == 1 ? "" : "s"); else sb_add(&o, "  until Stop");
    sb_add(&o, ", time x%g (%d %%)     ", p->time_pct / 100.0, p->time_pct);
    int w = p->workers ? p->workers : cpus_allowed;
    sb_add(&o, "%d worker%s", w, w == 1 ? "" : "s");
    if (p->per_worker_max_mb > 0) sb_add(&o, ", up to %ld MB each", p->per_worker_max_mb);
    sb_add(&o, "\n");
    for (int i = 0; i < p->nseq; i++) {
        const mtest_step *t = &p->step[p->seq[i]];
        char srs[200]; describe_srs(t, isa_name, srs, sizeof srs);
        const char *lab = t->unavailable[0] ? "" : t->mapping == MTM_APPROX ? "approximated" : t->mapping == MTM_UNUSED ? "not used" : "";
        if (t->src_line[0]) sb_add(&o, "   Step %-2d %-64s -> %-62s %s\n", t->num, t->src_line, srs, lab);
        else sb_add(&o, "   Step %-2d %s\n", t->num, srs);
    }
    {   /* M6: a forced vector width this CPU lacks runs at its best one ("AVX-512 not on this CPU: run with AVX2") */
        unsigned seen = 0;
        for (int i = 0; i < p->nseq; i++) {
            const mtest_step *t = &p->step[p->seq[i]];
            if (t->test != MT_WIDE_MOVE || t->unavailable[0] || t->isa <= CM_ISA_AUTO || t->isa > CM_ISA_AVX512 || (seen & (1u << t->isa))) continue;
            seen |= 1u << t->isa;
            char isan[96]; mtest_resolve_isa(t->isa, isan, sizeof isan);
            if (isan[0]) sb_add(&o, " %s\n", isan);
        }
    }
    if (tm5) {
        sb_add(&o, " Mapped as-is: sequence, cycles, time scale, chunk sizes, workers (");
        if (p->workers) sb_add(&o, "Cores=%d", p->workers); else sb_add(&o, "Cores=0 -> %d", cpus_allowed);
        sb_add(&o, ")");
        if (p->per_worker_max_mb > 0) sb_add(&o, ", window %ld MB per worker (limit)", p->per_worker_max_mb);
        sb_add(&o, ", lock step %ld MB.\n", p->lock_gran_mb);
        if (p->headroom_mb > 0)
            sb_add(&o, " Approximated: reserved memory %ld MB (SRS keeps the larger of this and its own minimum).\n", p->headroom_mb);
        sb_add(&o, " Not used: Channels, Interleave Type, DIMM width, Operation Block, Capable, Debug Level, Language, DLL Name, window position, header lines.\n");
    }
    for (int i = 0; i < p->nnote; i++) sb_add(&o, " %s\n", p->note[i]);
    if (tm5 && mtp_runnable(p)) {
        int fired = 0, rnd = 0, dup = 0; unsigned char seen[MTP_MAX_STEPS] = { 0 };
        int idx[MTP_MAX_SEQ], nidx = 0;
        for (int i = 0; i < p->nseq; i++) {
            int k = p->seq[i];
            const mtest_step *t = &p->step[k];
            if (seen[k] || !t->enabled || t->test == MT_NONE || t->unavailable[0]) continue;
            seen[k] = 1; idx[nidx++] = k;
            if (t->test == MT_RANDOM || t->test == MT_RANDOM_INV) rnd = 1;
        }
        for (int i = 0; i < nidx && !dup; i++) for (int j = i + 1; j < nidx; j++) {
            const mtest_step *a = &p->step[idx[i]], *c = &p->step[idx[j]];
            int rndt = a->test == MT_RANDOM || a->test == MT_RANDOM_INV;   /* random data: a new seed is a new test */
            if (a->test == c->test && a->shift_k == c->shift_k && a->pattern == c->pattern && (!rndt || a->seed == c->seed)) { dup = 1; break; }
        }
        /* the window is information here; the RAM-aware warning is the start check's (it knows MemAvailable) */
        if (p->per_worker_max_mb > 0)
            sb_add(&o, " This profile limits memory per worker (%ld MB); SRS checks against your RAM before the start.\n", p->per_worker_max_mb);
        if (!rnd) { sb_add(&o, " No random-data steps.\n"); fired = 1; }
        if (dup) { sb_add(&o, " Several steps differ only in rotation or chunk size.\n"); fired = 1; }
        if (fired) sb_add(&o, " Use SRS's Heavy or Extreme for a sign-off run.\n");
    }
    if (o.oom || !o.b) { free(o.b); b[0] = 0; return 0; }
    rtrim_lines(o.b);
    snprintf(b, bn, "%s", o.b);
    free(o.b);
    return (int)strlen(b);
}

/* ---------------------------------------------------------------- the user folder and the lists */

int mtp_user_dir(char *b, size_t n, int mk)
{
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    char base[400];
    if (x && x[0] == '/') snprintf(base, sizeof base, "%s", x);
    else if (h && h[0] == '/') snprintf(base, sizeof base, "%s/.config", h);
    else return -1;
    char d1[460], d2[480];
    int r = snprintf(b, n, "%s/srs/memtest", base);
    if (r < 0 || (size_t)r >= n) { if (n) b[0] = 0; return -1; }
    snprintf(d1, sizeof d1, "%s/srs", base); snprintf(d2, sizeof d2, "%s", b);
    if (mk) {
        if (mkdir(base, 0700) && errno != EEXIST) return -1;
        if (mkdir(d1, 0700) && errno != EEXIST) return -1;
        if (mkdir(d2, 0700) && errno != EEXIST) return -1;
        struct stat st;
        if (stat(d2, &st) || !S_ISDIR(st.st_mode)) return -1;
        if ((st.st_mode & 0777) != 0700 && chmod(d2, 0700)) return -1;
    }
    return 0;
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
int mtp_user_list(char (*paths)[512], int max)
{
    char dir[512];
    if (max <= 0 || mtp_user_dir(dir, sizeof dir, 0)) return 0;
    DIR *d = opendir(dir);
    if (!d) return 0;
    char **names = NULL; int nn = 0, cap = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l <= 6 || strcmp(e->d_name + l - 6, ".srsmt")) continue;
        if (strlen(dir) + 1 + l >= 512) continue;
        if (nn == cap) { cap = cap ? cap * 2 : 16; char **nb = realloc(names, (size_t)cap * sizeof *names); if (!nb) break; names = nb; }
        names[nn] = strdup(e->d_name); if (names[nn]) nn++;
    }
    closedir(d);
    if (nn) qsort(names, (size_t)nn, sizeof *names, cmp_str);
    int out = 0;
    for (int i = 0; i < nn; i++) { if (out < max) snprintf(paths[out++], 512, "%s/%s", dir, names[i]); free(names[i]); }
    free(names);
    return out;
}

int mtp_recent_push(char (*list)[512], int n, int max, const char *path)
{
    if (!path || !path[0] || strlen(path) >= 512 || max <= 0) return n;
    if (n > max) n = max;
    if (n < 0) n = 0;
    int k = n;
    for (int i = 0; i < n; i++) if (!strcmp(list[i], path)) { k = i; break; }
    if (k == n) { if (n < max) n++; k = n - 1; }                   /* new: the oldest falls off when the list is full */
    memmove(list[1], list[0], (size_t)k * 512);
    snprintf(list[0], 512, "%s", path);
    return n;
}

int mtp_recent_prune(char (*list)[512], int n)
{
    int w = 0;
    for (int i = 0; i < n; i++) if (!access(list[i], F_OK)) { if (w != i) memcpy(list[w], list[i], 512); w++; }
    return w;
}
