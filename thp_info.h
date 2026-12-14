/* thp_info.h - the shared huge-page reader (SRS 4.2 A): reads how Linux hands out 2 MiB pages (transparent huge pages),
   so OS Latency and Memory Latency can explain a low huge-page count or a long wait in plain words.
   SRS only reads these settings; it never writes one.

   Test hook: with SRS_TESTING=1 and an absolute SRS_TEST_THP_DIR, every reader takes its file from that folder
   (enabled, defrag, meminfo, buddyinfo, vmstat, vmstat.after) instead of /proc and /sys.

   SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef THP_INFO_H
#define THP_INFO_H
#include <stddef.h>

#define THP_STALL_NS 2000000.0           /* "multi-ms": a worst time of 2 ms or more */

typedef struct {
    char enabled[24], defrag[24];        /* the chosen word: "always", "madvise", "never", "defer", "defer+madvise"; "" = not readable */
    long memfree_kb, memavail_kb;        /* /proc/meminfo; -1 = not readable */
    long free2m;                         /* free 2 MiB blocks: sum over orders k >= 9 of count_k * 2^(k-9), all zones except DMA; -1 = not readable */
    long fault_alloc, fault_fallback;    /* /proc/vmstat thp_fault_alloc / thp_fault_fallback; -1 = not readable */
} thp_ctx;

void thp_mode_word(const char *sysfs_text, char *out, size_t n);          /* "[always] madvise never" -> "always"; no [..] -> "" */
long thp_parse_buddy_free2m(const char *buddyinfo_text);                  /* -1 when no zone line parses */
void thp_parse_meminfo(const char *txt, long *memfree_kb, long *memavail_kb);
long thp_parse_vmstat(const char *txt, const char *key);                  /* exact key match at line start; -1 = absent */
int  thp_enabled_text(char *out, size_t n);                               /* raw "enabled" file text (hook-aware); 0 = not readable */
int  thp_ctx_read(thp_ctx *c, int after);                                 /* 1 = something read; after = 1: the hook's vmstat.after */
long thp_vma_huge_kb(const void *addr);                                   /* AnonHugePages kB of the mapping starting at addr; -1 = not found */
/* 1 = written: asked > 0 and got * 4 < asked ("few"). need = 2 MiB blocks the test held at one time (OS Latency row:
   min(HP_PER_REGION = 32, faults), it unmaps each region; Memory Latency: the whole buffer's blocks). out = the sentence */
int  thp_few_sentence(const thp_ctx *before, long got, long asked, long need, char *out, size_t n);
/* 1 = written: worst_ns >= THP_STALL_NS and defrag is always, madvise or defer+madvise */
int  thp_stall_hint(const thp_ctx *c, double worst_ns, char *out, size_t n);
double thp_test_num(const char *name);                                    /* SRS_TESTING=1 and NAME set: its number; else -1 */

#endif
