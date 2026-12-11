/* mce_monitor.h - the machine-check monitor (SRS 4.0 "see everything", chain C, task 5).
 *
 * Counts the machine-check reports in the kernel log per core, per bank (unit) and per kind, since boot, then live while a
 * window or `sysreport-search cpu mce --follow` keeps it open. It reads /dev/kmsg itself (as the user, read only, from the
 * oldest record), keeps only the machine-check lines, and every time the log has been quiet for 1 s (and at open) runs
 * the WHOLE kept text through mce_parse_text() again: the counts are rebuilt, never added up event by event, so a burst of
 * "Machine check events logged" headers ahead of their blocks cannot be counted twice. mce_watch.c/.h are chain B's and are
 * used here only through that one public function.
 *
 * Kind (F4): pairing class lines with events is not reliable (a block can start without a class line, one class line can cover
 * two blocks), so "corrected or not" comes from mce_event.corrected alone. Until chain B's separate "deferred" member exists
 * (request R3, Task 19) the second count is "uncorrected or deferred"; MCM_UNCORRECTED and MCM_DEFERRED stay empty.
 *
 * Never "no errors" when the log was not fully read: a log this user cannot read, lost lines (overrun), a log that has
 * wrapped (the first record's sequence number is above 0: counted "since the oldest kernel line still kept", never "since
 * boot") and more than MCM_KEEP_LINES machine-check lines (counts from the newest lines only) are each said.
 *
 * 4.0.1 (owner note n4): the kernel's log is small on some PCs and wraps soon after boot (15 minutes on the owner's). Opened with
 * MCM_OPEN_JOURNAL, a wrapped log is completed from the systemd journal: `journalctl -k -b 0 -o json` (read only, as the user, a fixed
 * argument list, no shell, at most MCM_JOURNAL_SECS and 64 MB) gives this boot's kernel lines; those OLDER than the kernel log's oldest
 * kept line (by the kernel's own time stamp, _SOURCE_MONOTONIC_TIMESTAMP, so no line is counted twice) go in front of the kept
 * lines, as /dev/kmsg records, and the same matching counts them. Only when the journal reaches back to the boot's first kernel
 * line (time stamp 0) and up to the kernel log's oldest line are the counts "since boot" (wrapped 0, journal 1); otherwise wrapped
 * stays 1 and journal_why says why the journal could not fill the gap (no journalctl; nothing readable - a user outside the
 * systemd-journal group sees no kernel lines; the journal itself starts later; too slow or too big). The CPU checks open without it
 * (they count what is new during a run).
 *
 * Test hooks (SRS_TESTING=1 only; the real /dev/kmsg is never read in a test): SRS_TEST_CPUSEE_KMSG=<file> raw /dev/kmsg
 * records (or plain lines), read from its start and followed; SRS_TEST_CPUSEE_KMSG_EPERM=1 as dmesg_restrict;
 * SRS_TEST_CPUSEE_KMSG_OVERRUN=1 counts one overrun; SRS_TEST_CPUSEE_KMSG_OVERRUN_MS=<ms> counts one overrun at the first read
 * at least ms after mcm_open (an overrun in the middle of a run); SRS_TEST_CPUSEE_QUIET_MS=<ms> replaces the 1 s quiet time.
 * SRS_TEST_CPUSEE_JOURNALCTL=/abs/path: a stand-in program run the way journalctl is (the same arguments, the pipe, the time limit,
 * the exit status); without it a test never runs journalctl (journal_why says so). SRS_TEST_CPUSEE_JOURNAL_SECS=<s> replaces the
 * time limit.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_MCE_MONITOR_H
#define SRS_MCE_MONITOR_H

#include "cpu_topo.h"
#include "mce_watch.h"

#include <stddef.h>

/* MCM_UNCORRECTED and MCM_DEFERRED are used only once B's mce_event kind member exists (request R3, Task 19);
   until then every not-corrected decoded event is MCM_UNCORR_OR_DEFERRED */
enum { MCM_CORRECTED, MCM_UNCORR_OR_DEFERRED, MCM_UNCORRECTED, MCM_DEFERRED, MCM_UNDECODED };
typedef struct { int corrected, uncorr_or_deferred, uncorrected, deferred, undecoded; } mcm_n;

#define MCM_LAST 16
#define MCM_BANKS 64
#define MCM_KEEP_LINES 20000

/* core = the "Core N" (ct_core.index) of ev.cpu, filled by mcm_count in the counts' last[] list; -1 = not known (mcm_events leaves it -1) */
typedef struct { mce_event ev; int kind; int core; } mcm_event;

typedef struct {
    int checked;                 /* 1 = the kernel log was read; 0 = not checked, why says why (the counts are then meaningless) */
    char why[200];
    int lost;                    /* times the kernel log overran: lines were lost, errors may have been missed */
    int wrapped;                 /* the first record's sequence number was > 0: "since the oldest kernel line still kept" */
    int trimmed;                 /* more than MCM_KEEP_LINES machine-check lines: counts from the newest lines only */
    int journal;                 /* (n4) the kernel log had wrapped and the systemd journal filled the gap: counted since boot */
    char journal_why[200];       /* (n4) the kernel log has wrapped and the journal could not fill the gap: why ("" otherwise) */
    int journal_pending;         /* (fix round 1, I-2) set by a window while the journal is read off its main loop: wrapped, the
                                    journal's part still to come (never a final answer) */
    mcm_n total, shared;         /* shared = not one core's (mce_event.shared) */
    int ncore;                   /* cores with at least one error, ascending: core[i] >= 0 is "Core N" (ct_core.index);
                                    a CPU that is in no core of the list is stored as -1 - cpu */
    int core[CT_MAX_CORES];
    mcm_n per_core[CT_MAX_CORES];
    int nbank, bank[MCM_BANKS];  /* banks with at least one error, ascending (shared units too) */
    char what[MCM_BANKS][64];    /* the unit the first report of that bank named ("" = none) */
    mcm_n per_bank[MCM_BANKS];
    int nlast;
    mcm_event last[MCM_LAST];    /* newest first */
} mcm_counts;

typedef struct mcm mcm;
/* Reads the kernel log from its oldest record. NULL + out->checked 0 + out->why when it cannot be read. */
mcm *mcm_open(const ct_core *c, int n, mcm_counts *out);
/* (n4) mcm_open, and flags MCM_OPEN_JOURNAL: a wrapped kernel log is completed from the systemd journal (see above) */
#define MCM_OPEN_JOURNAL 1
#define MCM_JOURNAL_SECS 10
mcm *mcm_open_opts(const ct_core *c, int n, mcm_counts *out, int flags);
/* (fix round 1, I-2) the same in two parts, so a window never waits for journalctl on its main loop or before its first sample:
   mcm_wants_journal: 1 = the log has wrapped and the journal has not been asked yet; mcm_journal_read (any thread; it touches no
   mcm) runs journalctl for the lines older than before_us (mcm_first_us); mcm_journal_apply (the thread that owns m) puts them in
   front of the kept lines when they fill the gap, or the reason in journal_why, rebuilds the counts and frees j; 1 = filled */
typedef struct mcm_jr mcm_jr;
int       mcm_wants_journal(const mcm *m);
long long mcm_first_us(const mcm *m);
mcm_jr   *mcm_journal_read(long long before_us);
int       mcm_journal_apply(mcm *m, mcm_jr *j, mcm_counts *out);
void      mcm_journal_free(mcm_jr *j);
/* (re-review N-1) a reading that did not happen, with its reason (for example no thread to run it): applied, it keeps the kernel
   log's counts and says why */
mcm_jr   *mcm_journal_not_read(const char *why);
/* (I-2) the srs-gui hook for the Machine Checks item: the counts with the journal's part, read in a worker thread (NULL while that
   runs; the item then shows the kernel log's counts and says the journal is being read, and the window draws it again when done).
   Without the hook (the command line, -save) the item reads the journal itself */
extern const mcm_counts *(*srs_mce_async)(void);
/* Reads what is new; the counts are rebuilt when the log has been quiet for 1 s. out is always filled. Returns how many
   more events the counts hold than at the last call (0 = nothing new). */
int  mcm_poll(mcm *m, mcm_counts *out);
/* mcm_poll, and also: now = 1 rebuilds the counts from the whole kept text NOW, without waiting for the log to go quiet (the CPU
   checks close a step's row with it; still rebuild-only, never event by event). When the counts were rebuilt with more events,
   *first_s / *last_s (CLOCK_MONOTONIC seconds; NULL = not wanted) say when the oldest and newest of the lines counted this time
   were read from the log; otherwise they are left as they are. Returns the events more than at the last call. */
int  mcm_poll_at(mcm *m, int now, mcm_counts *out, double *first_s, double *last_s);
void mcm_close(mcm *m);
/* pure: mce_parse_text(text) with each event's kind from ev.corrected (cpu -1 and no bank or unit = MCM_UNDECODED).
   Returns the events stored (at most max). */
int  mcm_events(const char *text, mcm_event *ev, int max);
/* pure: counts from scratch (the checked / why / lost / wrapped / trimmed members are left as they are) */
void mcm_count(mcm_counts *k, const ct_core *c, int n, const mcm_event *e, int nev);
/* "Core 3: corrected error in the Decode Unit (bank 3) - ...", one event in plain English */
void mcm_line(const mcm_event *e, char *b, size_t n);
struct srs_out;
void mcm_render(struct srs_out *o, const mcm_counts *k);

#endif
