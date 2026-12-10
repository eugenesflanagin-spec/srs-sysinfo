/* cpu_tune.h - the window's and the command line's side of the CPU Curve Optimizer (CO) session (4.0 chain A, Task 9).
 *
 * The CO Search window and "co-search" reach srs-burnerd's CPU session through this file only. It builds the four requests
 * (cpu_co_session_begin, cpu_co_set, cpu_co_heartbeat, cpu_co_session_end) and reads the answers; it never writes the SMU
 * itself, not even when SRS runs as root (every write goes through srs-burnerd). The request texts are fixed here: the client
 * never sends a message ID or a core mask, only "Core N" and a value. Requests go through gtune_bd_send (gpu_tune.c).
 *
 * It also holds the user's CPU agreement (SRSDEF.ini "CPU Tuning Agreement = V, DATE"; the administrator's is in the
 * service's cpu.conf), the service's "cpu" status block, and the SMU tools scan: programs running now (cs_busy_program) and
 * the SMU appliers enabled to run at boot (read-only look at ROOT/etc/systemd/system/NAME.wants).
 *
 * Fail closed: an answer that cannot be read, an answer that never came, a refusal this file does not know - each is a state
 * the caller must show (code + msg), never "all well". Warn, don't refuse: a refusal that the user may decide over (another
 * SMU program running, a CPU that still holds the last session's test values, a damaged earlier record) is returned with
 * s->ask naming the question; the caller asks (Continue / Cancel) and calls again with the user's answer.
 *
 * Test mode as gtune_cpu_co: with any sign of a test, only SRS_TESTING=1 with a made-up SRS_TEST_SYSFS_ROOT and a test
 * SRS_BURNERD_SOCKET (never the real socket) are used; otherwise nothing is sent and nothing real is read.
 *
 * CALLING RULES (Tasks 11 and 13 read this header only)
 *   - Threads: never from the GTK main thread (a set can take seconds). ONE call at a time per ctune_session: never a heartbeat while a
 *     set (or end) runs - every call writes code, msg, open and ok_ms. Suspend the heartbeat timer during a set; the service counts a set
 *     as a heartbeat at its start and its end, and its watchdog cannot fire while the set runs.
 *   - A ctune_session starts ZEROED (calloc / memset 0 once): begin trusts s->open and s->pub. The same struct is used for every session
 *     of the window; do not zero it between sessions (a refused begin's answers and an unconfirmed earlier session live in it).
 *   - The user's Continue on "another SMU program is running" is kept in the session for the NEXT question: ctune_begin* remembers the
 *     exact programs that were running when the user answered, and reuses the answer only while the running programs are the same or
 *     fewer, for 120 s counted from the answer (never extended). A new program asks again. The service asks about programs before
 *     "the CPU still holds the last test values", so the two questions cannot loop; the answer to the second (accept_current) is
 *     NEVER kept: pass it on the call the user answered it on. Cancel: call ctune_cancel(s). A refusal that is not the second question,
 *     and a successful begin, also forget the answer.
 *   - An earlier session that is not confirmed back (its end or return was not confirmed, or its heartbeat gave up) stays addressable:
 *     s->pub / s->token are kept, ctune_end and ctune_return_check work on it, and a new begin is refused "session-held" while the
 *     service still shows it open or returning. Nothing is ever shown "green" for a session that is not confirmed back (s->returned).
 *   - Orange, not green: every return that is not a plain success carries a reason in s->code / s->msg; show it.
 *
 * PER-CALL TABLE: the return value, and the state it leaves in the session
 *   ctune_begin / ctune_begin_accept
 *     CTUNE_OK 0             open = 1, token / pub / start values set, ask = 0
 *     CTUNE_REFUSED 1        open = 0; ask says the question (CTUNE_ASK_SMU_TOOL, CTUNE_ASK_CURRENT) or none (a plain refusal). Code
 *                            "session-held" / "session-open": an earlier session is still held (open may be 1: end it first)
 *     CTUNE_NOT_SENT 2       open = 0; nothing reached the service (code no-service, test-mode, sandbox)
 *     CTUNE_UNKNOWN 4        open = 0; sent, no readable answer. A session may exist: the service gives an unseen one up after 20 s
 *   ctune_set
 *     CTUNE_OK 0             open = 1; rb = every core read back; unconfirmed = core 0 not confirmed
 *     CTUNE_REFUSED 1        open = 1 (still held). ask: CTUNE_ASK_SMU_TOOL (smu-tool-new: Continue = again with ignore), CTUNE_ASK_RETRY
 *                            (smu-tool-locked: try again later, never Continue). returning = 1 (code cpu-session-returning): the
 *                            service is putting the values back: call ctune_end / poll ctune_return_check, never set again
 *     CTUNE_NOT_SENT 2       open unchanged; nothing was sent (no session here, no service, test mode)
 *     CTUNE_STOPPED 3        open = 0; the service ended the session (safety stop). returned = the start values are back (confirmed
 *                            against last_return when the service was unsure); differs_* = what differed; unsaved / saved_why
 *     CTUNE_UNKNOWN 4        open unchanged (1): no readable answer, or the stop was not seen to end the session. End it
 *     CTUNE_LOST 5           open = 0; the service has no such session (watchdog, restart): returned says what last_return shows
 *   ctune_heartbeat
 *     CTUNE_HB_LIVE 0        open = 1, hb_fail = 0
 *     CTUNE_HB_OVER 10       open = 0: the service ended it (no-session: returned from last_return), or is putting the values back
 *                            (code cpu-session-returning, returning = 1: poll ctune_return_check), or nothing usable for 20 s
 *                            (code "lost"): the session is NOT confirmed back; ctune_end / ctune_return_check still address it
 *     CTUNE_HB_RETRY 11      open = 1: busy, a dropped connection or an unknown refusal: send the next heartbeat in 5 s
 *   ctune_end
 *     0                      open = 0, returned = 1 (check unsaved / saved_why)
 *     1                      not confirmed. open = 1: it can be ended again (busy, not sent, the service still holds it). open = 0:
 *                            returning = 1 means the service is still putting the values back (poll ctune_return_check)
 *   ctune_return_check
 *     CTUNE_CHECK_BACK 0     the service's status says the values are back (returned = 1)
 *     CTUNE_CHECK_NOT 1      not confirmed: returning = 1 (still working, poll again), or "unknown - check the CO values" (the service no
 *                            longer knows the session), or last_return not ok with nothing running (restart the PC)
 *     CTUNE_CHECK_HELD 2     the service still holds the session open: open = 1, end it again
 *     CTUNE_CHECK_UNREAD -1  status could not be read (msg)
 *
 * Blocking calls (a set may wait seconds for the service): never from the GTK main thread.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef CPU_TUNE_H
#define CPU_TUNE_H

#include "cpu_pstate.h"
#include "cpu_smu.h"
#include "cpu_topo.h"
#include "gpu_tune.h"

#include <limits.h>
#include <stddef.h>

#define CTUNE_NONE INT_MIN          /* a number the service did not give (a core with no value) */

/* what the user may be asked after a refusal (ctune_session.ask) */
enum { CTUNE_ASK_NONE = 0,
       CTUNE_ASK_SMU_TOOL,          /* another SMU program runs / started: Continue = call again with ignore_smu_tool = 1 */
       CTUNE_ASK_CURRENT,           /* the CPU still holds the last session's test values, or its record was damaged:
                                       Continue = ctune_begin_accept(..., accept_current = 1) keeps the current values as start */
       CTUNE_ASK_RETRY };         /* smu-tool-locked: another program holds the SMU lock; try again later (no Continue overrides it) */

/* return codes of ctune_begin / ctune_set (ctune_heartbeat and ctune_end are as in their comments) */
enum { CTUNE_OK = 0,
       CTUNE_REFUSED = 1,           /* the service said no (code / msg); look at s->ask */
       CTUNE_NOT_SENT = 2,          /* nothing was sent: no service, a test without a test socket, a sandbox (code / msg) */
       CTUNE_STOPPED = 3,           /* (set) a safety stop: the session ended and the service put the start values back, or says it
                                       could not (s->returned, s->msg, s->differs_*, s->unsaved) */
       CTUNE_UNKNOWN = 4,           /* (begin, set) sent, but no whole answer came: SRS cannot say what happened; or (set) a stop that the status
                                       shows the service still holds open (open = 1: end it). The service puts every core back by itself
                                       20 s after the last heartbeat; ctune_status last_return tells afterwards */
       CTUNE_LOST = 5 };            /* (set) the service has no such session (it ended it: read ctune_status last_return) */
/* ctune_heartbeat's own codes (they cannot be taken for the codes above) */
enum { CTUNE_HB_LIVE = 0, CTUNE_HB_OVER = 10, CTUNE_HB_RETRY = 11 };
/* ctune_return_check's */
enum { CTUNE_CHECK_UNREAD = -1, CTUNE_CHECK_BACK = 0, CTUNE_CHECK_NOT = 1, CTUNE_CHECK_HELD = 2 };

/* owner ruling 2026-12-07: core-0-at-0 = not confirmed back - the one sentence every front end uses */
#define CTU_CORE0_WORDS "Core 0 started at 0 (the BIOS default) and a read of 0 can't be told apart from no answer, so SRS can't confirm Core 0 is back. Check Core 0 in the BIOS, or reboot: a reboot always puts the BIOS values back."
/* chain D (Task 8): one set of every value SRS can change - start, now, profile and comparison alike */
typedef struct {
    int n, core[CT_MAX_CORES], co[CT_MAX_CORES];   /* CS_CO_NONE = not known / not set */
    int lim[CS_LIM_N];                             /* W, A, A, C; -1 = not known / not set */
    int boost;                                     /* -1, 0, 1 */
    char epp[CPW_EPP_MAX];                         /* "" = not known / not set */
    int max_mhz[CT_MAX_CORES];                     /* the kernel's MHz (100 MHz base); -1 = not known / not set */
} ctune_values;

typedef struct {
    int open; char token[33], pub[17];
    int floor, cap, n, core[CT_MAX_CORES], start[CT_MAX_CORES];
    char tools[96];                 /* SMU programs the user chose to carry on with */
    char code[48], msg[700];        /* the last refusal / safety stop in the service's words */
    int returned;                   /* after a safety stop or end: 1 = the service says the start values are back */
    /* ---- (Task 9) what the 1.7 / cpu-co-tune-v1 service adds ---- */
    int ask;                        /* CTUNE_ASK_*: the question the user may decide (code says why) */
    int not_reset_n, not_reset_core[CT_MAX_CORES], not_reset_co[CT_MAX_CORES];   /* cpu-co-not-reset: cores still at test values */
    int record_damaged;             /* the earlier session's record was damaged: begin needs accept_current */
    int unsaved; char saved_why[300];   /* the service's "saved": false: the start values are back (or not), but its state was not saved */
    int unconfirmed;                /* core 0's value could not be confirmed (an echo reads 0 too): shown, never "confirmed" */
    int differs_n, differs_core[CT_MAX_CORES], differs_want[CT_MAX_CORES], differs_got[CT_MAX_CORES];   /* a safety stop: what differed (got CTUNE_NONE = unreadable) */
    int returning;                  /* the service is putting the start values back (cpu-session-returning) */
    long long ok_ms;                /* CLOCK_MONOTONIC ms of the last answer that said the session lives (heartbeat limit) */
    int hb_fail;                    /* heartbeats in a row that got no usable answer */
    char reason[400];               /* a safety stop's own sentence, kept when a later ctune_return_check confirms the return */
    char carry_tools[96];           /* the SMU programs the user chose Continue for (kept until the next refusal that is not the not-reset question) */
    char ask_tools[96];             /* a CTUNE_ASK_SMU_TOOL refusal: the programs the question names (what a Continue answers); "" when not read */
    long long carry_ms;             /* CLOCK_MONOTONIC ms of that ANSWER (it expires 120 s later, never extended); 0 = none */
    /* ---- chain D (Task 8, RQ-D11): what the live CPU writes add. A's memset at a begin makes all of this 0, and 0 is a real value
       (boost off, CO 0): read v_start / v_cur only when dinit / boost_ok say they hold something ---- */
    int dinit;                      /* 1 = v_start / v_cur were set up (ctd_init) */
    ctune_values v_start, v_cur;    /* start = the begin answer's boost block (ctd_begin_take); cur = ONLY the items SRS set (others -1 / "" / CS_CO_NONE) */
    int boost_ok, lim_ok;           /* 1 = the session has a boost part / a limits part */
    char boost_why[240], lim_why[240];
    int epp_locked; char epp_why[120];
    char pstools[96];               /* kernel-power programs running when the user chose to carry on with them (the answer of that call only, never carried) */
    char applied[200];              /* ctune_boost_set: the items of the LAST request that were applied before it stopped (or all of them); "" = none.
                                       A refusal after a partial apply says so here and in msg: never a plain refusal */
    char boost_code[32];            /* begin answer's boost_code: "" (none) / cpu-boost-not-reset / boost-read-only / state-unwritable / unreadable */
    int boost_ask;                  /* 1 = boost_code is exactly cpu-boost-not-reset: end this session and begin again with accept_current if the user
                                       wants boost changes (s->ask stays 0: A's table says a successful begin leaves it 0). Never answered by the client */
    /* ---- chain D (Task 12): the begin answer's limits block (lim_ok / lim_why above) and what cpu_limits_set left. v_start.lim = the four start
       values (PPT W, TDC A, EDC A, Tctl C), v_cur.lim = only the limits SRS set (others -1) ---- */
    char lim_code[32];              /* "" = the session has a limits part; else why not: cpu-limits-not-reset / limits-read-only / limits-unreadable /
                                       state-unwritable (the service's words), old-service (the begin answer has no limits key), unreadable, unknown */
    int lim_ask;                    /* 1 = lim_code is exactly cpu-limits-not-reset: a question for the user (end, begin again with accept_current) */
    int lim_max[CS_LIM_N], lim_floor[CS_LIM_N];   /* the highest / lowest each may be set to (the begin answer's max / floor); -1 = not said */
    unsigned lim_ro;                /* bit i: limit i is read only in this session (the begin answer's read_only) */
    int tjmax;                      /* -1 = not read (no fused field on this CPU: Tctl may only be lowered from its start value) */
    char tjmax_source[16];          /* "none", "not-read-yet" or "" */
    int lim_cap;                    /* 0 = not checked yet; 1 = the service says cpu-limits-tune-v1; -1 = it does not (an older build: never sent) */
    int lim_touched;                /* 1 = a cpu_limits_set was sent in this session (the return may write all four: ctune_return_wait_ms) */
    int lim_applied_have, lim_applied[CS_LIM_N];  /* a refusal after part of a request: the four limits as read back ("applied") */
    int lim_differs_n, lim_differs_want[CS_LIM_N], lim_differs_got[CS_LIM_N];   /* a safety stop: what differed (got -1 = not read) */
    char lim_differs_what[CS_LIM_N][8];
} ctune_session;

typedef struct {
    int state;                      /* GSD_* of gpu_tune.h (absent, denied, old, running ...) */
    int agreement, floor; char floor_source[12];
    int write_ok; char write_why[300];
    int sess_open, sess_mine; char sess_id[17];
    int last_ok; char last_id[17], last_why[400];
    int prev; int prev_core, prev_co; char prev_phase[12], prev_time[32]; int prev_n, prev_core_l[CT_MAX_CORES], prev_start[CT_MAX_CORES];
    /* ---- (Task 9) ---- */
    char msg[400];                  /* state != GSD_RUNNING: why, in words */
    int proto_minor;                /* the service's protocol minor (GTN_NONE = not said) */
    int have_tune;                  /* the service says cpu-co-tune-v1 (1.7) */
    int sess_returning;             /* the open session is being returned (the service takes no more requests for it) */
    int last_have, last_unsaved; char last_saved_why[300]; int last_unconfirmed;
    int last_core0_unconf;          /* (round 2) status last_return core0_unconfirmed: Core 0 moved by the session, started at 0, the return read ambiguous */
      /* status cpu.last_return (saved:false, unconfirmed) */
    char prev_id[17];               /* the earlier boot's session */
    int prev_cur[CT_MAX_CORES];     /* ... and the values its cores had (index-aligned with prev_core_l) */
    char prev_raw[2048];            /* (Task 11) the earlier_boot object's own text, for chain D's earlier-boot words (co_run.h
                                       cor_earlier_hook); "" when there is none or it is longer than this (then prev_raw_cut = 1) */
    int prev_raw_cut;               /* the earlier_boot object did not fit prev_raw: its words are flagged as cut, never dropped silently */
    /* ---- chain D (Task 8, RQ-D11): filled by ctune_status_d, never by ctune_status ---- */
    int boost_write_ok, lim_write_ok; char boost_why[240], lim_why[240];
    int agreement_needed;           /* the agreement version this service needs (0 = not said) */
    ctune_values prev_set;          /* the earlier boot's boost tier (current values), from prev_raw */
    char prev_kinds[48];            /* the last return's kinds ("co,boost"), "" = none */
    int live_have; ctune_values live;   /* 1 = a session is open: live = the values that differ from its start (CO, boost, EPP, highest clocks); 0 = none
                                           and the last return is confirmed (or none); -1 = SRS could not read it; -2 = the last session's values are not
                                           confirmed back (live_why says why for -1 and -2) */
    char live_why[300];
    /* ---- chain D (Task 12): filled by ctune_status_d ---- */
    int have_lim;                   /* 1 = the service's capabilities name cpu-limits-tune-v1 (the minor stays 9: this word is the only sign) */
    int lim_max[CS_LIM_N], lim_floor[CS_LIM_N];   /* status cpu.limits max / floor; -1 = not said (Tctl's max null = only lower than its start value) */
    int lim_start[CS_LIM_N], lim_cur[CS_LIM_N];   /* the open session's limits; -1 = none */
    char tjmax_source[16];          /* "none", "not-read-yet" or "" (tjmax itself is never read: R-10) */
    int prev_lim_touched;           /* 1 = earlier_boot.limits says that session changed a limit (its values are in prev_set.lim) */
} ctune_svc;

/* the service's status and its "cpu" block. 0 = read (state GSD_RUNNING and the 1.7 CPU block understood); -1 = not (state and
   msg say why: GSD_ABSENT / DOWN / DENIED / BAD / OLD with "the SRS GPU service running is an older one that cannot change CO; it is
   replaced at its next start" / UNCHECKED in a test). Bounded wait. */
int  ctune_status(ctune_svc *s);
/* begin a session. co_floor: the user's own tighter floor (-50 .. -1; 0 = not sent, the service's own floor). 0 = open (s->open, token,
   start values); 1 = refused (code / msg / s->ask: for "old-service" the older-service sentence); 2 = not sent ("no-service" with
   "not set up or not running"); 4 = sent, no whole answer (the service gives an unseen session up after 20 s of silence) */
int  ctune_begin(ctune_session *s, const char *answered, int co_floor);
/* the same with the user's answer to a cpu-co-not-reset / record_damaged question (Continue: accept_current = 1) */
int  ctune_begin_accept(ctune_session *s, const char *answered, int co_floor, int accept_current);
/* answered: the SMU programs the user was SHOWN and chose Continue for (", " separated, exact names; NULL or "" = no answer). The begin sends
   ignore_smu_tool only while every program running now is one of them; after the begin, the service's smu_tools must be covered too. When
   a program is not (it started after the question), the session is ended at once (nothing is written by a begin) and the refusal is
   CTUNE_REFUSED with ask = CTUNE_ASK_SMU_TOOL, code "smu-tool-running" and ask_tools = every program now running, so the question is asked
   again, naming it. A name that starts with "unknown" is never covered. */
#define CT_TOOLS_MAX 96
/* 1 = every name of list is an exact whole name of answered (and none starts with "unknown") */
int  ctune_tools_covered(const char *list, const char *answered);
/* set Core `core` to `co`. 0 ok (rb = every core read back; unconfirmed in s); 1 refused (s->ask may be CTUNE_ASK_SMU_TOOL: call again
   with ignore_smu_tool = 1 after the user chose Continue); 2 not sent; 3 a safety stop (the session is over); 4 no whole answer (the
   session's state is unknown, or the service still holds the session after a stop (open = 1): end it); 5 the service has no such session
   (and 4 instead when its status still shows it open). rb may be NULL. */
int  ctune_set(ctune_session *s, int core, int co, int ignore_smu_tool, cs_read *rb);
/* the heartbeat (every 5 s): CTUNE_HB_LIVE / CTUNE_HB_OVER / CTUNE_HB_RETRY (see the table above). On OVER the session is not confirmed back:
   ctune_return_check / ctune_end still work on it. */
int  ctune_heartbeat(ctune_session *s);
/* end it: the start values back. 0 = the service says every core reads its start value again (check s->unsaved: its state may not have been
   saved); 1 = not confirmed (msg). After "returned": false it reads status last_return for the same id first, and only then says so. */
int  ctune_end(ctune_session *s);
/* (4.0 integrator, named exception: the wait is a parameter so chain D's limit sessions share this end) ctune_end with its answer wait in ms;
   ctune_end(s) is ctune_end_wait(s, A's own end wait) */
int  ctune_end_wait(ctune_session *s, int wait_ms);
/* read status once more for the session's id: CTUNE_CHECK_BACK (0) when last_return is that session's and says ok (s->returned = 1);
   CTUNE_CHECK_NOT (1) not yet / not confirmed (msg; returning = 1 = the service is still working, poll again); CTUNE_CHECK_HELD (2) the
   service still holds the session open: s->open = 1, end it again; CTUNE_CHECK_UNREAD (-1) status not read (msg). The CHECK values are
   this function's own: they are not the CTUNE_REFUSED / CTUNE_NOT_SENT of the calls above */
int  ctune_return_check(ctune_session *s);
/* Cancel: forget the user's Continue answer on SMU programs kept for the next begin */
void ctune_cancel(ctune_session *s);
/* 1 = path is the real service's socket (the same path, a link to it, or the same device and inode: a hard link, a bind mount); 0 = not.
   The test-mode guard of every request; exported so a test can drive it with a scratch file standing in for the real socket */
int  ctune_sock_is_real(const char *path, const char *real);

/* SMU tools: running = programs running now (cs_busy_program, "ZenTune, RyzenAdj"); boot = enabled boot-time appliers under ROOT/etc/
   systemd/system/NAME.wants (names containing zensmu, zentune, ryzenadj, ryzen-stabilizator; read-only), "a.service, b.service". Both "" when
   none. 1 = something found, 0 = none found. A boot-time applier means the "BIOS value" read now may really be that tool's value. */
int  ctune_tools(char *running, size_t rn, char *boot, size_t bn);
/* -1 = could not look (a sandbox, a test with no made-up root, a folder that cannot be opened, out of memory): boot says "unknown - could not
   check (why)": show it orange, never as "none found". 1 also when running programs were found but the boot units could not be read
   (boot then starts with "unknown"). */

/* the user's CPU agreement (SRSDEF.ini "CPU Tuning Agreement = V, DATE"; V = CPU_AGREEMENT_VERSION of cpu_agree.h; an older text counts as not
   accepted): get = the version (0 = none), date may be NULL; set = write it with today's date (0 ok, -1 not written); withdraw = remove it */
int  ctune_agreement_get(char *date, size_t n);
int  ctune_agreement_set(void);
int  ctune_agreement_withdraw(void);
/* paragraph i of the agreement (cpu_agree.h): its text, *head its bold lead-in; NULL after the last */
const char *ctune_agreement_par(int i, const char **head);

/* ====================== chain D (4.0 CPU writes, Task 8) - appended; the window and the CLI reach D's requests only through these ======================
 * Same rules as above: never from the GTK main thread (except ctune_quiet_left / ctune_write_*), fail closed, warn don't refuse. */
#define CTUNE_ASK_PSTATE_TOOL 4     /* another program changes the kernel's power settings (pstate-tool-running / -new): Continue = call again with
                                       ignore_pstate_tool = 1 FOR THAT CALL ONLY (never carried to the next) */
void ctune_values_clear(ctune_values *v);   /* everything "not known / not set" */
/* the service's status plus chain D's members (a second status request: boost block, agreement_needed, last_return.kinds, earlier_boot.boost, the live values).
   0 as ctune_status; on -1 the D members stay cleared */
int  ctune_status_d(ctune_svc *v);
/* the begin answer's boost block (the one call A's begin_once makes, RQ-D11): res = the answer's "result" object. Exported for the tests */
void ctd_begin_take(ctune_session *s, const char *res);
/* a ctune_set's read-back rb (COS_OK): the CO of every core SRS has set is kept for ctune_drift. Call it after a ctune_set that returned 0 */
void ctune_cur_co(ctune_session *s, int core, const cs_read *rb);
/* boost / EPP / one highest clock (or every core's) in one request: -1 / "" / -1 = leave; core -1 = all; max_mhz in the kernel's MHz.
   Returns as ctune_set: 0 ok (rb = what the kernel shows now, whole state), 1 refused (s->ask may be CTUNE_ASK_PSTATE_TOOL), 2 not sent,
   3 a safety stop (the session is over), 4 no whole answer, 5 the service has no such session. An older service: 1, code old-service */
int  ctune_boost_set(ctune_session *s, int boost, const char *epp, int max_mhz, int core, int ignore_pstate_tool, ctune_values *rb);
/* programs: pstate = kernel-power programs running or enabled at boot ("tuned (enabled at boot)"); cooler = CoolerControl running or enabled.
   1 = something found, 0 = none, -1 = could not look (the strings then say "unknown - could not check (why)": never read as none) */
int  ctune_programs(char *pstate, size_t pn, char *cooler, size_t cn);
/* what another program or a sleep changed since SRS set it (boost, EPP, highest clocks, CO of the cores SRS set): one line in b.
   Number of items changed; -1 = could not look (b says why). Reads only, never writes */
int  ctune_drift(const ctune_session *s, char *b, size_t n);
/* the machine-check quiet gate (it gates D's writes and D's manual CO only, never A's search nor a return). Open it when the window or the command
   STARTS, before any begin: it watches the kernel log from now on and reads the kept log once for the time of the last machine-check line. 0 = open,
   -1 = not open (ctune_quiet_why says why) */
int  ctune_quiet_open(void);
/* seconds left of a 15 s wait after the last machine-check line (>= 1), 0 = quiet, -1 = UNKNOWN (the log cannot be watched, or the watch is not open:
   ctune_quiet_why says "unknown: ..."; it is never counted as quiet - the caller warns and the user decides) */
int  ctune_quiet_left(void);
const char *ctune_quiet_why(void);   /* valid until the next call in the same thread */
void ctune_quiet_close(void);
double ctune_real_mhz(int kernel_mhz);      /* kernel_mhz * cpu_clock_ratio() (R-8) */
/* "live CPU settings in effect: core 3 CO -28, boost off" from the service's status; "" ONLY when SRS could read it and nothing is live (or no service
   is set up). When it cannot tell (the service down or not answering, an unreadable block, a last return not confirmed back) it says so:
   "CPU settings: unknown (...)". Valid until the next call in the same thread */
const char *ctune_live_note(void);
/* the live-session lock (cpu-write.lock): take it just before ctune_begin, keep it until the session ended. 0 = held now; -1 = held elsewhere
   ("another SRS window or command holds a live CPU session") */
int  ctune_write_lock(char *why, size_t n);
void ctune_write_unlock(void);
/* the load gate for live writes, in A's order (lock first, then these): blocked 1 = refused (names the other load); ask 1 = another process holds
   bench.lock: the window asks, the CLI wants YES or --yes. Never used for End / Back to BIOS values / returns */
int  ctune_write_blocked(char *why, size_t n);
int  ctune_write_ask(char *why, size_t n);

/* chain D (Task 10), read only: every CO, boost, EPP and highest clock as the PC shows it now (v; ps, may be NULL, gets the whole power state, the caller's
   storage). 0 = all read; 1 = part (why says which, what was not read stays "not known"); -1 = nothing (a sandbox, a test with no made-up root) */
int  ctune_read_now(ctune_values *v, cpw_ps_state *ps, char *why, size_t n);
/* the CPU's model name, ryzen_smu codename and core count, for a profile's "made on" line. 0 = all three known; -1 = not (a profile saved then does not fit any CPU) */
int  ctune_cpu_id(char *model, size_t mn, int *codename, int *ncores);

/* chain D (Task 10 fix round 2): the programs the user already answered for. covered = 1 when every ", "-separated running name equals an answered name exactly;
   a name starting with "unknown" is never covered and never remembered. add appends names (", "-separated) to the answered list (capacity n) */
int  ctune_names_covered(const char *running, const char *answered);
void ctune_names_add(char *answered, size_t n, const char *names);

/* ====================== chain D (Task 12): the PBO limits (PPT W, TDC A, EDC A, Tctl C) ======================
 * The client never reads a fused Tjmax (there is no such PM field on this CPU, R-10): Tctl may only be LOWERED from its start value. */
/* the limits of one request (lim[i] < 0 = leave it) in ONE cpu_limits_set (the service writes them in the order PPT, TDC, EDC, Tctl, each read back on
   all four). 0 ok (rb->lim = the four as read back); 1 refused (s->ask may be CTUNE_ASK_SMU_TOOL: a limit change beside another SMU program, asked
   again before EVERY change - call again with ignore_smu_tool = 1 only after the user chose to carry on for this one; CTUNE_ASK_RETRY for
   smu-tool-locked). A refusal after part of the request was written: lim_applied_have = 1, lim_applied = the four as read back, applied names
   them, msg says "Nothing more was sent". Nothing is ever sent when the session has no limits part (code = lim_code, msg "limits are not available in
   this session: ...") or the service lacks cpu-limits-tune-v1 (code old-service, "update SRS and restart its GPU service"). 2 not sent; 3 a safety
   stop (the session is over; returned; lim_differs_*); 4 no whole answer; 5 the service has no such session. The wait scales: ctune_set_wait_ms */
int  ctune_limits_set(ctune_session *s, const int lim[CS_LIM_N], int ignore_smu_tool, ctune_values *rb);
/* the four limits as this user reads the PM table now (chain C's cpm_sample_read: pm_table as the user, else through the service's cpu_pm_read; at
   most one real read a second). fresh = 1: only a table read after this call began counts (the limiter's copy of an older table is waited out, about
   1 s at most twice), so a read right after a set or a return never shows the old value. lim[i] -1 = not read. 0 = all four read, 1 = part, -1 = none
   (why says why). Reads only */
int  ctune_read_limits(int lim[CS_LIM_N], int fresh, char *why, size_t n);
/* the client's waits, from the service's own constants (cpw_limits.h, burnerd_cpu.h): set_wait = the wait for one cpu_limits_set of nlim limits,
   including the return the service runs inside a safety-stop answer (1 limit 119 s, 4 limits 164 s); return_wait = the wait for the end of this session (A's end wait, plus the limits' return when a limit was sent in it) */
int  ctune_set_wait_ms(int nlim);
int  ctune_return_wait_ms(const ctune_session *s);
/* the end of a session with D's waits: ctune_end_wait(s, ctune_return_wait_ms(s)) */
/* "PPT", "TDC", "EDC", "Tctl"; "W", "A", "A", "C"; the protocol keys "ppt", "tdc", "edc", "tctl" ("" for anything else) */
const char *ctune_lim_name(int i);
const char *ctune_lim_unit(int i);
const char *ctune_lim_key(int i);
/* the protocol's range of limit i (PPT 1..5000 W, TDC / EDC 1..2000 A, Tctl 30..115 C; the service's own bounds are narrower). 0, or -1 for no such limit */
int  ctune_lim_range(int i, int *lo, int *hi);
/* "PPT 120 W, TDC 80 A" of the items >= 0 (all four, "not read" for -1, when all = 1) */
void ctune_lim_text(char *b, size_t n, const int lim[CS_LIM_N], int all);
/* (release ruling 2026-12-10, owner-approved) the PPT / TDC / EDC items of lim (>= 0) that go ABOVE the session's start value (start[i]; a start of -1,
   not known, counts as above: the careful side). b = "PPT from 88 W (its start value) to 120 W, TDC from 75 A (its start value) to 80 A":
   the text of those items, for the warning the window and the command show before such a request. Tctl never counts (the service sets it only lower).
   Returns how many there are (0 = nothing raised above its start value: no warning) */
int  ctune_lim_raised(char *b, size_t n, const int lim[CS_LIM_N], const int start[CS_LIM_N]);
/* the four limits as ctune_read_limits reads them, NOT rounded (the PM table's floats; -1 = not read) */
int  ctune_read_limits_f(double v[CS_LIM_N], int fresh, char *why, size_t n);
/* (fix round 1, I-5) a copy of the service's whole last cpu_limits_set answer (malloc'd: free it), NULL = none yet */
char *ctune_lim_answer_dup(void);
/* (fix round 1, I-3) begin with the user's answers: accept_current (the CO and boost records) and accept_limits (the limits record, "accept_current_limits":
   the service never takes the limits from accept_current). Otherwise as ctune_begin_accept */
int  ctune_begin_accept_lim(ctune_session *s, const char *answered, int co_floor, int accept_current, int accept_limits);
/* (final review M-3) the same plus accept_boost ("accept_current_boost": the boost record's own answer; the only answer that clears a damaged one) */
int  ctune_begin_accept_all(ctune_session *s, const char *answered, int co_floor, int accept_current, int accept_limits, int accept_boost);
/* A's begin request's one call line for chain D: appends D's begin fields to b (bytes written) */
int  ctd_begin_extra(char *b, size_t n);

/* ====================== chain D (Task 13): an earlier boot's record in words (status cpu.earlier_boot, as ctune_svc.prev_raw keeps it) ======================
   items: "core 3 CO -28, PPT 120 W, boost off" - every value SRS had set that differs from its start value (with_co = 0: only chain D's kinds, the words
   A's earlier-boot sentence adds through cor_earlier_hook). Number of items. sentence: the crash banner's one sentence (the service's journal line says the same) */
int  ctune_earlier_items(const char *earlier_json, int with_co, char *b, size_t n);
void ctune_crash_sentence(const char *earlier_json, char *b, size_t n);

#endif
