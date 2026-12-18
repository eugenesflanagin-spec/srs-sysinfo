/* burnerd_hwread.h - srs-burnerd's CPU hardware reads (SRS 4.0 "see everything", chain C, tasks 9-11) and, from 4.2.2, the NVMe
 * power-state read. READ ONLY.
 *
 * Five requests, one answer function (burnerd_api.c's dispatch line: BDM_IS_HWREAD):
 *   cpu_pm_read  (no fields)      the ryzen_smu driver's PM table, raw, at most one fresh read per user (peer uid) a second
 *                                 (owner rule PLATYPUS, contract AM-5): a second ask within the second gets the cached answer
 *                                 with its age. Under the one SMU lock (cs_smu_lock), through cpu_pm.c's reader (whose own
 *                                 limiter keeps the whole process at one real read a second).
 *   umc_read     ("channel": N)   the named memory-controller (UMC) registers of one channel (cpu_hwread.c chr_umc_named:
 *                                 the client names a channel, never an address). Each word is selected and read twice
 *                                 through the driver's smn file; a word whose two reads disagreed 3 times is "unstable".
 *                                 One SMN user at a time with srs-root: first its lock file /run/srs-smn.lock (flock, at
 *                                 most 2 s, then "busy"), THEN cs_smu_lock. Cached 1 s per channel for the whole PC.
 *   msr_read     ["msr": "0x.."]  (task 10) one MSR of cpu_hwread.c's allow-list (chr_msr_allowed; refused before any descriptor
 *                                 is touched), or none = the named list, on every CPU whose /dev/cpu/N/msr systemd opened READ-ONLY
 *                                 and handed over (the unit's OpenFile= lines; DeviceAllow=char-cpu/msr r). The service holds no
 *                                 capability and never opens an msr file itself: msr_open needs CAP_SYS_RAWIO at open, and a
 *                                 read-only descriptor cannot write (pwrite fails with EBADF). An MSR a CPU lacks is "not readable"
 *                                 for that CPU, never 0. Called only when the user makes or refreshes [msr-view]. At most ONE
 *                                 FRESH READ OF EACH MSR A SECOND PER USER (peer uid; 16 users kept, least recently used goes):
 *                                 a row read within the second is answered from that user's cache, with "age_ms"; a bank
 *                                 register is not cached, but asked at most once a second per user (else "busy"); a user's
 *                                 second request waits for its first (fix round 1, review I1).
 *   ec_read      (no fields)      (task 11) the embedded controller's 256 registers, whichever bank the EC is on: ec_sys's debugfs
 *                                 file <root>/sys/kernel/debug/ec/ec0/io opened O_RDONLY, 256 bytes read 4 at a time (pread), closed
 *                                 at once; a read still running after 5 s stops: "partial" (ok false, "partial":{"n","bytes"}, never
 *                                 a full reading; fix round 1, review M3); with
 *                                 write_support from <root>/sys/module/ec_sys/parameters/write_support (true is a WARNING, not a
 *                                 refusal: "ec_sys was loaded with writing allowed by another program or setting; SRS still only
 *                                 reads"; not readable = null, never false). SRS NEVER writes the EC: no write-open of io, no bank
 *                                 switch (register 0xFF belongs to the board's own EC driver). One fresh read a second FOR THE WHOLE
 *                                 PC (so also at most one a second per user), counted from each open of io, with "age_ms"; while a
 *                                 read runs each user may have one request waiting for it (at most 2 s), a second one is "busy".
 *                                 ec_sys not loaded: "not-here" "the EC reader (ec_sys) is not loaded" (srs-root --ec-sys load loads
 *                                 it, write_support=0, and unloads it again after use; its marker /run/srs-ec-sys.loaded holds the
 *                                 inode number of /sys/module/ec_sys, the instance it loaded - fix round 1, review I1).
 *   nvme_ps_read (no fields)      (4.2.2) each NVMe controller's current power state and that state's rated maximum power (burnerd_nvme.c:
 *                                 Admin Identify + Get Features only, devices opened O_RDONLY). At most one fresh read per user (peer
 *                                 uid) in 5 s - a request may wake a drive from a non-operational state - a second ask within the 5 s
 *                                 gets the cached answer with its age. Answer: {"ok":true,"age_ms":N,"nvme":[{"ctrl","ok","ps","npss",
 *                                 "max_w","nonop"} | {"ctrl","ok":false,"why"}]}. The watts are the drive's rating, never a measurement.
 * The one SMN function is burnerd_hwread.c's bhr_smn_read32: a 4-byte write (it only selects the address the driver then
 * reads; an 8-byte write would be a real SMN write, and there is no code path that makes one) and a 4-byte pread.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_HWREAD_H
#define BURNERD_HWREAD_H

#include "burnerd_api.h"
#include "burnerd_req.h"

#define BHR_CACHE_MS 1000           /* cpu_pm_read per user, umc_read per channel: one fresh read a second */
#define BHR_NVME_CACHE_MS 5000      /* nvme_ps_read per user: one fresh read in 5 s */
#define BHR_LOCK_WAIT_MS 2000       /* the longest wait for srs-root's SMN lock before "busy" */
#define BHR_TRIES 3                 /* a UMC word whose two reads disagree this many times is "unstable" */
#define BHR_MSR_MAJOR 202           /* /dev/cpu/N/msr: char 202:N (arch/x86/kernel/msr.c, "cpu/msr") */
#define BHR_MAX_FDS 1024            /* the most descriptors bhr_take_open_files looks at (256 msr + a socket, with room) */

/* the five reads (rq->method is BDM_CPU_PM_READ, BDM_MSR_READ, BDM_UMC_READ, BDM_EC_READ or BDM_NVME_PS_READ) */
void bhr_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o);

/* task 10: srs_burnerd.c's activated_fd() calls this once, before any thread exists, with LISTEN_FDS and LISTEN_FDNAMES. Of the
   descriptors 3 .. 3 + LISTEN_FDS - 1 it KEEPS each one named "msrN" (N 0 .. 255, plain decimal) that is a character device of
   major 202 (cpu/msr) with minor N, opened read-only, the first of its name (FD_CLOEXEC is set on it); it CLOSES every other one
   that is not a socket, and says so in the service's log. There is no test-mode branch: tests/fake_hw_c.c makes its made-up
   files look like char 202:N. Then it puts the one socket on 3 (a kept descriptor on 3 is first moved to a number >= 4) and
   returns "1"; with no socket or more than one, or a LISTEN_FDS that is not a number 1 .. 1024, it returns listen_fds as it
   was (activated_fd's "exactly one" check then refuses as before). NULL in, NULL out */
const char *bhr_take_open_files(const char *listen_fds, const char *fdnames);
/* the status answer's block: ,"hw_read":{"msr_cpus":N} (N = the descriptors kept) */
void bhr_status(bd_buf *o);

#endif
