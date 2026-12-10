/* burnerd_cpu.h - srs-burnerd's CPU CO session (4.0 chain A Task 7): one session at a time, separate from the GPU's tuning
 * session (burnerd_session.c keeps one card; this keeps the CPU), that writes Curve Optimizer (CO) values one core at a time
 * on request and puts the start values back.
 *
 * The four requests (burnerd_req.h BDM_CPU_*):
 *   cpu_co_session_begin [co_floor] [ignore_smu_tool]   checks, in order: the CPU agreement and cpu.conf (no SMU access before
 *       them), one session at a time, another SMU program running (cs_busy_program: refused "smu-tool-running" naming it
 *       unless the user chose to carry on, ignore_smu_tool), the CPU's write gate (cs_write_gate: Zen 4 desktop Raphael, one
 *       CCD, all 8 cores; it reads every core - the START values), then the record. The session's floor is the stricter of
 *       cpu.conf's floor and co_floor (a request can only tighten it); the cap is 0.
 *   cpu_co_set session, core, co [ignore_smu_tool]       checks the session (and its owner), the CPU agreement again, the core,
 *       the value (outside the floor .. cap is refused, except the core's own start value - the return of a core; a positive
 *       value, and any write to a core whose start value is positive, are always refused: such a core is excluded, SRS never
 *       writes it), a NEW SMU program ("smu-tool-new"), then takes the other tools' SMU locks (cs_tool_lock: ZenSMU's,
 *       linux-ryzen-undervolt's; up to 5 s in all, else "smu-tool-locked" naming the tool), writes the record (phase
 *       "writing", synced; if that fails nothing is sent: "state-unwritable"), sends cs_smu_set, and - after any result but
 *       CS_NOT_SENT - reads EVERY core (cs_smu_read, two agreeing passes) and compares the whole vector with the expected one
 *       (cs_vec_diff, V3: core 0 expected at 0 and read as 0 is "not confirmed", neither a match nor a mismatch). A match:
 *       phase "applied". A mismatch, an unreliable read or a set error ends the session and runs the return at once; the
 *       answer is the error "readback-mismatch" / "write-failed" with "returned" (whether every core reads its start value
 *       again) and "differs" (each core that differed: want, got).
 *       (fix round 1, I2) After a return that failed in this boot, or with a cpu-co-session record already in the state folder,
 *       begin is refused "cpu-return-failed" (restart the PC): the left-over values never become a new session's start, and the
 *       kept record is never overwritten.
 *   cpu_co_heartbeat session                             {"state":"open"}. Any request naming the session counts as one, noted when
 *       it ENDS too (a set may wait 5 s for another tool's lock)
 *   cpu_co_session_end session                           the return; {"returned":true,"cores":[...]} or returned false + why.
 *
 * (Task 8) The watchdog: a thread (bcp_start_thread) gives up a session whose client sent no heartbeat for the heartbeat time
 * (BS_HEARTBEAT_TIMEOUT_MS, 20 s) and puts the start values back AT ONCE (no quiet wait: no reset events apply to the SMU). It
 * also runs bcp_return_soon's return, and the retries: a return that failed leaves the session "returning" (requests naming it:
 * "cpu-session-returning"; begin: "cpu-return-failed") and is tried again every BCP_RETRY_EVERY_MS for BCP_RETRY_FOR_MS; once
 * one succeeds the latch is gone and a new session may begin; after that time it is given up (the record stays: restart the
 * PC). Every return runs on a connection's thread or on this thread - never on the service's main loop, which feeds systemd's
 * watchdog - and each step of it tells the service it is still working (bcp_conf.progress).
 * The start (bcp_load): the record of THIS boot brings the session back (open: its client has the heartbeat time to answer,
 * else the watchdog returns it; "returning": the return is tried again at once, the latch set until it succeeds). A record of
 * an EARLIER boot means the PC went down while SRS had changed a CO: it is renamed "cpu-co-prev" (never a write at the start) and
 * shown in status as "earlier_boot". (Fix round 1, I1) A new boot id does not prove the CPU was reset (kexec): the next begin - of
 * any user - compares the reading it takes anyway with that record, and while any core still reads its test value (cur, or write_co
 * in any phase: a return only records start values) it is refused "cpu-co-not-reset" (not_reset: the cores) unless the user chose
 * to keep the current values as the start values ("accept_current"; warn, don't refuse). (Fix round 2, ruled) The evidence is
 * logged in full on every accept_current and before any clear; the record's owner's begin clears it (with accept_current when
 * cores still match), so does root's accept_current; another user's accept_current begins but KEEPS it (acknowledged in memory for
 * that user in this run). A cpu-co-prev that cannot be used is moved to cpu-co-bad (never "no record"; out of memory: begin reads it
 * again or refuses "try again"). A record that cannot be trusted is never taken as a session: of an earlier boot (its
 * boot line says so) it is moved aside to "cpu-co-bad", and begin then needs accept_current too (nothing can be compared); else it
 * stays where it is, no session begins (restart the PC; remove it by hand if it stays) and status says so (last_return).
 * (Fix round 1, I2) When the read is unreliable, a return writes EVERY core of the session back to its start value (but excluded
 * ones), on every try, retry and restart. (Fix round 1, R-A) A return whose record cannot be written still writes the start values
 * (loudly; "saved": false, "state not saved (disk full?)" in its answer and last_return; also when the record could not be removed
 * afterwards - it stays, a begin is refused, the next start checks the cores again). Progress (the service's watchdog) is noted
 * after every record write and every set. Its own records never touch the GPU's.
 * SIGTERM (bcp_stop_thread): the thread stops, a request at work ends first, later ones are refused; the record stays, nothing is
 * written (the next start of the service in this boot returns it: bcp_load + the watchdog). srs-burnerd --remove is the one place
 * that returns a session with the service stopped (bcp_remove_return, release ruling 2026-12-10).
 *
 * The return (ret_start; End, a safety stop, bcp_return_now, and Task 8's watchdog): up to 3 tries of - the tools' locks; a read
 * of every core; a set of each core whose READ value differs from its start value (falling back to cur and the last write's
 * core when the read is unreliable, F16; core 0 whose start is 0 is written whenever it reads 0, since an echo reads 0 too),
 * each set after the record was written (phase "returning"); a read of every core, compared with the start values. A core
 * whose start value is positive cannot be written (a positive CO is never sent): if it differs, the start values are NOT back.
 * Then chain D's part (bcp_ext.ret_after_co). The outcome goes to "last_return" (status "cpu") and the log. A failure says
 * "restart the PC to get the BIOS values back".
 *
 * The record "cpu-co-session" in the service's state folder (bs_state_put: whole, synced, 0600, root's only) - "key = value"
 * lines as the GPU session's: boot, uid, token, pub, floor, cap, start (0:-10,1:-10,...), cur, phase (open | writing | applied
 * | returning), write_core (-1 = none yet), write_co, hb_boot_ms (the last heartbeat, CLOCK_BOOTTIME), tools ("-" = none).
 * Chain D appends its lines (bcp_ext.rec_put). It is written before EVERY SMU write; it is dropped when the start values are
 * back. This file NEVER notes "tuned" (burnerd_boot.c bb_note_tuned): a CPU crash must not skip the GPU's start-up profile
 * (design 10).
 *
 * Locks: cpu_mu around each request; the other tools' locks next (only a plain root-owned file is one; never opened blocking;
 * the whole return waits for them at most BCP_RETURN_LOCK_MS and never writes while one is held); smu_mu (cpu_smu.c) is taken by
 * cs_smu_set / cs_smu_read themselves and is never held here. Status never takes cpu_mu: it reads a snapshot (snap_mu) that
 * every change updates (fix round 1, I5).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_CPU_H
#define BURNERD_CPU_H

#include "burnerd_api.h"
#include "burnerd_req.h"

#include <stddef.h>

#define BCP_TOOL_WAIT_MS 5000       /* how long a write waits for the other SMU tools' locks, all of them together */
#define BCP_RETURN_TRIES 3          /* the return's tries (each: read, write what differs, read) */
#define BCP_RETURN_LOCK_MS 3000     /* (fix round 1, I5) the whole return waits at most this long for the other tools' locks, all
                                       tries together (later tries do not wait): with a set's own 5 s, cpu_mu is held well under
                                       the service's BD_STUCK_MS (10 s) */

typedef struct {
    const char *root;               /* in front of /sys, /proc, /run ("" = the real system); NULL = not configured: every CPU
                                       request is refused before anything is read */
    long owner_uid;                 /* who owns the state folder (root; the test build: the test's user) - kept for Task 8 */
    int heartbeat_ms;               /* the heartbeat timeout (0 = BS_HEARTBEAT_TIMEOUT_MS; Task 8's watchdog) */
    int test_build;
    void (*gates)(bd_cpu_gates *g); /* the CPU part of the gates: cpu.conf (agreement, floor). NULL = no agreement */
    /* (fix round 1) */
    long lock_owner_uid;            /* the test build only: who stands in for root as the owner of another tool's lock file (the
                                       release build always takes root) */
    void (*progress)(void);         /* NULL, or "still working" for the service's watchdog: called at each step of a return */
    int test_rec_fail_after;        /* the test build only: record writes after this many fail (0 = never) */
    /* (Task 8) */
    int test_retry_ms;              /* the test build only: a failed return is tried again this often (0 = BCP_RETRY_EVERY_MS) */
} bcp_conf;

#define BCP_RETURN_MAX_MS 6000      /* (Task 8) no try of a return begins later than this after the return began: with its 3 s of
                                       lock waits it stays under the service's BD_STUCK_MS (10 s) */
#define BCP_RETRY_EVERY_MS 30000    /* (Task 8) a return that failed is tried again this often ... */
#define BCP_RETRY_FOR_MS (10 * 60 * 1000LL)   /* ... for this long after it first failed (then given up: restart the PC) */

/* once, after bs_configure (the state folder and the boot's id are burnerd_session.c's) */
void bcp_configure(const bcp_conf *c);
/* (Task 8) at the service's start, after bs_load: the records of the state folder (see the top). Sends no SMU command itself:
   a same-boot return to try again is the thread's */
void bcp_load(void);
/* (Task 8) the watchdog's thread; 0 = running. bcp_stop_thread (SIGTERM) waits for a return that runs now (it never holds cpu_mu
   while it waits for the thread), then for a CPU request a connection's thread runs now (nothing is cut off half-way by the
   exit), and refuses every later CPU request ("busy"); the session and its record stay as they are for the next start */
int  bcp_start_thread(void);
void bcp_stop_thread(void);
/* (Task 8) the thread puts the open session's start values back at its next step (within 0.1 s); reason must stay valid (a
   string literal). The test build's SIGUSR2 uses it, so the service's main loop never runs a return itself */
void bcp_return_soon(const char *reason);
/* (release ruling 2026-12-10, owner-approved) srs-burnerd --remove (and so the packages' removal scripts): with the service stopped and
   after bcp_load, a session of THIS boot (open, or its return still being tried) is returned at once - the same return (ret_start: CO,
   then chain D's limits, then the clocks), tried again every second; no new try begins after max_ms (a try under way always ends: it is
   never cut off half-way). 0 = no session of this boot, 1 = its start values are back (the record is dropped), -1 = NOT confirmed back
   (why; the record stays as the evidence). Never called by the running service: a plain stop (SIGTERM) writes nothing (see above) */
int  bcp_remove_return(int max_ms, char *why, size_t n, int *flags);   /* flags (may be NULL): 1 = core 0 not confirmed (V3), 2 = the record could not be removed */
int  bcp_session_loaded(void);   /* 1 = a session of this boot was loaded (bcp_load): --remove says "Putting ... back" first */
/* the four requests (rq->method is BDM_IS_CPU) */
void bcp_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o);
/* status: ,"cpu":{"agreement":A,"floor":F,"floor_source":"...","write":"ok"|"read-only","write_why":"...","session":null|
   {"state":"open"|"returning","uid":U,"id":PUB,"floor":F,"cap":0,"cores":[{"core":N,"start":S,"cur":C}...]},"last_return":null|
   {"id":PUB,"ok":B,"why":"...","at_boot_s":N[,"unconfirmed":[0],"note":"..."][,"kinds":[...]]},"earlier_boot":null|{"boot":ID,
   "uid":U,"id":PUB,"core":N|null,"co":V|null,"phase":"open|writing|applied|returning","start":[{"core":N,"co":V}...],"cur":[...],
   "time":"YYYY-MM-DDTHH:MM:SSZ"|null(, D's members)}(, D's members)}. "write" is the CPU's write gate WITHOUT the reading
   (cs_write_static: status never sends an SMU command); core / co of earlier_boot are the last write the record names (null:
   none yet); time is when the record was last written (UTC). Status never takes cpu_mu (a snapshot) */
void bcp_status_json(bd_buf *o, unsigned uid);
/* the record's text: 0 = every line known (or accepted by chain D's rec_key), once, well formed, and rec_final agrees; -1 = not
   to be trusted (why) */
int  bcp_record_ok(const char *text, char *why, size_t n);
/* tests only: forget the session and the last return in memory (nothing on disk is touched) */
void bcp_forget_all(void);

/* ------------------------------------------------------------------ for chain D (IR-2, accepted 2026-12-06)
   Minimal extension points. With nothing registered, A behaves byte for byte as without them: no extra members, no "kinds",
   the same records. D implements every body; A only calls them. Every member may be NULL (skipped). */
typedef struct {
    void (*begin)(const bd_ctx *ctx, const bd_request *rq, bd_buf *o);   /* (a) after A's checks: appends ,"member":... to the
                                                                            begin answer's result */
    void (*dispatch)(bd_ctx *ctx, const bd_request *rq, bd_buf *o);      /* (b) a D request (BDM_IS_CPU_TUNE, D's), under cpu_mu,
                                                                            after A's session check */
    void (*rec_put)(bd_buf *rec);                                         /* (c) appends D's "key = value" lines to the record.
                                                                            (fix round 1, M5) rec_key / rec_final also run for
                                                                            cpu-co-prev, for an untrusted record and in the fuzz:
                                                                            only load(1) means "this is the live session" */
    int  (*rec_key)(const char *key, const char *val, char *why, size_t n);   /* (c) every key A does not know: 0 = accepted,
                                                                                 -1 = the record is not to be trusted */
    int  (*rec_final)(char *why, size_t n);                               /* (c) at the end of EVERY record check, an early refusal
                                                                            too (reset there what rec_key kept): D's all-or-none
                                                                            check; its result counts only when A trusted the rest */
    void (*load)(int same_boot);                                          /* (d) Task 8: restore D's part on a same-boot restart
                                                                            (1, after A restored its session from the record - D's
                                                                            rec_key saw D's lines just before), or 0 when the record
                                                                            was of an earlier boot (moved to cpu-co-prev). Under
                                                                            cpu_mu; never called when no record was found or it
                                                                            could not be trusted */
    int  (*ret_after_co)(const char *reason, bd_buf *kinds);              /* (e) after A's CO pass: D's return; appends its
                                                                            ,{"kind":...} entries to last_return's "kinds" */
    void (*status)(bd_buf *o, unsigned uid);                              /* (f) Task 8: members inside "cpu" (,"member":...),
                                                                            after A's; never under cpu_mu or snap_mu: D keeps its
                                                                            own snapshot */
    void (*earlier)(bd_buf *o, const char *rec_text);                     /* (g) Task 8: members inside "earlier_boot", after A's;
                                                                            rec_text = cpu-co-prev's whole text (D's lines too) */
} bcp_ext;
/* one D call line in srs_burnerd.c (NULL = none); the pointer is kept, so e must live as long as the service */
void bcp_register_ext(const bcp_ext *e);
/* A's session / owner check for a request naming a CPU session: 0 = it is the open session and the caller's (a heartbeat
   is noted); else the refusal is in o ("no-session", "not-yours", "cpu-session-returning"). Call it with cpu_mu held - as
   bcp_dispatch_ext does */
int  bcp_session_check(const bd_ctx *ctx, const bd_request *rq, bd_buf *o);
/* takes cpu_mu, runs bcp_session_check, then calls ext->dispatch (D's burnerd_api.c line calls this). No ext with a dispatch:
   "not-supported" */
void bcp_dispatch_ext(bd_ctx *ctx, const bd_request *rq, bd_buf *o);
/* (e) for D's safety stops: A's whole return of the open session (its CO pass first, then ext->ret_after_co), the session
   ends. Callable with or without cpu_mu: from ext->dispatch (cpu_mu held by this thread) it does not lock again; from any
   other thread it takes cpu_mu. Nothing open: nothing happens */
void bcp_return_now(const char *reason);
/* (e) 1 once a cpu_co_set of this session reached the SMU's step (phase "writing" recorded); with an ext registered, the
   return skips A's CO pass while it is 0 (SRS wrote no CO: D's H1) */
int  bcp_co_touched(void);

/* the test stub of chain D's extension points (tests/bcp_ext_stub.c; linked into the test build and the unit test only,
   registered there when SRS_BURNERD_TEST_EXT=1): its ext, and how often its dispatch was called */
const bcp_ext *bcp_test_stub_ext(void);
int bcp_test_stub_dispatched(void);

/* ------------------------------------------------------------------ chain D (4.0 CPU writes, Task 6): boost / EPP / highest clock
   in the SAME CPU session, through the extension points above (D's functions are appended to burnerd_cpu.c; with nothing registered
   A behaves byte for byte as before).
   begin        stores the kernel's power state (cpw_ps_read) as the boost tier's START RECORD, writes it to the record, answers
                "boost":{...}|null (+ "boost_why"), and the limits part (Task 11, below). The session opens for CO whatever the boost
                tier says.
   cpu_boost_set  session, [boost] [epp] [max_mhz [core]] [ignore_pstate_tool]: the checks first (all items, before any write),
                then per item (boost, EPP, highest clock; max_mhz without core = every core in order): the kind marked touched and
                the record synced (nothing is written if that fails), the write, the WHOLE state read back and compared with
                cpw_ps_expect (cpw_ps_same). A refusal by the kernel with nothing changed: "sysfs-refused" (the session stays open).
                A mismatch or a failed write: a safety stop through bcp_return_now (CO first, then the clocks).
   the return   (ret_after_co, after A's CO pass): for each kind SRS touched, from a READ: every highest clock that differs from its
                start, then EPP, then boost, then once more every highest clock still off start. Only cpw_ps_return_* with the START
                RECORD (bound-checked against this PC), never a free value; the loop goes through every item whatever an earlier one
                said; up to 3 passes. The record is synced before every write; C.progress after every write.
   record       the boost tier (all or none): boost_start, boost_cur, epp_start, epp_cur, max_start, max_cur, touched, write_kind,
                write_what, pstools. A record without them (A's format) is a session with no boost tier (touched = co only).
   restart      load(1) brings the tier back with the session (the watchdog returns it like CO); load(0) keeps an earlier boot's
                tier as evidence: the next begin whose reading still shows one of its test values gets "boost":null
                (cpu-boost-not-reset) unless the user chose accept_current.
   status       (Task 7, protocol 1.9, cpu-boost-tune-v1) inside "cpu", after A's members: "boost":{"write":"ok"|"read-only","why","start":null|
                {"boost","epp","cores":[{"core","max_mhz"}]},"cur":(same),"epp_locked","epp_why"},"agreement_needed":N. D's own snapshot (taken at
                the end of each hook, under cpu_mu); the power files are read at most once a second; start / cur are null unless A's session is
                open or returning. earlier_boot gains "boost":null (A's record) | {"touched":[...],"start","cur","write"} (earlier hook).
   return       the settle after SRS's own boost return fails closed when the nominal clock cannot be read (that try is not clean)
   (Task 11, cpu-limits-tune-v1) the PBO limits in the same session, a part of their own (fix round 1: not tied to the boost part):
   begin        one cpw_pm_limits (cpw_limits.c: chain C's reader under cs_smu_lock, two agreeing REAL reads) gives the four start limits;
                the limits tier (lim_start, lim_cur, lim_touched, lim_write) is written before any limit write. "limits":{ppt,tdc,edc,tctl,
                tjmax:null,tjmax_source:"none",max,floor,read_only} | null + "limits_why" + "limits_code" (limits-read-only /
                limits-unreadable / cpu-limits-not-reset / state-unwritable). No fused Tjmax is mapped (IR-16): Tctl only lower than its
                start value (R-10). An earlier boot's limits tier that changed a limit is evidence (cpu-limits-prev): while ANY limit it
                changed still reads its test value, limits are null with cpu-limits-not-reset unless accept_current_limits (owner / root clear it;
                accept_current alone never accepts the limits nor clears their evidence - Task 12 fix round 1, I-3).
   cpu_limits_set  session, [ppt_w] [tdc_a] [edc_a] [tctl_c] [ignore_smu_tool]: cpu_allowed (agreement v2), every check first (read-only,
                outside the floor / cpu.conf maximum but the start value, Tctl above start, smu-tool-new, smu-tool-running asked again
                before EVERY limit change, M13), then per limit (PPT, TDC, EDC, Tctl; one already at its value skipped): the tool locks,
                lim_touched / lim_write and the record synced, cs_smu_lim_set, all four read back (every 50 ms for up to 1 s, at least one whole
                read); a difference in any of them or a set error is a safety stop (bcp_return_now; "differs":[{what,want,got}]). A
                refusal after a limit of the same request was applied carries "applied" and "Nothing more was sent".
   the return   between A's CO pass and the clocks (owner M2): each limit whose READ value differs from its start, in order, each write
                read back on all four; up to 3 tries; only the start values. last_return.kinds gains {"kind":"lim",...}.
   status       "limits":{write,why,max,floor,tjmax:null,tjmax_source,start,cur}: no PM read; tjmax_source "not-read-yet" until the
                first begin of this run, then "none". earlier_boot gains "limits" (touched, start, cur, write) or null */
enum { CPW_K_CO = 1, CPW_K_LIM = 2, CPW_K_BOOST = 4, CPW_K_EPP = 8, CPW_K_MAX = 16 };   /* the touched kinds */
/* (Task 7, carried Minor) two clocks in kHz differ: true when either was not READ (0 or less) or they are more than the tolerance apart */
int cpw_khz_differs(long want, long got);
extern const bcp_ext cpw_bcp_ext;                   /* D's hooks for A's bcp_ext (IR-2) */
/* the ext srs_burnerd.c registers: cpw_bcp_ext; the TEST build only with SRS_BURNERD_TEST_EXT=d (A's tests run without an ext and
   with the stub, SRS_BURNERD_TEST_EXT=1, as before) */
const bcp_ext *cpw_bcp_ext_pick(int test_build);
void bcp_pstate_programs(const char *root, char *b, size_t n);   /* kernel-power programs running (research B.4); "" = none */
int  cpw_touched_parse(const char *s, unsigned *kinds);         /* "co,boost,max" or "-" -> CPW_K_*; 0 = ok, -1 = not valid */
void cpw_touched_text(unsigned kinds, char *b, size_t n);       /* the other way ("-" for none) */
/* bcp_record_ok of text and, when trusted, the kinds it says SRS touched: D's touched line, or CPW_K_CO alone for a record
   without the boost tier (A's format); 0 = trusted, -1 = not (why). Tests and the fuzz; never changes the live session */
int  cpw_record_touched(const char *text, unsigned *kinds, char *why, size_t n);

#endif
