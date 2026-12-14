/* thp_info.c - the shared huge-page reader (SRS 4.2 A). See thp_info.h. Only reads; nothing is written.

   SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "thp_info.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the file to read: the hook's folder (SRS_TESTING=1 and an absolute SRS_TEST_THP_DIR) or the real path */
static void thp_path(char *out, size_t n, const char *hookname, const char *real)
{
    const char *t = getenv("SRS_TESTING"), *d = getenv("SRS_TEST_THP_DIR");
    if (t && !strcmp(t, "1") && d && d[0] == '/') snprintf(out, n, "%s/%s", d, hookname);
    else snprintf(out, n, "%s", real);
}

/* the whole small file (<= 64 KiB) into out; 0 = not readable */
static int slurp(const char *path, char *out, size_t n)
{
    FILE *f = fopen(path, "r");
    size_t got;
    if (!f || n < 2) { if (f) fclose(f); return 0; }
    got = fread(out, 1, n - 1, f);
    fclose(f);
    out[got] = 0;
    return 1;
}

static int read_thp_file(const char *hookname, const char *real, char *out, size_t n)
{
    char p[512];
    thp_path(p, sizeof p, hookname, real);
    return slurp(p, out, n);
}

void thp_mode_word(const char *t, char *out, size_t n)
{
    const char *a, *b;
    size_t l;
    if (!n) return;
    out[0] = 0;
    if (!t || !(a = strchr(t, '[')) || !(b = strchr(a, ']'))) return;
    l = (size_t)(b - a - 1);
    if (l >= n) l = n - 1;
    memcpy(out, a + 1, l);
    out[l] = 0;
}

long thp_parse_buddy_free2m(const char *t)
{
    long total = 0;
    int seen = 0;
    const char *p = t;
    while (p && *p) {
        const char *eol = strchr(p, '\n');
        const char *z = strstr(p, "zone");
        if (z && (!eol || z < eol)) {
            char name[32];
            int nlen = 0, order = 0;
            char *e;
            z += 4;
            while (*z == ' ' || *z == '\t') z++;
            while (*z && *z != ' ' && *z != '\t' && *z != '\n' && nlen < 31) name[nlen++] = *z++;
            name[nlen] = 0;
            if (nlen) {
                int any = 0;
                for (;;) {
                    long v;
                    while (*z == ' ' || *z == '\t') z++;
                    if (*z < '0' || *z > '9') break;
                    v = strtol(z, &e, 10);
                    z = e;
                    any = 1;
                    if (order >= 9 && strcmp(name, "DMA") && order - 9 < 20) total += v << (order - 9);
                    order++;
                }
                if (any) seen = 1;
            }
        }
        p = eol ? eol + 1 : NULL;
    }
    return seen ? total : -1;
}

static long kv_line(const char *txt, const char *key, int colon)
{
    size_t kl = strlen(key);
    const char *p = txt;
    while (p && *p) {
        if (!strncmp(p, key, kl) && (colon ? p[kl] == ':' : (p[kl] == ' ' || p[kl] == '\t'))) {
            char *e;
            long v = strtol(p + kl + 1, &e, 10);
            if (e != p + kl + 1) return v;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    return -1;
}

void thp_parse_meminfo(const char *txt, long *memfree_kb, long *memavail_kb)
{
    if (memfree_kb) *memfree_kb = kv_line(txt, "MemFree", 1);
    if (memavail_kb) *memavail_kb = kv_line(txt, "MemAvailable", 1);
}

long thp_parse_vmstat(const char *txt, const char *key)
{
    return kv_line(txt, key, 0);
}

int thp_enabled_text(char *out, size_t n)
{
    return read_thp_file("enabled", "/sys/kernel/mm/transparent_hugepage/enabled", out, n);
}

int thp_ctx_read(thp_ctx *c, int after)
{
    char buf[65536];
    int got = 0;
    memset(c, 0, sizeof *c);
    c->memfree_kb = c->memavail_kb = c->free2m = c->fault_alloc = c->fault_fallback = -1;
    if (thp_enabled_text(buf, sizeof buf)) { thp_mode_word(buf, c->enabled, sizeof c->enabled); got = 1; }
    if (read_thp_file("defrag", "/sys/kernel/mm/transparent_hugepage/defrag", buf, sizeof buf)) {
        thp_mode_word(buf, c->defrag, sizeof c->defrag);
        got = 1;
    }
    if (read_thp_file("meminfo", "/proc/meminfo", buf, sizeof buf)) {
        thp_parse_meminfo(buf, &c->memfree_kb, &c->memavail_kb);
        got = 1;
    }
    if (read_thp_file("buddyinfo", "/proc/buddyinfo", buf, sizeof buf)) { c->free2m = thp_parse_buddy_free2m(buf); got = 1; }
    {
        int r = 0;
        if (after) {
            char p[512];
            const char *t = getenv("SRS_TESTING"), *d = getenv("SRS_TEST_THP_DIR");
            if (t && !strcmp(t, "1") && d && d[0] == '/') {
                snprintf(p, sizeof p, "%s/vmstat.after", d);
                r = slurp(p, buf, sizeof buf);
            }
        }
        if (!r) r = read_thp_file("vmstat", "/proc/vmstat", buf, sizeof buf);
        if (r) {
            c->fault_alloc = thp_parse_vmstat(buf, "thp_fault_alloc");
            c->fault_fallback = thp_parse_vmstat(buf, "thp_fault_fallback");
            got = 1;
        }
    }
    return got;
}

/* AnonHugePages (kB) of the mapping that starts at addr, from /proc/self/smaps; -1 = not found.
   A mapping's header line starts with its hex address; its field lines ("AnonHugePages:") with a capital. */
long thp_vma_huge_kb(const void *addr)
{
    FILE *f = fopen("/proc/self/smaps", "r");
    char l[512], want[32];
    int in = 0;
    long kb = -1;
    size_t wl;
    if (!f) return -1;
    snprintf(want, sizeof want, "%lx-", (unsigned long)(uintptr_t)addr);
    wl = strlen(want);
    while (fgets(l, sizeof l, f)) {
        int header = (l[0] >= '0' && l[0] <= '9') || (l[0] >= 'a' && l[0] <= 'f');
        if (header) {
            if (in) break;
            in = !strncmp(l, want, wl);
        } else if (in && !strncmp(l, "AnonHugePages:", 14)) { kb = atol(l + 14); break; }
    }
    fclose(f);
    return kb;
}

/* the same wording as os_fmt_ns in bench_os.c (duplicated: thp_info has no bench_os dependency) */
static void fmt_ns(char *b, size_t n, double ns)
{
    if (ns <= 0) snprintf(b, n, ns < 0 ? "-" : "0 ns");
    else if (ns < 10) snprintf(b, n, "%.1f ns", ns);
    else if (ns < 1000) snprintf(b, n, "%.0f ns", ns);
    else if (ns < 10000) snprintf(b, n, "%.2f \xc2\xb5s", ns / 1e3);
    else if (ns < 100000) snprintf(b, n, "%.1f \xc2\xb5s", ns / 1e3);
    else if (ns < 1e6) snprintf(b, n, "%.0f \xc2\xb5s", ns / 1e3);
    else snprintf(b, n, "%.2f ms", ns / 1e6);
}

/* the defrag sentence (starts with a space); "" when the word is unknown */
static const char *defrag_sentence(const char *w, char *buf, size_t n)
{
    if (!strcmp(w, "defer") || !strcmp(w, "never"))
        snprintf(buf, n, " With defrag=%s, programs get small pages at once instead of waiting.", w);
    else if (!strcmp(w, "madvise") || !strcmp(w, "defer+madvise"))
        snprintf(buf, n, " With defrag=%s, a program that asks for huge pages waits while Linux makes 2 MiB blocks free (compaction).", w);
    else if (!strcmp(w, "always"))
        snprintf(buf, n, " With defrag=always, every program waits while Linux makes 2 MiB blocks free (compaction).");
    else buf[0] = 0;
    return buf;
}

int thp_few_sentence(const thp_ctx *b, long got, long asked, long need, char *out, size_t n)
{
    char d[200];
    if (n) out[0] = 0;
    if (!(asked > 0) || !(got * 4 < asked) || !n) return 0;
    defrag_sentence(b->defrag, d, sizeof d);
    if (b->free2m < 0)
        snprintf(out, n, "Only %ld of %ld got a huge page; SRS could not read how many 2 MiB blocks were free (/proc/buddyinfo).", got, asked);
    else if (b->free2m < need)
        snprintf(out, n, "Few 2 MiB blocks were truly free (%ld MB; the rest is file cache).%s", b->free2m * 2, d);
    else
        snprintf(out, n, "Only %ld of %ld got a huge page although %ld MB of free 2 MiB blocks were listed when the row started; other programs may have taken them first.%s",
                 got, asked, b->free2m * 2, d);
    return 1;
}

int thp_stall_hint(const thp_ctx *c, double worst_ns, char *out, size_t n)
{
    const char *who;
    char w[32];
    if (n) out[0] = 0;
    if (!n || worst_ns < THP_STALL_NS) return 0;
    if (!strcmp(c->defrag, "madvise") || !strcmp(c->defrag, "defer+madvise")) who = "a program that asks for huge pages";
    else if (!strcmp(c->defrag, "always")) who = "every program";
    else return 0;
    fmt_ns(w, sizeof w, worst_ns);
    snprintf(out, n, "Hint: the worst time here (%s) is Linux making a 2 MiB block free before it hands it out (defrag=%s: %s waits for that). "
             "With defrag=defer the wait goes away and such programs get small pages at first. SRS only reads this setting.",
             w, c->defrag, who);
    return 1;
}

double thp_test_num(const char *name)
{
    const char *t = getenv("SRS_TESTING"), *v;
    if (!t || strcmp(t, "1") || !(v = getenv(name)) || !*v) return -1;
    return atof(v);
}
