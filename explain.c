/* SPDX-License-Identifier: GPL-3.0-or-later */
/* explain.c - "Problems and errors" (SRS 3.1): the explanation list (data/explain/AREA.txt, compiled in), its loader and
 * checks, the matcher, the device lookup and the read-only log readers. See explain.h for the format and the rules.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE   /* qsort_r, strcasestr, pipe2 */
#include "explain.h"
#include "tjson.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <regex.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* the list as shipped: { file name, file text } pairs made by tools/gen_explain.py from data/explain/AREA.txt */
static const struct { const char *name, *text; } ex_files[] = {
#include "explain_data.inc"
    { NULL, NULL }
};

static const char *const lv_word[EX_NLEVEL] = { "Harmless", "Worth a look", "Fix soon", "Serious" };
static const char *const lv_key[EX_NLEVEL] = { "harmless", "worth-a-look", "fix-soon", "serious" };

const char *ex_level_word(int l) { return l >= 0 && l < EX_NLEVEL ? lv_word[l] : "Unknown"; }
const char *ex_level_key(int l) { return l >= 0 && l < EX_NLEVEL ? lv_key[l] : "unknown"; }
const char *ex_prio_word(int p)
{
    static const char *const w[8] = { "emergency", "alert", "critical", "error", "warning", "notice", "info", "debug" };
    return p >= 0 && p < 8 ? w[p] : "no level";
}
const char *ex_period_word(int p)
{
    static const char *const w[EX_NPERIOD] = { "this start-up", "the start-up before", "the last 24 hours", "the last 7 days" };
    return p >= 0 && p < EX_NPERIOD ? w[p] : "?";
}

static int testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }

/* ====================================================================== the loader */
static void ferr(char *err, size_t en, const char *file, int line, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
static void ferr(char *err, size_t en, const char *file, int line, const char *fmt, ...)
{
    va_list ap;
    size_t l;
    if (!err || !en) return;
    snprintf(err, en, "%s:%d: ", file, line);
    l = strlen(err);
    va_start(ap, fmt);
    vsnprintf(err + l, en - l, fmt, ap);
    va_end(ap);
}

static char *dupn(const char *s, size_t n)
{
    char *d = malloc(n + 1);
    if (!d) abort();
    memcpy(d, s, n);
    d[n] = 0;
    return d;
}

static void list_add(char ***l, int *n, char *s)
{
    char **x = realloc(*l, sizeof **l * (size_t)(*n + 2));
    if (!x) abort();
    *l = x;
    x[(*n)++] = s;
    x[*n] = NULL;
}

static void entry_free(ex_entry *e)
{
    int i;
    char **lists[4] = { e->todo, e->words, e->sources, e->samples };
    free(e->id); free(e->match); free(e->plain); free(e->matters); free(e->detail); free(e->device);
    for (i = 0; i < 4; i++) {
        char **p;
        for (p = lists[i]; p && *p; p++) free(*p);
        free(lists[i]);
    }
    if (e->re) { regfree(e->re); free(e->re); }
    memset(e, 0, sizeof *e);
}

void ex_free(ex_set *set)
{
    int i;
    for (i = 0; i < set->n; i++) entry_free(&set->e[i]);
    free(set->e);
    memset(set, 0, sizeof *set);
}

/* the field's stage: header fields (any order, before the explanation), then the explanation in its fixed order */
enum { K_ID, K_MATCH, K_PARTS, K_SOURCE, K_LEVEL, K_SAMPLE, K_CHECKED, K_PLAIN, K_MATTERS, K_DETAIL, K_DO, K_DEVICE, K_WORD, K_SOURCES, K_N };
static const char *const kname[K_N] = { "id", "match", "parts", "source", "level", "sample", "checked", "plain", "matters", "detail", "do",
                                        "device", "word", "sources" };
static int stage_of(int k) { return k <= K_CHECKED ? 0 : k - K_PLAIN + 1; }   /* 0 header; 1 plain ... 7 sources */
static int repeats(int k) { return k == K_SAMPLE || k == K_DO || k == K_WORD || k == K_SOURCES; }

/* POSIX ERE as SRS's entries may use it: no backslash before a letter or digit (no \d, \w, \1: glibc reads "\d" as a
   plain "d", and a back-reference makes matching slow), no {n,m} count above 64 */
static const char *regex_problem(const char *rx)
{
    const char *p;
    for (p = rx; *p; p++) {
        if (*p == '\\') {
            if (!p[1]) return "ends with a backslash";
            if (isalnum((unsigned char)p[1])) return "a backslash before a letter or digit (POSIX has no \\d or \\w: use [0-9] or [[:alnum:]]; no back-references)";
            p++;
        } else if (*p == '{') {
            const char *q = p + 1;
            while (*q && *q != '}') {
                if (isdigit((unsigned char)*q) && atoi(q) > 64) return "a {n,m} count above 64";
                while (isdigit((unsigned char)*q)) q++;
                if (*q && *q != '}') q++;
            }
        }
    }
    return NULL;
}

static int id_ok(const char *s)
{
    const char *p;
    if (!*s || strlen(s) > 60) return 0;
    for (p = s; *p; p++) if (!(islower((unsigned char)*p) || isdigit((unsigned char)*p) || *p == '-')) return 0;
    return 1;
}

/* the entry's last checks, once its block has ended */
static int entry_finish(ex_entry *e, const char *file, char *err, size_t en)
{
    static const int need[] = { K_MATCH, K_SOURCE, K_LEVEL, K_SAMPLE, K_CHECKED, K_PLAIN, K_MATTERS, K_DETAIL, K_DO, K_SOURCES };
    const char *have[K_N] = { 0 };
    int i, rc;
    char m[200];
    have[K_MATCH] = e->match; have[K_SOURCE] = e->source >= 0 ? "" : NULL; have[K_LEVEL] = e->level >= 0 ? "" : NULL;
    have[K_SAMPLE] = e->nsamples ? "" : NULL; have[K_CHECKED] = e->checked >= 0 ? "" : NULL; have[K_PLAIN] = e->plain;
    have[K_MATTERS] = e->matters; have[K_DETAIL] = e->detail; have[K_DO] = e->ntodo ? "" : NULL; have[K_SOURCES] = e->nsources ? "" : NULL;
    for (i = 0; i < (int)(sizeof need / sizeof need[0]); i++)
        if (!have[need[i]]) { ferr(err, en, file, e->line, "entry '%s' has no '%s:' line", e->id, kname[need[i]]); return -1; }
    e->re = calloc(1, sizeof(regex_t));
    if (!e->re) abort();
    if ((rc = regcomp(e->re, e->match, REG_EXTENDED))) {
        regerror(rc, e->re, m, sizeof m);
        free(e->re);
        e->re = NULL;
        ferr(err, en, file, e->line, "entry '%s': the match does not compile: %s", e->id, m);
        return -1;
    }
    for (i = 0; i < e->nparts; i++) {
        int a;
        for (a = 0; a < EX_PARTALT && e->partgroup[i][a]; a++)
            if ((size_t)e->partgroup[i][a] > ((regex_t *)e->re)->re_nsub) {
                ferr(err, en, file, e->line, "entry '%s': part '%s' names group %d, the match has %zu", e->id, e->partname[i], e->partgroup[i][a], ((regex_t *)e->re)->re_nsub);
                return -1;
            }
    }
    if (e->device) {   /* KIND VALUE [ITEM] */
        char kind[32] = "";
        sscanf(e->device, "%31s", kind);
        if (strcmp(kind, "usb-port") && strcmp(kind, "pci") && strcmp(kind, "nvme") && strcmp(kind, "block")) {
            ferr(err, en, file, e->line, "entry '%s': device kind '%s' (usb-port, pci, nvme or block)", e->id, kind);
            return -1;
        }
    }
    {   /* every {name} in the texts must be a part */
        const char *txt[4] = { e->plain, e->matters, e->detail, e->device };
        int t;
        for (t = 0; t < 4 + e->ntodo; t++) {
            const char *p = t < 4 ? txt[t] : e->todo[t - 4];
            while (p && (p = strchr(p, '{'))) {
                const char *q = strchr(p, '}');
                int k, found = 0;
                if (!q) break;
                for (k = 0; k < e->nparts; k++)
                    if ((size_t)(q - p - 1) == strlen(e->partname[k]) && !strncmp(p + 1, e->partname[k], (size_t)(q - p - 1))) found = 1;
                if (!found) { ferr(err, en, file, e->line, "entry '%s': {%.*s} is not one of its parts", e->id, (int)(q - p - 1), p + 1); return -1; }
                p = q;
            }
        }
    }
    return 0;
}

int ex_load_text(ex_set *set, const char *file, const char *text, char *err, size_t en)
{
    const char *p = text;
    int lno = 0, stage = 0, last_k = -1;
    char **cont = NULL;            /* the field a "  continued" line adds to */
    ex_entry *e = NULL;
    if (err && en) err[0] = 0;
    while (p && *p) {
        const char *nl = strchr(p, '\n'), *colon;
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char key[16];
        int k;
        lno++;
        while (len && p[len - 1] == '\r') len--;
        if (len > 4000) { ferr(err, en, file, lno, "line longer than 4000 characters"); goto bad; }
        if (!len || p[0] == '#') { if (!len) cont = NULL; goto next; }
        if (len >= 2 && p[0] == ' ' && p[1] == ' ') {   /* continues the field above */
            const char *s = p;
            size_t l = len, ol;
            char *x;
            while (l && *s == ' ') { s++; l--; }
            if (!cont || !*cont) { ferr(err, en, file, lno, "a continued line with no field above it"); goto bad; }
            ol = strlen(*cont);
            if (!(x = realloc(*cont, ol + l + 2))) abort();
            x[ol] = ' ';
            memcpy(x + ol + 1, s, l);
            x[ol + l + 1] = 0;
            *cont = x;
            goto next;
        }
        colon = memchr(p, ':', len);
        if (!colon || colon == p || (size_t)(colon - p) >= sizeof key) { ferr(err, en, file, lno, "expected 'key: value'"); goto bad; }
        snprintf(key, sizeof key, "%.*s", (int)(colon - p), p);
        for (k = 0; k < K_N && strcmp(key, kname[k]); k++) ;
        if (k == K_N) { ferr(err, en, file, lno, "unknown key '%s'", key); goto bad; }
        {
            const char *v = colon + 1;
            size_t vl = len - (size_t)(colon + 1 - p);
            char *val;
            while (vl && *v == ' ') { v++; vl--; }
            while (vl && v[vl - 1] == ' ') vl--;
            if (!vl) { ferr(err, en, file, lno, "'%s:' has no value", key); goto bad; }
            val = dupn(v, vl);
            if (k == K_ID) {
                if (e && entry_finish(e, file, err, en)) { free(val); goto bad; }
                {
                    int j;
                    for (j = 0; j < set->n; j++)
                        if (!strcmp(set->e[j].id, val)) { ferr(err, en, file, lno, "the id '%s' is used twice (also %s:%d)", val, set->e[j].file, set->e[j].line); free(val); goto bad; }
                }
                if (!id_ok(val)) { ferr(err, en, file, lno, "id '%s': use a-z, 0-9 and '-' only (at most 60)", val); free(val); goto bad; }
                if (set->n == set->cap) {
                    ex_entry *x = realloc(set->e, sizeof *x * (size_t)(set->cap ? set->cap * 2 : 16));
                    if (!x) abort();
                    set->e = x;
                    set->cap = set->cap ? set->cap * 2 : 16;
                }
                e = &set->e[set->n++];
                memset(e, 0, sizeof *e);
                e->id = val;
                e->source = e->level = e->checked = -1;
                snprintf(e->file, sizeof e->file, "%s", file);
                e->line = lno;
                stage = 0;
                last_k = K_ID;
                cont = NULL;
                goto next;
            }
            if (!e) { ferr(err, en, file, lno, "'%s:' before the first 'id:'", key); free(val); goto bad; }
            if (stage_of(k) < stage || (stage_of(k) == 0 && stage > 0)) {
                ferr(err, en, file, lno, "'%s:' is out of order (header fields first, then plain, matters, detail, do, device, word, sources)", key);
                free(val);
                goto bad;
            }
            if (k == last_k && !repeats(k)) { ferr(err, en, file, lno, "a second '%s:' line", key); free(val); goto bad; }
            stage = stage_of(k);
            cont = NULL;
            switch (k) {
            case K_MATCH: {
                const char *why = e->match ? "a second 'match:' line" : regex_problem(val);
                if (why) { ferr(err, en, file, lno, "match: %s", why); free(val); goto bad; }
                e->match = val;
                break;
            }
            case K_PARTS: {
                char *s = val, *tok, *save = NULL;
                if (e->nparts) { ferr(err, en, file, lno, "a second 'parts:' line"); free(val); goto bad; }
                for (tok = strtok_r(s, " ,", &save); tok; tok = strtok_r(NULL, " ,", &save)) {
                    char *eq = strchr(tok, '='), *g;
                    int j, a = 0, okg = eq && eq != tok && eq - tok < 16 && e->nparts < EX_MAXPARTS;
                    /* name=N or name=N/M/...: one group per form of the line, each 1-EX_MAXGROUP */
                    for (g = eq ? eq + 1 : NULL; okg; g++) {
                        char *end;
                        long n = strtol(g, &end, 10);
                        if (end == g || n < 1 || n > EX_MAXGROUP || a >= EX_PARTALT || (*end && *end != '/')) { okg = 0; break; }
                        e->partgroup[e->nparts][a++] = (int)n;
                        if (!*end) break;
                        g = end;
                    }
                    if (!okg) {
                        ferr(err, en, file, lno, "parts: 'name=N' (or name=N/M for two forms) with N 1-%d, at most %d parts and %d groups each",
                             EX_MAXGROUP, EX_MAXPARTS, EX_PARTALT);
                        free(val); goto bad;
                    }
                    *eq = 0;
                    for (j = 0; tok[j]; j++) if (!islower((unsigned char)tok[j])) { ferr(err, en, file, lno, "parts: a name is a-z only"); free(val); goto bad; }
                    snprintf(e->partname[e->nparts], sizeof e->partname[0], "%s", tok);
                    e->nparts++;
                }
                free(val);
                break;
            }
            case K_SOURCE:
                e->source = !strcmp(val, "kernel") ? EX_FROM_KERNEL : !strcmp(val, "journal") ? EX_FROM_JOURNAL : !strcmp(val, "any") ? EX_FROM_ANY : -2;
                free(val);
                if (e->source == -2) { ferr(err, en, file, lno, "source: kernel, journal or any"); goto bad; }
                break;
            case K_LEVEL: {
                int l;
                for (l = 0; l < EX_NLEVEL && strcmp(val, lv_key[l]); l++) ;
                free(val);
                if (l == EX_NLEVEL) { ferr(err, en, file, lno, "level: harmless, worth-a-look, fix-soon or serious"); goto bad; }
                e->level = l;
                break;
            }
            case K_CHECKED:
                e->checked = !strcmp(val, "yes") ? 1 : !strcmp(val, "no") ? 0 : -2;
                free(val);
                if (e->checked == -2) { ferr(err, en, file, lno, "checked: yes or no"); goto bad; }
                break;
            case K_SAMPLE: list_add(&e->samples, &e->nsamples, val); cont = &e->samples[e->nsamples - 1]; break;
            case K_PLAIN: e->plain = val; cont = &e->plain; break;
            case K_MATTERS: e->matters = val; cont = &e->matters; break;
            case K_DETAIL: e->detail = val; cont = &e->detail; break;
            case K_DO: list_add(&e->todo, &e->ntodo, val); cont = &e->todo[e->ntodo - 1]; break;
            case K_DEVICE: e->device = val; break;
            case K_WORD:
                if (!strstr(val, " = ")) { ferr(err, en, file, lno, "word: 'term = what it means'"); free(val); goto bad; }
                list_add(&e->words, &e->nwords, val);
                cont = &e->words[e->nwords - 1];
                break;
            case K_SOURCES:
                if (strncmp(val, "https://", 8) && strncmp(val, "man:", 4)) { ferr(err, en, file, lno, "sources: a https:// link or man:page(N), then ' - ' and what it is"); free(val); goto bad; }
                list_add(&e->sources, &e->nsources, val);
                cont = &e->sources[e->nsources - 1];
                break;
            default: free(val); break;
            }
            last_k = k;
        }
    next:
        p = nl ? nl + 1 : NULL;
    }
    if (e && entry_finish(e, file, err, en)) goto bad;
    return 0;
bad:
    return -1;
}

int ex_load_dir(ex_set *set, const char *dir, char *err, size_t en)
{
    struct dirent **nl = NULL;
    int n = scandir(dir, &nl, NULL, alphasort), i, rc = 0, files = 0;
    if (n < 0) { snprintf(err, en, "%s: %s", dir, strerror(errno)); return -1; }
    for (i = 0; i < n; i++) {
        size_t l = strlen(nl[i]->d_name);
        if (!rc && l > 4 && !strcmp(nl[i]->d_name + l - 4, ".txt") && nl[i]->d_name[0] != '.') {
            char p[1200], *t;
            FILE *f;
            long sz;
            snprintf(p, sizeof p, "%s/%s", dir, nl[i]->d_name);
            if (!(f = fopen(p, "rb"))) { snprintf(err, en, "%s: %s", p, strerror(errno)); rc = -1; }
            else {
                fseek(f, 0, SEEK_END);
                sz = ftell(f);
                fseek(f, 0, SEEK_SET);
                if (sz < 0 || sz > (1 << 22)) { snprintf(err, en, "%s: too big", p); rc = -1; }
                else {
                    t = malloc((size_t)sz + 1);
                    if (!t) abort();
                    t[fread(t, 1, (size_t)sz, f)] = 0;
                    rc = ex_load_text(set, nl[i]->d_name, t, err, en);
                    free(t);
                    files++;
                }
                fclose(f);
            }
        }
        free(nl[i]);
    }
    free(nl);
    if (!rc && !files) { snprintf(err, en, "%s: no .txt files", dir); rc = -1; }
    return rc;
}

const ex_set *ex_builtin(char *err, size_t en)
{
    static ex_set set;
    static int done, ok;
    static char why[400];
    int i;
    if (!done) {
        done = ok = 1;
        for (i = 0; ex_files[i].name && ok; i++)
            if (ex_load_text(&set, ex_files[i].name, ex_files[i].text, why, sizeof why)) ok = 0;
    }
    if (!ok && err && en) snprintf(err, en, "%s", why);
    return ok ? &set : NULL;
}

int ex_check(const ex_set *set, char *out, size_t on)
{
    int i, j, k, bad = 0;
    size_t used = 0;
#define REPORT(...) do { bad++; if (out && used < on) { int w_ = snprintf(out + used, on - used, __VA_ARGS__); if (w_ > 0) used += (size_t)w_; } } while (0)
    if (out && on) out[0] = 0;
    for (i = 0; i < set->n; i++) {
        const ex_entry *e = &set->e[i];
        for (k = 0; k < e->nsamples; k++) {
            char msg[EX_MAXLINE];
            int origin;
            ex_clean(e->samples[k], msg, sizeof msg, &origin);
            if (strcmp(msg, e->samples[k])) REPORT("%s:%d: %s: sample %d has a log prefix; give the message part only\n", e->file, e->line, e->id, k + 1);
            if (regexec(e->re, msg, 0, NULL, 0)) REPORT("%s:%d: %s: sample %d does not match its own entry\n", e->file, e->line, e->id, k + 1);
            for (j = 0; j < set->n; j++)
                if (j != i && !regexec(set->e[j].re, msg, 0, NULL, 0))
                    REPORT("%s:%d: %s: sample %d is also claimed by '%s' (%s:%d)\n", e->file, e->line, e->id, k + 1, set->e[j].id, set->e[j].file, set->e[j].line);
        }
        for (k = 0; k < e->nsources; k++)
            if (!strstr(e->sources[k], " - ")) REPORT("%s:%d: %s: source %d needs ' - ' and what it is\n", e->file, e->line, e->id, k + 1);
        for (k = 0; k < e->ntodo; k++) {   /* a part (text from a log line) only in commands that read */
            static const char *const change[] = { "sudo ", "chmod ", "chown ", "rm ", "mv ", "dd ", "tee ", "modprobe ", "insmod ", "rmmod ",
                "mount ", "umount ", "mkfs", "fsck", "kill ", "systemctl edit", "systemctl reset-failed", "systemctl start", "systemctl stop",
                "systemctl restart", "systemctl enable", "systemctl disable", "systemctl mask", "systemctl kill", "ethtool -", "echo ", NULL };
            int c;
            if (!strchr(e->todo[k], '{')) continue;
            for (c = 0; change[c]; c++) {
                const char *h = e->todo[k];
                while ((h = strstr(h, change[c])) && h > e->todo[k] && (isalnum((unsigned char)h[-1]) || h[-1] == '-' || h[-1] == '_')) h++;   /* a word, not "form " */
                if (h) REPORT("%s:%d: %s: do: line %d puts a part into a command that changes something ('%s')\n", e->file, e->line, e->id, k + 1, change[c]);
            }
        }
    }
#undef REPORT
    return bad;
}

/* ====================================================================== matching */
static int all_digits(const char *s, size_t n) { size_t i; for (i = 0; i < n; i++) if (!isdigit((unsigned char)s[i])) return 0; return n > 0; }

void ex_clean(const char *line, char *out, size_t n, int *origin)
{
    const char *p = line ? line : "";
    size_t l;
    int org = EX_FROM_ANY;
    if (!n) return;
    while (*p == ' ' || *p == '\t') p++;
    {   /* /dev/kmsg: "prio,seq,usec,flags[,more];" */
        const char *semi = strchr(p, ';'), *q = p;
        int commas = 0;
        if (semi && isdigit((unsigned char)*p)) {
            while (q < semi && (isalnum((unsigned char)*q) || *q == ',' || *q == '-')) { commas += *q == ','; q++; }
            if (q == semi && commas >= 3) { p = semi + 1; org = EX_FROM_KERNEL; }
        }
    }
    if (*p == '<') {   /* "<4>" level (dmesg -r) */
        const char *q = p + 1;
        while (isdigit((unsigned char)*q)) q++;
        if (*q == '>' && q > p + 1 && q - p <= 4) { p = q + 1; org = EX_FROM_KERNEL; }
    }
    {   /* syslog "Nov 28 10:00:00 HOST ident[pid]: " or ISO "2026-11-28T10:00:00+0000 HOST ident: " */
        static const char *const mon[] = { "Jan ", "Feb ", "Mar ", "Apr ", "May ", "Jun ", "Jul ", "Aug ", "Sep ", "Oct ", "Nov ", "Dec ", NULL };
        const char *q = NULL;
        int m;
        for (m = 0; mon[m]; m++) if (!strncmp(p, mon[m], 4)) break;
        if (mon[m]) {
            q = p + 4;
            while (*q == ' ') q++;
            while (isdigit((unsigned char)*q)) q++;
            /* " 10:00:00", each character checked in turn (short-circuit: never past the end of the text) */
            if (*q == ' ' && all_digits(q + 1, 2) && q[3] == ':' && all_digits(q + 4, 2) && q[6] == ':' && all_digits(q + 7, 2)) q += 9;
            else q = NULL;
        } else if (all_digits(p, 4) && p[4] == '-' && all_digits(p + 5, 2) && p[7] == '-' && all_digits(p + 8, 2) && (p[10] == 'T' || p[10] == ' ')) {
            q = p + 11;
            while (*q && *q != ' ') q++;
        }
        if (q && *q == ' ') {   /* then the host and the program */
            const char *h = q + 1, *id, *c;
            while (*h && *h != ' ') h++;
            id = *h == ' ' ? h + 1 : NULL;
            c = id ? strstr(id, ": ") : NULL;
            if (c && !memchr(id, ' ', (size_t)(c - id))) {
                org = !strncmp(id, "kernel", 6) && (c - id == 6) ? EX_FROM_KERNEL : EX_FROM_JOURNAL;
                p = c + 2;
            }
        }
    }
    if (*p == '[') {   /* dmesg "[   12.345678] " */
        const char *q = p + 1;
        while (*q == ' ' || isdigit((unsigned char)*q) || *q == '.') q++;
        if (*q == ']' && q > p + 1) { p = q + 1; while (*p == ' ') p++; if (org == EX_FROM_ANY) org = EX_FROM_KERNEL; }
    }
    if (!strncmp(p, "kernel: ", 8)) { p += 8; org = EX_FROM_KERNEL; }
    l = strcspn(p, "\r\n");
    if (l >= n) l = n - 1;
    memcpy(out, p, l);
    out[l] = 0;
    while (l && (out[l - 1] == ' ' || out[l - 1] == '\t')) out[--l] = 0;
    if (origin) *origin = org;
}

int ex_match(const ex_set *set, const char *msg, int origin, char parts[][EX_PARTLEN])
{
    int i;
    regmatch_t pm[EX_MAXGROUP + 1];
    if (!set || !msg) return -1;
    for (i = 0; i < set->n; i++) {
        const ex_entry *e = &set->e[i];
        if (origin != EX_FROM_ANY && e->source != EX_FROM_ANY && e->source != origin) continue;
        if (regexec(e->re, msg, EX_MAXGROUP + 1, pm, 0)) continue;
        if (parts) {
            int k, a;
            for (k = 0; k < EX_MAXPARTS; k++) parts[k][0] = 0;
            for (k = 0; k < e->nparts; k++)
                for (a = 0; a < EX_PARTALT && e->partgroup[k][a]; a++) {   /* the first of its groups that took part */
                    regmatch_t *m = &pm[e->partgroup[k][a]];
                    if (m->rm_so < 0 || m->rm_eo < m->rm_so) continue;
                    /* a part too long to keep whole stays empty ("?"): never a shortened name, which would be another one */
                    if (m->rm_eo - m->rm_so < EX_PARTLEN)
                        snprintf(parts[k], EX_PARTLEN, "%.*s", (int)(m->rm_eo - m->rm_so), msg + m->rm_so);
                    break;
                }
        }
        return i;
    }
    return -1;
}

void ex_fill(const ex_entry *e, char parts[][EX_PARTLEN], const char *text, char *out, size_t n)
{
    size_t o = 0;
    const char *p = text ? text : "";
    if (!n) return;
    while (*p && o + 1 < n) {
        if (*p == '{' && parts) {
            const char *q = strchr(p, '}');
            int k, hit = -1;
            for (k = 0; q && k < e->nparts; k++)
                if ((size_t)(q - p - 1) == strlen(e->partname[k]) && !strncmp(p + 1, e->partname[k], (size_t)(q - p - 1))) hit = k;
            if (hit >= 0) {
                const char *v = parts[hit][0] ? parts[hit] : "?";
                while (*v && o + 1 < n) out[o++] = *v++;
                p = q + 1;
                continue;
            }
        }
        out[o++] = *p++;
    }
    out[o] = 0;
}

/* ====================================================================== the explanation */
void ex_explain(const ex_set *set, int k, char parts[][EX_PARTLEN], const ex_device *dev, ex_emit_fn emit, void *ctx)
{
    const ex_entry *e;
    char b[4000];
    int i;
    if (!set || k < 0 || k >= set->n) return;
    e = &set->e[k];
    emit(ctx, EX_K_HEAD, 0, "In plain words");
    ex_fill(e, parts, e->plain, b, sizeof b);
    emit(ctx, EX_K_TEXT, 0, b);
    snprintf(b, sizeof b, "Does it matter? %s", ex_level_word(e->level));
    emit(ctx, EX_K_HEAD, 0, b);
    ex_fill(e, parts, e->matters, b, sizeof b);
    emit(ctx, EX_K_TEXT, 0, b);
    emit(ctx, EX_K_HEAD, 0, "Detail");
    ex_fill(e, parts, e->detail, b, sizeof b);
    emit(ctx, EX_K_TEXT, 0, b);
    emit(ctx, EX_K_HEAD, 0, "What you can do");
    for (i = 0; i < e->ntodo; i++) { ex_fill(e, parts, e->todo[i], b, sizeof b); emit(ctx, EX_K_ITEM, i + 1, b); }
    if (dev && dev->kind[0]) {
        emit(ctx, EX_K_HEAD, 0, "Which device is it?");
        snprintf(b, sizeof b, "%s. %s", dev->what, dev->now);
        emit(ctx, EX_K_TEXT, 0, b);
    }
    if (e->nwords) {
        emit(ctx, EX_K_HEAD, 0, "Words used");
        for (i = 0; i < e->nwords; i++) emit(ctx, EX_K_WORD, i + 1, e->words[i]);
    }
    emit(ctx, EX_K_HEAD, 0, "Sources");
    for (i = 0; i < e->nsources; i++) emit(ctx, EX_K_SOURCE, i + 1, e->sources[i]);
    if (!e->checked) emit(ctx, EX_K_NOTE, 0, "This explanation has not been checked against its sources yet.");
}

/* ====================================================================== which device */
static const char *sysroot(void)
{
    const char *r = getenv("SRS_TEST_EXPLAIN_SYS");
    if (testing()) return r && r[0] == '/' ? r : "/nonexistent-srs-test-sys";
    return "";
}

static int rd1(const char *fmt, const char *v, const char *file, char *out, size_t n)
{
    char p[600], buf[200];
    FILE *f;
    size_t l;
    out[0] = 0;
    snprintf(p, sizeof p, fmt, sysroot(), v);
    if (file) { size_t pl = strlen(p); snprintf(p + pl, sizeof p - pl, "/%s", file); }
    if (!(f = fopen(p, "r"))) return 0;
    if (!fgets(buf, sizeof buf, f)) buf[0] = 0;
    fclose(f);
    l = strcspn(buf, "\n");
    buf[l] = 0;
    while (l && buf[l - 1] == ' ') buf[--l] = 0;
    snprintf(out, n, "%s", buf);
    return 1;
}

static int exists(const char *fmt, const char *v)
{
    char p[600];
    struct stat st;
    snprintf(p, sizeof p, fmt, sysroot(), v);
    return stat(p, &st) == 0;
}

/* a value from a log line names a file under /sys: letters, digits and : . - only, never '/' or ".." */
static int safe_value(const char *v)
{
    const char *p;
    if (!*v || strlen(v) > 40 || strstr(v, "..")) return 0;
    for (p = v; *p; p++) if (!(isalnum((unsigned char)*p) || *p == ':' || *p == '.' || *p == '-' || *p == '_')) return 0;
    return 1;
}

int ex_device_of(const ex_entry *e, char parts[][EX_PARTLEN], ex_device *d)
{
    char line[200], a[100] = "", b[100] = "", c[20] = "", x[20] = "";
    memset(d, 0, sizeof *d);
    if (!e || !e->device) return 0;
    ex_fill(e, parts, e->device, line, sizeof line);
    if (sscanf(line, "%15s %63s %31s", d->kind, d->value, d->item) < 2 || !strcmp(d->value, "?")) { memset(d, 0, sizeof *d); return 0; }
    if (!d->item[0])
        snprintf(d->item, sizeof d->item, "%s", !strcmp(d->kind, "usb-port") ? "usb-tree" : !strcmp(d->kind, "pci") ? "pci-bus" : !strcmp(d->kind, "nvme") ? "drives" : "volumes");
    if (!safe_value(d->value)) { snprintf(d->what, sizeof d->what, "%s", d->value); snprintf(d->now, sizeof d->now, "Not looked up (an unusual name)."); return 1; }
    if (!strcmp(d->kind, "usb-port")) {
        const char *dash = strchr(d->value, '-');
        snprintf(d->what, sizeof d->what, "USB bus %.*s, port %s%s", dash ? (int)(dash - d->value) : 0, d->value, dash ? dash + 1 : d->value,
                 dash && strchr(dash, '.') ? " (behind a hub)" : "");
        if (exists("%s/sys/bus/usb/devices/%s", d->value)) {
            rd1("%s/sys/bus/usb/devices/%s", d->value, "manufacturer", a, sizeof a);
            rd1("%s/sys/bus/usb/devices/%s", d->value, "product", b, sizeof b);
            rd1("%s/sys/bus/usb/devices/%s", d->value, "idVendor", c, sizeof c);
            rd1("%s/sys/bus/usb/devices/%s", d->value, "idProduct", x, sizeof x);
            snprintf(d->now, sizeof d->now, "Now: %s%s%s%s%s%s%s%s", a, *a && *b ? " " : "", b, !*a && !*b ? "a device" : "", *c ? " (" : "", c, *c ? ":" : "", *c ? x : "");
            if (*c) strncat(d->now, ")", sizeof d->now - strlen(d->now) - 1);
        } else snprintf(d->now, sizeof d->now, "No working device there right now.");
    } else if (!strcmp(d->kind, "pci")) {
        char lnk[600], tgt[300];
        ssize_t l;
        snprintf(d->what, sizeof d->what, "PCI device %s", d->value);
        if (exists("%s/sys/bus/pci/devices/%s", d->value)) {
            rd1("%s/sys/bus/pci/devices/%s", d->value, "vendor", c, sizeof c);
            rd1("%s/sys/bus/pci/devices/%s", d->value, "device", x, sizeof x);
            snprintf(lnk, sizeof lnk, "%s/sys/bus/pci/devices/%s/driver", sysroot(), d->value);
            l = readlink(lnk, tgt, sizeof tgt - 1);
            tgt[l > 0 ? l : 0] = 0;
            snprintf(d->now, sizeof d->now, "Now: %s:%s%s%s", *c ? c + (strncmp(c, "0x", 2) ? 0 : 2) : "?", *x ? x + (strncmp(x, "0x", 2) ? 0 : 2) : "?",
                     l > 0 ? ", driver " : ", no driver", l > 0 ? (strrchr(tgt, '/') ? strrchr(tgt, '/') + 1 : tgt) : "");
        } else snprintf(d->now, sizeof d->now, "Not present right now.");
    } else if (!strcmp(d->kind, "nvme")) {
        snprintf(d->what, sizeof d->what, "NVMe drive %s", d->value);
        if (rd1("%s/sys/class/nvme/%s", d->value, "model", a, sizeof a)) snprintf(d->now, sizeof d->now, "Now: %s", *a ? a : "present");
        else snprintf(d->now, sizeof d->now, "Not present right now.");
    } else {   /* block: a disk or a partition */
        char disk[64];
        size_t l;
        snprintf(d->what, sizeof d->what, "Drive or partition %s", d->value);
        snprintf(disk, sizeof disk, "%s", d->value);
        if (exists("%s/sys/class/block/%s", d->value)) {
            if (!rd1("%s/sys/class/block/%s", disk, "device/model", a, sizeof a)) {   /* a partition: the disk's name without its number */
                l = strlen(disk);
                while (l && isdigit((unsigned char)disk[l - 1])) disk[--l] = 0;
                if (l > 1 && disk[l - 1] == 'p' && isdigit((unsigned char)disk[l - 2])) disk[--l] = 0;
                rd1("%s/sys/class/block/%s", disk, "device/model", a, sizeof a);
            }
            snprintf(d->now, sizeof d->now, "Now: %s%s%s", *a ? a : "present", *a ? " " : "", *a ? "" : "");
            l = strlen(d->now);
            while (l && d->now[l - 1] == ' ') d->now[--l] = 0;
        } else snprintf(d->now, sizeof d->now, "Not present right now.");
    }
    return 1;
}

/* ====================================================================== the logs */
static unsigned long hashs(const char *s, int origin)
{
    unsigned long h = 1469598103934665603UL ^ (unsigned long)origin;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 1099511628211UL;
    return h;
}

typedef struct { int *slot; int cap; } gindex;   /* group index by text: open addressing, -1 = empty */

static void gi_grow(gindex *gi, const ex_report *r)
{
    int ncap = gi->cap ? gi->cap * 2 : 1024, i;
    int *ns = malloc(sizeof *ns * (size_t)ncap);
    if (!ns) abort();
    for (i = 0; i < ncap; i++) ns[i] = -1;
    for (i = 0; i < r->n; i++) {
        unsigned long h = hashs(r->g[i].msg, r->g[i].origin) % (unsigned long)ncap;
        while (ns[h] >= 0) h = (h + 1) % (unsigned long)ncap;
        ns[h] = i;
    }
    free(gi->slot);
    gi->slot = ns;
    gi->cap = ncap;
}

/* the keyword test for lines without a level (srs-root's plain dmesg.txt): only these become "unknown" lines */
static int looks_bad(const char *m)
{
    static const char *const w[] = { "error", "fail", "warn", "timeout", "timed out", "bug", "unable", "cannot", "can't", "denied", "fault", "panic", "corrupt", NULL };
    int i;
    for (i = 0; w[i]; i++) if (strcasestr(m, w[i])) return 1;
    return 0;
}

static void add_line(const ex_set *set, ex_report *r, gindex *gi, const char *raw, int origin, int prio, long long t, const char *unit, int all)
{
    char msg[EX_MAXLINE];
    int ent, i;
    unsigned long h;
    ex_clean(raw, msg, sizeof msg, NULL);
    if (!msg[0]) return;
    ent = ex_match(set, msg, origin, NULL);
    /* what is shown: warnings and worse; a line the list knows (not harmless) at any level; lines without a level when
       they are known or look like a problem */
    if (prio >= 0 && prio > 4 && (ent < 0 || set->e[ent].level == EX_HARMLESS)) return;
    if (prio < 0 && ent < 0 && !looks_bad(msg)) return;
    r->lines++;
    if (ent >= 0 && set->e[ent].level == EX_HARMLESS && !all) { r->hidden_harmless++; return; }
    if (!gi->cap || r->n * 2 >= gi->cap) gi_grow(gi, r);
    h = hashs(msg, origin) % (unsigned long)gi->cap;
    while ((i = gi->slot[h]) >= 0) {
        ex_group *g = &r->g[i];
        if (g->origin == origin && !strcmp(g->msg, msg)) {
            g->count++;
            if (t && (!g->first || t < g->first)) g->first = t;
            if (t > g->last) g->last = t;
            if (prio >= 0 && (g->prio < 0 || prio < g->prio)) g->prio = prio;
            return;
        }
        h = (h + 1) % (unsigned long)gi->cap;
    }
    if (r->n == r->cap) {
        ex_group *x = realloc(r->g, sizeof *x * (size_t)(r->cap ? r->cap * 2 : 64));
        if (!x) abort();
        r->g = x;
        r->cap = r->cap ? r->cap * 2 : 64;
    }
    gi->slot[h] = r->n;
    {
        ex_group *g = &r->g[r->n++];
        memset(g, 0, sizeof *g);
        g->msg = strdup(msg);
        if (!g->msg) abort();
        g->origin = origin;
        g->prio = prio;
        g->entry = ent;
        g->count = 1;
        g->first = g->last = t;
        snprintf(g->unit, sizeof g->unit, "%s", unit && *unit ? unit : origin == EX_FROM_KERNEL ? "kernel" : "?");
    }
}

int ex_kmsg_line(const char *rec, char *msg, size_t mn, int *prio, long long *t_us)
{
    const char *semi;
    int pr = 0;
    long long ts = 0;
    if (!rec || !isdigit((unsigned char)*rec) || !(semi = strchr(rec, ';'))) return 0;
    if (sscanf(rec, "%d,%*u,%lld", &pr, &ts) < 1) return 0;
    if (prio) *prio = pr & 7;
    if (t_us) *t_us = ts;
    snprintf(msg, mn, "%.*s", (int)strcspn(semi + 1, "\n"), semi + 1);
    {   /* /dev/kmsg escapes unprintable bytes as \xNN: keep them, they are text */
    }
    return 1;
}

static void tj_bytes(const char *v, char *out, size_t n)   /* MESSAGE as an array of byte values (not UTF-8) */
{
    size_t o = 0;
    int i, b;
    const char *e;
    for (i = 0; (e = tj_at(v, i)) && o + 1 < n; i++)
        if ((b = 0, tj_num(e, &b)) && b >= 0x20 && b < 0x7f) out[o++] = (char)b;   /* not UTF-8: plain ASCII kept */
        else if (b == '\n' || b == '\t') out[o++] = ' ';
    out[o] = 0;
}

int ex_journal_line(const char *json, char *msg, size_t mn, int *origin, int *prio, long long *t_s, char *unit, size_t un)
{
    const char *v, *m;
    char b[64];
    if (!json || *tj_ws(json) != '{') return 0;
    m = tj_key(json, "MESSAGE");
    if (!m) return 0;
    if (!tj_text(m, msg, mn)) {
        if (*tj_ws(m) == '[') tj_bytes(m, msg, mn);
        else return 0;
    }
    if (!msg[0]) return 0;
    *prio = -1;
    if ((v = tj_key(json, "PRIORITY")) && tj_text(v, b, sizeof b) && isdigit((unsigned char)b[0])) *prio = atoi(b) & 7;
    *t_s = 0;
    if ((v = tj_key(json, "__REALTIME_TIMESTAMP")) && tj_text(v, b, sizeof b)) *t_s = atoll(b) / 1000000;
    *origin = (v = tj_key(json, "_TRANSPORT")) && tj_text(v, b, sizeof b) && !strcmp(b, "kernel") ? EX_FROM_KERNEL : EX_FROM_JOURNAL;
    unit[0] = 0;
    if (*origin == EX_FROM_KERNEL) snprintf(unit, un, "kernel");
    else if (!((v = tj_key(json, "_SYSTEMD_UNIT")) && tj_text(v, unit, un) && unit[0]) && !((v = tj_key(json, "SYSLOG_IDENTIFIER")) && tj_text(v, unit, un)))
        snprintf(unit, un, "?");
    return 1;
}

static long long boot_time(void)
{
    const char *t = getenv("SRS_TEST_EXPLAIN_BOOT");
    struct timespec rt, bt;
    if (testing()) return t ? atoll(t) : 1764000000LL;
    clock_gettime(CLOCK_REALTIME, &rt);
    clock_gettime(CLOCK_BOOTTIME, &bt);
    return (long long)rt.tv_sec - (long long)bt.tv_sec;
}

static void note(ex_report *r, const char *s)
{
    size_t l = strlen(r->note);
    snprintf(r->note + l, sizeof r->note - l, "%s%s", l ? " " : "", s);
}

/* each line of text (the kmsg records of a test, the journal's JSON) */
static void kmsg_text(const ex_set *set, ex_report *r, gindex *gi, const char *text, long long boot_s, int all)
{
    const char *p = text;
    char msg[EX_MAXLINE + 1];
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t l = nl ? (size_t)(nl - p) : strlen(p);
        char rec[EX_MAXLINE + 64];
        int prio;
        long long us;
        snprintf(rec, sizeof rec, "%.*s", (int)(l < sizeof rec ? l : sizeof rec - 1), p);
        if (ex_kmsg_line(rec, msg, sizeof msg, &prio, &us)) add_line(set, r, gi, msg, EX_FROM_KERNEL, prio, boot_s + us / 1000000, "kernel", all);
        p = nl ? nl + 1 : NULL;
    }
}

static void journal_one(const ex_set *set, ex_report *r, gindex *gi, const char *json, int which, int kernel_too, int all)
{
    char msg[EX_MAXLINE + 1], unit[64];
    int origin, prio;
    long long t;
    if (!ex_journal_line(json, msg, sizeof msg, &origin, &prio, &t, unit, sizeof unit)) return;
    if (origin == EX_FROM_KERNEL && (!kernel_too || which == EX_W_SERVICES)) return;
    if (origin == EX_FROM_JOURNAL && which == EX_W_KERNEL) return;
    add_line(set, r, gi, msg, origin, prio, t, unit, all);
}

static void journal_text(const ex_set *set, ex_report *r, gindex *gi, const char *text, int which, int kernel_too, int all)
{
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t l = nl ? (size_t)(nl - p) : strlen(p);
        char *line = dupn(p, l);
        journal_one(set, r, gi, line, which, kernel_too, all);
        free(line);
        p = nl ? nl + 1 : NULL;
    }
}

static int cmp_group(const void *a, const void *b, void *setp)
{
    const ex_group *x = a, *y = b;
    const ex_set *set = setp;
    int lx = x->entry >= 0 ? set->e[x->entry].level : -1, ly = y->entry >= 0 ? set->e[y->entry].level : -1;
    if (lx != ly) return ly - lx;                         /* serious first; unknown lines after the known ones */
    if (lx < 0 && x->prio != y->prio) return (x->prio < 0 ? 9 : x->prio) - (y->prio < 0 ? 9 : y->prio);   /* errors before warnings */
    if (x->last != y->last) return x->last > y->last ? -1 : 1;   /* newest first */
    return strcmp(x->msg, y->msg);
}

static void finish(const ex_set *set, ex_report *r)
{
    if (r->n > 1) qsort_r(r->g, (size_t)r->n, sizeof *r->g, cmp_group, (void *)set);
}

void ex_collect_text(const ex_set *set, const char *kmsg, const char *journal, long long boot_s, int which, int all, ex_report *r)
{
    gindex gi = { NULL, 0 };
    memset(r, 0, sizeof *r);
    if (kmsg && which != EX_W_SERVICES) kmsg_text(set, r, &gi, kmsg, boot_s, all);
    if (journal) journal_text(set, r, &gi, journal, which, !kmsg, all);
    free(gi.slot);
    finish(set, r);
}

void ex_report_free(ex_report *r)
{
    int i;
    for (i = 0; i < r->n; i++) free(r->g[i].msg);
    free(r->g);
    memset(r, 0, sizeof *r);
}

static char *slurp(const char *path, size_t cap)
{
    FILE *f = fopen(path, "rb");
    char *b;
    size_t got = 0, n;
    if (!f) return NULL;
    b = malloc(cap + 1);
    if (!b) abort();
    while (got < cap && (n = fread(b + got, 1, cap - got, f)) > 0) got += n;
    fclose(f);
    b[got] = 0;
    return b;
}

/* /dev/kmsg as the user (read only, non-blocking: every record there now, then stop). 1 read, 0 not allowed / absent */
static int read_kmsg(const ex_set *set, ex_report *r, gindex *gi, long long boot_s, int all, int *denied)
{
    int fd, n = 0;
    char rec[8192];
    *denied = 0;
    if (testing()) {   /* a made-up kmsg only: "denied" = as if kernel.dmesg_restrict=1 */
        const char *t = getenv("SRS_TEST_EXPLAIN_KMSG");
        char *txt;
        if (!t) return 0;
        if (!strcmp(t, "denied")) { *denied = 1; return 0; }
        if (!(txt = slurp(t, 1 << 24))) return 0;
        kmsg_text(set, r, gi, txt, boot_s, all);
        free(txt);
        return 1;
    }
    fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { *denied = errno == EPERM || errno == EACCES; return 0; }
    for (;;) {
        ssize_t l = read(fd, rec, sizeof rec - 1);
        char msg[EX_MAXLINE + 1];
        int prio;
        long long us;
        if (l < 0) {
            if (errno == EINTR) continue;
            if (errno == EPIPE) continue;   /* records were overwritten while reading: go on with the next */
            if ((errno == EPERM || errno == EACCES) && !n) *denied = 1;
            break;
        }
        if (l == 0) break;
        rec[l] = 0;
        if (ex_kmsg_line(rec, msg, sizeof msg, &prio, &us)) { add_line(set, r, gi, msg, EX_FROM_KERNEL, prio, boot_s + us / 1000000, "kernel", all); n++; }
        if (n > 200000) break;
    }
    close(fd);
    return !*denied;
}

/* does the text have kernel log levels: lines that start "<N>" (dmesg -r / --raw) */
static int has_levels(const char *t)
{
    const char *p = t;
    while (p && *p) {
        if (*p == '<' && isdigit((unsigned char)p[1])) return 1;
        p = strchr(p, '\n');
        if (p) p++;
    }
    return 0;
}

/* one cached copy of the kernel log, its lines into the report: "<N>[  12.345] message" (dmesg -r, with levels) or
   "[  12.345] message" (plain dmesg, no levels: prio -1) */
static void rootcache_lines(const ex_set *set, ex_report *r, gindex *gi, char *txt, long long boot_s, int all)
{
    char *p;
    for (p = txt; p && *p;) {
        char *nl = strchr(p, '\n'), msg[EX_MAXLINE];
        double ts = 0;
        int prio = -1;
        if (nl) *nl = 0;
        if (*p == '<' && isdigit((unsigned char)p[1])) prio = atoi(p + 1) & 7;   /* the level (facility bits dropped) */
        {
            const char *b = strchr(p, '[');
            if (b && b - p < 6) ts = atof(b + 1);
        }
        ex_clean(p, msg, sizeof msg, NULL);
        if (msg[0]) add_line(set, r, gi, msg, EX_FROM_KERNEL, prio, boot_s + (long long)ts, "kernel", all);
        p = nl ? nl + 1 : NULL;
    }
}

/* srs-root's cached copies of the kernel log, read only when saved after this start-up (their file time): since 3.1
   dmesg-raw.txt ("dmesg -r": every line with its level), else - a cache from before 3.1, or a dmesg without -r - the plain
   dmesg.txt (no levels). 2 = read with levels, 1 = read without, 0 none, -1 only from an earlier start-up */
static int read_rootcache(const ex_set *set, ex_report *r, gindex *gi, long long boot_s, int all)
{
    char dir[1100], path[1200];
    const char *t = getenv("SRS_TEST_EXPLAIN_ROOT"), *h = getenv("HOME");
    static const char *const files[2] = { "dmesg-raw.txt", "dmesg.txt" };
    struct stat st;
    int i, stale = 0;
    if (testing()) { if (!t || t[0] != '/') return 0; snprintf(dir, sizeof dir, "%s", t); }
    else if (h) snprintf(dir, sizeof dir, "%s/.cache/srs/root", h);
    else return 0;
    for (i = 0; i < 2; i++) {
        char *txt;
        snprintf(path, sizeof path, "%s/%s", dir, files[i]);
        if (stat(path, &st)) continue;
        if ((long long)st.st_mtime < boot_s) { stale = 1; continue; }
        if (!(txt = slurp(path, 1 << 24))) continue;
        if (i == 0 && !has_levels(txt)) { free(txt); continue; }   /* (a dmesg that did not know -r: its error text) */
        rootcache_lines(set, r, gi, txt, boot_s, all);
        free(txt);
        return i == 0 ? 2 : 1;
    }
    return stale ? -1 : 0;
}

/* journalctl -o json with a fixed argument list (no shell), its lines read as they come, at most 20000 entries and 64 MB,
   60 s. 1 = ran, 0 = not there (no journalctl), -1 = it failed (exit status not 0 and no lines; *rc = its status) */
static int read_journal(const ex_set *set, ex_report *r, gindex *gi, int period, int which, int kernel_too, int all, int *rc)
{
    const char *argv[16], *prog = "journalctl";
    int a = 0, pfd[2], st = 0, lines = 0;
    pid_t pid;
    char *buf;
    size_t cap = 1 << 16, used = 0, total = 0;
    time_t t0 = time(NULL);
    *rc = 0;
    argv[a++] = "journalctl"; argv[a++] = "-o"; argv[a++] = "json"; argv[a++] = "--no-pager"; argv[a++] = "-q";
    argv[a++] = "--priority=warning"; argv[a++] = "-n"; argv[a++] = "20000";
    if (period == EX_P_BOOT) { argv[a++] = "-b"; argv[a++] = "0"; }
    else if (period == EX_P_PREV) { argv[a++] = "-b"; argv[a++] = "-1"; }
    else argv[a++] = period == EX_P_24H ? "--since=-24h" : "--since=-7d";
    argv[a] = NULL;
    if (testing()) {   /* a made-up journal only; the argument list is written down for the test to compare */
        const char *t = getenv("SRS_TEST_EXPLAIN_JOURNAL"), *lg = getenv("SRS_TEST_EXPLAIN_ARGV");
        char *txt;
        if (lg) {
            FILE *f = fopen(lg, "a");
            int i;
            if (f) { for (i = 0; argv[i]; i++) fprintf(f, "%s%s", i ? " " : "", argv[i]); fputc('\n', f); fclose(f); }
        }
        /* SRS_TEST_EXPLAIN_JOURNALCTL=/abs/path: a stand-in program run the way journalctl is (the pipe, the line reader,
           the time limit, the exit status), never the real one */
        if ((prog = getenv("SRS_TEST_EXPLAIN_JOURNALCTL")) && prog[0] == '/') goto run;
        if (!t) return 0;
        if (!strcmp(t, "fail")) { *rc = 1; return -1; }
        if (!(txt = slurp(t, 1 << 24))) return 0;
        journal_text(set, r, gi, txt, which, kernel_too, all);
        free(txt);
        return 1;
    }
run:
    if (pipe2(pfd, O_CLOEXEC)) return 0;
    pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return 0; }
    if (!pid) {
        int dn = open("/dev/null", O_RDWR);
        dup2(pfd[1], 1);
        if (dn >= 0) { dup2(dn, 0); dup2(dn, 2); }
        execvp(prog, (char *const *)argv);
        _exit(127);
    }
    close(pfd[1]);
    buf = malloc(cap);
    if (!buf) abort();
    for (;;) {
        struct pollfd pf = { pfd[0], POLLIN, 0 };
        ssize_t l;
        int left = 60 - (int)(time(NULL) - t0);
        if (left <= 0 || poll(&pf, 1, left * 1000) <= 0) { kill(pid, SIGTERM); note(r, "Reading the journal took longer than 60 s and was stopped."); break; }
        if (used + 4096 > cap) {
            char *x;
            if (cap >= (1u << 20)) used = 0;   /* one line over 1 MB: drop it */
            else { cap *= 2; if (!(x = realloc(buf, cap))) abort(); buf = x; }
        }
        l = read(pfd[0], buf + used, cap - used - 1);
        if (l < 0 && errno == EINTR) continue;
        if (l <= 0) break;
        used += (size_t)l;
        total += (size_t)l;
        buf[used] = 0;
        {
            char *s = buf, *nl;
            while ((nl = strchr(s, '\n'))) {
                *nl = 0;
                journal_one(set, r, gi, s, which, kernel_too, all);
                lines++;
                s = nl + 1;
            }
            used = strlen(s);
            memmove(buf, s, used + 1);
        }
        if (total > (64u << 20)) { kill(pid, SIGTERM); note(r, "The journal gave more than 64 MB; the rest was not read."); break; }
    }
    close(pfd[0]);
    free(buf);
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) ;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 127) return 0;
    if (WIFEXITED(st) && WEXITSTATUS(st) && !lines) { *rc = WEXITSTATUS(st); return -1; }
    return 1;
}

void ex_collect(const ex_set *set, int period, int which, int all, ex_report *r)
{
    gindex gi = { NULL, 0 };
    long long boot_s = boot_time();
    int got_kernel = 0, jrc = 0, jr;
    memset(r, 0, sizeof *r);
    if (which != EX_W_SERVICES && period == EX_P_BOOT) {
        int denied = 0, rc;
        if (read_kmsg(set, r, &gi, boot_s, all, &denied)) { got_kernel = 1; snprintf(r->kernel_src, sizeof r->kernel_src, "the kernel log (/dev/kmsg)"); }
        else if ((rc = read_rootcache(set, r, &gi, boot_s, all)) == 2) {
            got_kernel = 1;
            snprintf(r->kernel_src, sizeof r->kernel_src, "srs-root's saved copy of the kernel log, with levels (dmesg-raw.txt)");
        } else if (rc == 1) {
            got_kernel = 1;
            snprintf(r->kernel_src, sizeof r->kernel_src, "srs-root's saved copy of the kernel log (dmesg.txt; it has no levels, so only known lines and lines that look like problems are shown)");
        } else if (rc < 0) note(r, "srs-root's saved copy of the kernel log is from an earlier start-up (Menu > Run as root saves it again).");
        if (!got_kernel && denied) note(r, "The kernel log can only be read as root on this PC (kernel.dmesg_restrict=1): Collect root data, or the journal's copy is used.");
    }
    jr = read_journal(set, r, &gi, period, which, !got_kernel, all, &jrc);
    if (jr == 1) snprintf(r->journal_src, sizeof r->journal_src, "the system journal (journalctl)");
    else if (jr == 0 && testing()) note(r, "Test mode: no made-up journal given, so none was read.");
    else if (jr == 0) note(r, "No system journal here (no journalctl, or not a systemd system): kernel lines only.");
    else if (period == EX_P_PREV) note(r, "The start-up before is not kept on this PC (the journal is not saved to disk).");
    else note(r, "journalctl could not read the journal.");
    if (jr == 1 && !got_kernel && which != EX_W_SERVICES) snprintf(r->kernel_src, sizeof r->kernel_src, "the system journal's copy of the kernel log");
    free(gi.slot);
    finish(set, r);
}

/* ====================================================================== sharing */
static void maskn(char *p, size_t n) { size_t i; for (i = 0; i < n; i++) if (isalnum((unsigned char)p[i])) p[i] = 'X'; }

static int ipv4_at(const char *s, size_t i, size_t l, size_t *len)
{
    size_t k = i;
    int part, v[4];
    if (i && (isalnum((unsigned char)s[i - 1]) || s[i - 1] == '.')) return 0;
    for (part = 0; part < 4; part++) {
        size_t d = 0;
        int x = 0;
        while (k < l && isdigit((unsigned char)s[k]) && d < 4) { x = x * 10 + (s[k] - '0'); k++; d++; }
        if (!d || d > 3 || x > 255) return 0;
        v[part] = x;
        if (part < 3) { if (k >= l || s[k] != '.') return 0; k++; }
    }
    if (k < l && (isalnum((unsigned char)s[k]) || (s[k] == '.' && k + 1 < l && isdigit((unsigned char)s[k + 1])))) return 0;
    if (v[0] == 127 || (v[0] == 0 && v[1] == 0 && v[2] == 0 && v[3] == 0)) return 0;   /* loopback, "any": not identifiers */
    *len = k - i;
    return 1;
}

static int ipv6_at(const char *s, size_t i, size_t l, size_t *len)
{
    size_t k = i, colons = 0, groups = 0, glen = 0, maxg = 0;
    int dbl = 0, two_hex_groups = 1;
    if (i && (isalnum((unsigned char)s[i - 1]) || s[i - 1] == ':' || s[i - 1] == '.')) return 0;
    while (k < l && (isxdigit((unsigned char)s[k]) || s[k] == ':')) {
        if (s[k] == ':') {
            if (glen) { groups++; if (glen != 2) two_hex_groups = 0; }
            if (k + 1 < l && s[k + 1] == ':') dbl = 1;
            colons++;
            glen = 0;
        } else if (++glen > 4) return 0;
        if (glen > maxg) maxg = glen;
        k++;
    }
    if (glen) { groups++; if (glen != 2) two_hex_groups = 0; }
    if (k < l && (isalnum((unsigned char)s[k]) || s[k] == '.')) return 0;
    if (colons == 5 && groups == 6 && two_hex_groups) return 0;   /* a MAC address: SRS's own redaction keeps its vendor half */
    if (!(colons >= 3 || (dbl && colons >= 2 && groups >= 1))) return 0;
    if (k - i == 3 && !strncmp(s + i, "::1", 3)) return 0;      /* loopback */
    *len = k - i;
    return 1;
}

/* name as a whole word (also in /home/NAME) */
static void mask_name(char *s, const char *user)
{
    size_t ul = strlen(user);
    char *p = s;
    if (ul < 3 || !strcmp(user, "root")) return;
    while ((p = strstr(p, user))) {
        if ((p == s || !isalnum((unsigned char)p[-1])) && !isalnum((unsigned char)p[ul])) maskn(p, ul);
        p += ul;
    }
}

void ex_redact_more(char *s)
{
    /* the name of the user SRS runs as, looked up once (/etc/passwd was read again for every line of a journal page); each
       thread has its own. A failed lookup is not kept */
    static __thread char own[64];
    static __thread uid_t own_uid;
    size_t l, i, n;
    char user[64] = "";
    struct passwd *pw;
    if (!s) return;
    l = strlen(s);
    for (i = 0; i < l; i++) {
        if (ipv4_at(s, i, l, &n) || ipv6_at(s, i, l, &n)) { maskn(s + i, n); i += n - 1; }
    }
    {
        const char *t = getenv("SRS_TEST_EXPLAIN_USER");
        if (testing()) snprintf(user, sizeof user, "%s", t ? t : "");
        else {
            if (!*own || own_uid != getuid()) {
                own[0] = 0;
                if ((pw = getpwuid(getuid())) && pw->pw_name) { snprintf(own, sizeof own, "%s", pw->pw_name); own_uid = getuid(); }
            }
            snprintf(user, sizeof user, "%s", own);
        }
    }
    mask_name(s, user);
    if (!strcmp(user, "root")) {   /* 4.3.2: started with sudo or pkexec: the name of the person who did */
        const char *su = getenv("SUDO_USER"), *pu = getenv("PKEXEC_UID"), *du = getenv("DOAS_USER");
        if (su) mask_name(s, su);
        if (du) mask_name(s, du);
        if (pu && isdigit((unsigned char)*pu) && (pw = getpwuid((uid_t)strtoul(pu, NULL, 10))) && pw->pw_name) mask_name(s, pw->pw_name);
    }
}
