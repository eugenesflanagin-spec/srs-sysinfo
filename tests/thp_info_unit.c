/* tests/thp_info_unit.c - unit tests of thp_info.c (SRS 4.2 A): the huge-page readers, parsers and sentences.
   Made-up text only; the hook folder is a throw-away directory. main returns 1 on the first failure.

   SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "thp_info.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(name, cond) do { if (!(cond)) { printf("FAIL %s\n", name); return 1; } } while (0)

static int t_mode_word(void)
{
    char w[24];
    thp_mode_word("always [madvise] never\n", w, sizeof w);
    CHECK("t_mode_word madvise", !strcmp(w, "madvise"));
    thp_mode_word("always defer [defer+madvise] madvise never", w, sizeof w);
    CHECK("t_mode_word defer+madvise", !strcmp(w, "defer+madvise"));
    thp_mode_word("madvise never", w, sizeof w);
    CHECK("t_mode_word none", w[0] == 0);
    return 0;
}

static int t_buddy(void)
{
    const char *t =
        "Node 0, zone      DMA 1 1 1 1 1 1 1 1 1 1 3\n"
        "Node 0, zone    DMA32 5 4 3 2 1 0 0 0 0 4 1\n"
        "Node 0, zone   Normal 900 800 700 600 500 400 300 200 100 9 6\n";
    CHECK("t_buddy 27", thp_parse_buddy_free2m(t) == 27);
    CHECK("t_buddy garbage", thp_parse_buddy_free2m("hello world\nnothing here\n") == -1);
    return 0;
}

static int t_meminfo(void)
{
    long f = 0, a = 0;
    thp_parse_meminfo("MemTotal: 32000000 kB\nMemFree:  1200000 kB\nMemAvailable: 20000000 kB\n", &f, &a);
    CHECK("t_meminfo free", f == 1200000);
    CHECK("t_meminfo avail", a == 20000000);
    thp_parse_meminfo("MemTotal: 32000000 kB\n", &f, &a);
    CHECK("t_meminfo missing free", f == -1);
    CHECK("t_meminfo missing avail", a == -1);
    return 0;
}

static int t_vmstat(void)
{
    const char *t = "thp_fault_alloc 5\nthp_fault_fallback 35\nthp_fault_fallback_charge 0\n";
    CHECK("t_vmstat alloc", thp_parse_vmstat(t, "thp_fault_alloc") == 5);
    CHECK("t_vmstat fallback", thp_parse_vmstat(t, "thp_fault_fallback") == 35);
    CHECK("t_vmstat absent", thp_parse_vmstat(t, "nope") == -1);
    return 0;
}

static thp_ctx mk(const char *defrag, long free2m)
{
    thp_ctx c;
    memset(&c, 0, sizeof c);
    c.memfree_kb = c.memavail_kb = c.fault_alloc = c.fault_fallback = -1;
    snprintf(c.defrag, sizeof c.defrag, "%s", defrag);
    c.free2m = free2m;
    return c;
}

static int t_few_defer(void)
{
    thp_ctx c = mk("defer", 12);
    char out[600];
    CHECK("t_few_defer ret", thp_few_sentence(&c, 1, 5000, 32, out, sizeof out) == 1);
    CHECK("t_few_defer text", !strcmp(out, "Few 2 MiB blocks were truly free (24 MB; the rest is file cache). With defrag=defer, programs get small pages at once instead of waiting."));
    return 0;
}

static int t_few_enough(void)
{
    thp_ctx c = mk("madvise", 9000);
    char out[600];
    CHECK("t_few_enough ret", thp_few_sentence(&c, 10, 100, 32, out, sizeof out) == 1);
    CHECK("t_few_enough start", !strncmp(out, "Only 10 of 100 got a huge page although 18000 MB", 48));
    CHECK("t_few_enough compaction", strstr(out, "(compaction)") != NULL);
    return 0;
}

static int t_not_few(void)
{
    thp_ctx c = mk("madvise", 9000);
    char out[600] = "x";
    CHECK("t_not_few ret", thp_few_sentence(&c, 30, 100, 32, out, sizeof out) == 0);
    CHECK("t_not_few empty", out[0] == 0);
    return 0;
}

static int t_hint(void)
{
    thp_ctx c = mk("defer+madvise", 0);
    char out[600];
    CHECK("t_hint ret", thp_stall_hint(&c, 3.2e6, out, sizeof out) == 1);
    CHECK("t_hint ms", strstr(out, "(3.20 ms)") != NULL);
    CHECK("t_hint only reads", strstr(out, "SRS only reads this setting.") != NULL);
    CHECK("t_hint who", strstr(out, "a program that asks for huge pages") != NULL);
    c = mk("defer", 0);
    CHECK("t_hint defer", thp_stall_hint(&c, 9e6, out, sizeof out) == 0);
    c = mk("always", 0);
    CHECK("t_hint under 2ms", thp_stall_hint(&c, 1.9e6, out, sizeof out) == 0);
    CHECK("t_hint always", thp_stall_hint(&c, 2.5e6, out, sizeof out) == 1 && strstr(out, "every program waits for that") != NULL);
    return 0;
}

static int has_fault(const char *s)
{
    char l[900];
    size_t i;
    for (i = 0; s[i] && i < sizeof l - 1; i++) l[i] = (char)tolower((unsigned char)s[i]);
    l[i] = 0;
    return strstr(l, "fault") != NULL;
}

static int t_no_word_fault(void)
{
    const char *d[] = { "defer", "never", "madvise", "defer+madvise", "always" };
    char out[900];
    size_t i;
    for (i = 0; i < 5; i++) {
        thp_ctx c = mk(d[i], 12);
        CHECK("t_no_word_fault few", thp_few_sentence(&c, 1, 5000, 32, out, sizeof out) == 1 && !has_fault(out));
        c.free2m = 9000;
        CHECK("t_no_word_fault enough", thp_few_sentence(&c, 1, 5000, 32, out, sizeof out) == 1 && !has_fault(out));
        c.free2m = -1;
        CHECK("t_no_word_fault unreadable", thp_few_sentence(&c, 1, 5000, 32, out, sizeof out) == 1 && !has_fault(out));
        c.free2m = 0;
        if (thp_stall_hint(&c, 5e6, out, sizeof out)) CHECK("t_no_word_fault hint", !has_fault(out));
    }
    return 0;
}

static void put(const char *dir, const char *name, const char *txt)
{
    char p[512];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    f = fopen(p, "w");
    if (f) { fputs(txt, f); fclose(f); }
}

static int t_hook(void)
{
    char dir[] = "/tmp/thp-unit-XXXXXX";
    thp_ctx c;
    char buf[64];
    if (!mkdtemp(dir)) { printf("FAIL t_hook mkdtemp\n"); return 1; }
    put(dir, "enabled", "always [madvise] never\n");
    put(dir, "defrag", "always defer defer+madvise [madvise] never\n");
    put(dir, "meminfo", "MemTotal: 100 kB\nMemFree: 40 kB\nMemAvailable: 60 kB\n");
    put(dir, "buddyinfo", "Node 0, zone   Normal 1 1 1 1 1 1 1 1 1 3 2\n");
    put(dir, "vmstat", "thp_fault_alloc 5\nthp_fault_fallback 7\n");
    put(dir, "vmstat.after", "thp_fault_alloc 9\nthp_fault_fallback 8\n");
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_THP_DIR", dir, 1);
    CHECK("t_hook read0", thp_ctx_read(&c, 0) == 1);
    CHECK("t_hook alloc before", c.fault_alloc == 5 && c.fault_fallback == 7);
    CHECK("t_hook enabled", !strcmp(c.enabled, "madvise"));
    CHECK("t_hook defrag", !strcmp(c.defrag, "madvise"));
    CHECK("t_hook meminfo", c.memfree_kb == 40 && c.memavail_kb == 60);
    CHECK("t_hook free2m", c.free2m == 7);
    CHECK("t_hook read1", thp_ctx_read(&c, 1) == 1 && c.fault_alloc == 9 && c.fault_fallback == 8);
    CHECK("t_hook enabled text", thp_enabled_text(buf, sizeof buf) == 1 && strstr(buf, "[madvise]"));
    CHECK("t_hook test_num off-hook", thp_test_num("SRS_TEST_THP_NOPE") == -1);
    { char p[512]; const char *n[] = { "enabled", "defrag", "meminfo", "buddyinfo", "vmstat", "vmstat.after" };
      int i; for (i = 0; i < 6; i++) { snprintf(p, sizeof p, "%s/%s", dir, n[i]); unlink(p); } }
    /* a missing vmstat.after: after=1 reads vmstat */
    put(dir, "vmstat", "thp_fault_alloc 5\nthp_fault_fallback 7\n");
    CHECK("t_hook after fallback", thp_ctx_read(&c, 1) == 1 && c.fault_alloc == 5);
    CHECK("t_hook missing file", c.free2m == -1 && c.memfree_kb == -1 && c.enabled[0] == 0);
    { char p[512]; snprintf(p, sizeof p, "%s/vmstat", dir); unlink(p); }
    /* without SRS_TESTING the folder is ignored: a sentinel only the hook holds must not appear */
    unsetenv("SRS_TESTING");
    put(dir, "vmstat", "thp_fault_alloc 987654321\nthp_fault_fallback 987654321\n");
    put(dir, "enabled", "[always] madvise never\n");
    thp_ctx_read(&c, 0);
    CHECK("t_hook ignored without SRS_TESTING", c.fault_alloc != 987654321 && c.fault_fallback != 987654321);
    { char p[512]; snprintf(p, sizeof p, "%s/vmstat", dir); unlink(p);
      snprintf(p, sizeof p, "%s/enabled", dir); unlink(p); }
    rmdir(dir);
    unsetenv("SRS_TEST_THP_DIR");
    return 0;
}

static int t_vma(void)
{
    size_t two = 2u << 20, len = 4u << 20;
    char *m = mmap(NULL, len + two, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    char *a;
    size_t i;
    CHECK("t_vma mmap", m != MAP_FAILED);
    a = (char *)(((unsigned long)m + two - 1) & ~(unsigned long)(two - 1));
    madvise(a, two, MADV_HUGEPAGE);
    for (i = 0; i < two; i += 4096) a[i] = 1;
    /* madvise on [a, a + 2 MiB) splits a mapping that starts at a; its value is the host's, so only >= 0 is asserted */
    CHECK("t_vma found", thp_vma_huge_kb(a) >= 0);
    munmap(m, len + two);
    return 0;
}

static int t_test_num(void)
{
    unsetenv("SRS_TESTING");
    setenv("SRS_TEST_THP_GOT", "3", 1);
    CHECK("t_test_num off", thp_test_num("SRS_TEST_THP_GOT") == -1);
    setenv("SRS_TESTING", "1", 1);
    CHECK("t_test_num on", thp_test_num("SRS_TEST_THP_GOT") == 3);
    unsetenv("SRS_TEST_THP_GOT");
    CHECK("t_test_num unset", thp_test_num("SRS_TEST_THP_GOT") == -1);
    unsetenv("SRS_TESTING");
    return 0;
}

int main(void)
{
    if (t_mode_word() || t_buddy() || t_meminfo() || t_vmstat() || t_few_defer() || t_few_enough() || t_not_few() ||
        t_hint() || t_no_word_fault() || t_hook() || t_vma() || t_test_num())
        return 1;
    puts("thp_info_unit: all ok");
    return 0;
}
