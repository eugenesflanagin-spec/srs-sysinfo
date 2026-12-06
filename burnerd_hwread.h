/* burnerd_hwread.h - srs-burnerd's CPU hardware reads (SRS 4.0 "see everything", chain C, tasks 9-11). READ ONLY.
 *
 * Four requests, one answer function (burnerd_api.c's dispatch line: BDM_IS_HWREAD):
 *   cpu_pm_read  (no fields)      the ryzen_smu driver's PM table, raw, at most one fresh read per user (peer uid) a second
 *                                 (owner rule PLATYPUS, contract AM-5): a second ask within the second gets the cached answer
 *                                 with its age. Under the one SMU lock (cs_smu_lock), through cpu_pm.c's reader (whose own
 *                                 limiter keeps the whole process at one real read a second).
 *   umc_read     ("channel": N)   the named memory-controller (UMC) registers of one channel (cpu_hwread.c chr_umc_named:
 *                                 the client names a channel, never an address). Each word is selected and read twice
 *                                 through the driver's smn file; a word whose two reads disagreed 3 times is "unstable".
 *                                 One SMN user at a time with srs-root: first its lock file /run/srs-smn.lock (flock, at
 *                                 most 2 s, then "busy"), THEN cs_smu_lock. Cached 1 s per channel for the whole PC.
 *   msr_read, ec_read             not built yet (tasks 10 and 11): "not-here".
 * The one SMN function is burnerd_hwread.c's bhr_smn_read32: a 4-byte write (it only selects the address the driver then
 * reads; an 8-byte write would be a real SMN write, and there is no code path that makes one) and a 4-byte pread.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_HWREAD_H
#define BURNERD_HWREAD_H

#include "burnerd_api.h"
#include "burnerd_req.h"

#define BHR_CACHE_MS 1000           /* cpu_pm_read per user, umc_read per channel: one fresh read a second */
#define BHR_LOCK_WAIT_MS 2000       /* the longest wait for srs-root's SMN lock before "busy" */
#define BHR_TRIES 3                 /* a UMC word whose two reads disagree this many times is "unstable" */

/* the four reads (rq->method is BDM_CPU_PM_READ, BDM_MSR_READ, BDM_UMC_READ or BDM_EC_READ) */
void bhr_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o);

#endif
