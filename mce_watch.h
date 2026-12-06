/* mce_watch.h - machine-check reports from the kernel log, tied to CPUs (for the Core Cycler).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_MCE_WATCH_H
#define SRS_MCE_WATCH_H

#include <stddef.h>

typedef struct {
    int cpu;            /* the CPU number the report names (-1 = none) */
    int bank;           /* machine-check bank (MCn), -1 = none */
    int corrected;      /* 1 = corrected, 0 = uncorrected / deferred */
    int shared;         /* 0 only for a per-core unit (Load Store, Instruction Fetch, L2, Decode, Execution, Floating Point);
                           1 for everything else (L3, memory controller, Coherent Station, PIE, unknown, no unit) and for a
                           report that could not be tied to a CPU (cpu -1): not one core's fault */
    char what[64];      /* the unit named by the extended error code, e.g. "Decode Unit" ("" = none) */
    long long t_us;     /* kernel time of the block's first line in microseconds (0 = plain text, no time) */
} mce_event;

/* The unit class of a report (Memory Test, 4.0; chain C's monitor uses it too). shared == 0 = CORE (one core's own unit);
   the memory controller (what "Unified Memory Controller") = MEM; no CPU or no unit named = UNTIED (cannot be tied to
   anything); everything else (L3, Coherent Station, PIE, ...) = FABRIC. Pure: it never changes the event. */
enum { MCE_C_MEM, MCE_C_FABRIC, MCE_C_CORE, MCE_C_UNTIED };
int mce_class(const mce_event *e);

typedef struct mce_watch mce_watch;

/* Starts reading the kernel log from now on. NULL + a plain sentence in why when it cannot be read
   ("errors not checked: ..."). Tests: SRS_TESTING=1 + SRS_TEST_CYCLER_KMSG=<file> reads that file from its start and
   follows what is appended to it. */
mce_watch *mce_open(char *why, size_t n);
/* The reports completed since the last call (a block is complete at the next block's start or after 1 s of quiet). */
int mce_poll(mce_watch *w, mce_event *ev, int max);
/* Ends the open block now and returns what is left (at most max): call it before mce_close, or the last report is lost. */
int mce_flush(mce_watch *w, mce_event *ev, int max);
/* How often the kernel log overran since mce_open (it wrote faster than SRS read: lines were lost, so a machine-check
   report may have been missed). 0 = none. Tests: SRS_TEST_CYCLER_KMSG_OVERRUN=1 (with SRS_TEST_CYCLER_KMSG) makes the
   first mce_poll count one. */
int mce_lost(const mce_watch *w);
/* The kernel's hardware-poison lines ("Memory failure: 0x...: ..." - the pattern ^Memory failure: 0x[0-9a-f]+: , a superset
   of data/explain/cpu.txt's mem-hardware-memory-failure entry) read by the last mce_poll: pfn and kernel time in
   microseconds (t_us may be NULL; 0 for a plain-text line). Returns the number stored (at most max). The lines are kept in
   a side queue of 32; a line beyond it is counted in mce_memfail_lost() (running total). The queue is cleared at the start
   of every mce_poll (mce_flush reads nothing and leaves it), so call this right after the poll (memtest_sys.h's
   mtest_mce_poll does both); lines the next poll clears before they were handed out are added to mce_memfail_lost too. These lines never reach
   the machine-check parser: mce_poll / mce_flush results are the same with or without them. Only a watch (mce_open) sees
   them; mce_parse_text does not. */
int mce_memfail(mce_watch *w, unsigned long long *pfn, long long *t_us, int max);
int mce_memfail_lost(const mce_watch *w);
void mce_close(mce_watch *w);
/* The same from text: raw /dev/kmsg records ("6,1234,5678,-;...") or plain lines; lines starting "#" are ignored.
   Everything in the text is complete. Returns the events stored in ev (at most max). */
int mce_parse_text(const char *text, mce_event *ev, int max);

#endif
