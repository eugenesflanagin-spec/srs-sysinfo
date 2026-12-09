/* cpw_limits.h - srs-burnerd's ONE read of the four PBO limits (PPT, TDC, EDC, Tctl) from the SMU's PM table (4.0 chain D,
 * Task 11). LINKED INTO srs-burnerd AND ITS TEST BUILDS ONLY (BURNERD / BURNERDLIB): the GUI and the CLI never read limits this way.
 *
 * cpw_pm_limits is the only D function that reads the PM table (contract §2, M7). It goes through chain C's reader in cpu_pm.c in
 * C's gated order, each read under the one SMU lock (cs_smu_lock .. cs_smu_unlock):
 *   cpm_read_header (stat + the small header files: no SMU transfer) -> cpm_gate (only the 0x540104 table, Zen 4 desktop: an
 *   unknown version costs no SMU transfer and gives "limits unreadable") -> cpm_read_table_aged -> cpm_decode -> cpm_get for
 *   CPMF_PPT_LIMIT, CPMF_TDC_LIMIT, CPMF_EDC_LIMIT, CPMF_THM_LIMIT.
 * Anything cpm_get does not call CPM_OK (out of range: 0 or above the row's top - PPT / TDC / EDC 1000, Tctl 115; not mapped; not
 * read) is "not read" (-1): never a value, never a match (interface-diff #47).
 *
 * ONLY FRESH TABLES COUNT. cpu_pm.c keeps the PM table at most once a second per folder for the whole process (owner rule PLATYPUS),
 * shared with chain C's cpu_pm_read: a read within that second gets the last table again, with its age. A read-back must see the table
 * as it is AFTER a write, so the first table of a call counts only when it was read from the SMU after the call began (age turned into
 * the moment of that read: never later than the truth), and the second only when it is ANOTHER table, read after the first. A table
 * read by chain C's cpu_pm_read after the call began counts too (so a window that polls cpu_pm_read once a second cannot starve a
 * read-back). Otherwise the call lets the SMU lock go and waits for the limiter (cpm_read_wait_s). So each read can wait up to one
 * second, and one cpw_pm_limits call - two agreeing reads - takes up to about two seconds on a real PC (the tests shorten the second
 * with SRS_TEST_CPUSEE_PM_MIN_MS).
 *
 * Two agreeing reads: every limit within 0.5 of the read before it, or "not read" in both; up to CS_TRIES + 1 reads in all.
 *
 * No fused Tjmax, Fmax or PBO scalar field is mapped for this table (Task 2, research A.5 / A.6; C's map has no such row, IR-16):
 * tjmax, fmax_mhz and scalar_x10 are always -1 ("not read"). R-10 then holds: Tctl may only be LOWERED from its start value.
 * No SMU command is sent here, ever (no "get" message): the limits come from the PM table alone.
 *
 * Test build only (SRS_BURNERD_TEST, with SRS_TESTING=1): SRS_TEST_CPUTUNE_PMLOG=<file> - every real table read made here appends one
 * line "pm_table read" to that file, so a test can count them (chain C's made-up hardware does not log pm_table reads; a limiter copy
 * is not a real read and is not logged).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPW_LIMITS_H
#define SRS_CPW_LIMITS_H

#include "cpu_smu.h"   /* CS_LIM_*, COS_*, CS_TRIES */

typedef struct { int state; double v[CS_LIM_N]; int tjmax; int fmax_mhz, scalar_x10; char why[240]; } cpw_limits;
    /* v < 0 = not read; tjmax / fmax_mhz / scalar_x10 -1 = no PM field (R-10; B3 "not read"); state COS_*:
       COS_OK = two agreeing real reads of a 0x540104 table (each v[] may still be -1); COS_NO_DRIVER = no ryzen_smu folder;
       COS_NOT_YET = a table version SRS does not know (nothing read); COS_FAILED = could not be read or did not agree (why) */
int cpw_pm_limits(const char *root, cpw_limits *out);   /* 0 = COS_OK; under cs_smu_lock (taken per read; never call it holding smu_mu) */
/* srs-burnerd's "still working" note for its watchdog (bcp_conf.progress), called after every read and every wait inside cpw_pm_limits
   (one call can wait several seconds for the limiter); NULL = none */
void cpw_pm_limits_progress(void (*fn)(void));

#define CPW_PM_READ_WAIT_MS 2500    /* the longest one read waits for the limiter (its second, plus slack); past it the read fails */

#endif
