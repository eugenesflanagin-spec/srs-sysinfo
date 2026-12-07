/* burnerd_session.h - srs-burnerd's tuning session, automatic return and "how it was" (SRS 3.0 phase 5, design 2.9
 * rows "tuning session", "quiet wait", "restore the starting values"; 4.2 "Go back to how it was"; 4.6 "after a crash").
 *
 * Two records, both kept by the service (in memory and, with the boot's id, in its state folder /var/lib/srs-burnerd,
 * root's only), so a restart of the service loses neither:
 *
 *  1. "How it was" (one per card and boot): the card's values right before SRS's FIRST change since the PC started,
 *     noted by the service right before a change that passed every check, and taken back when nothing of that change
 *     reached the card. "Go back to how it was" (window, burner restore start) reads it (gpu_capabilities
 *     "start_values") and sends it as an ordinary change, through every check. A new boot, or another card at the same
 *     address, makes it stale. (The frozen agreement text, version 1, promises exactly this; phase 4 kept it in a
 *     file of the user's.)
 *
 *  2. The tuning session (one at a time): a client that changes a card for a while (SRS's window from its first Apply;
 *     the search of a later phase) begins one. The service notes the card's values at that moment (the session's
 *     START values) and gives the client a name for the session; the client sends a heartbeat every 5 s (a change
 *     that names the session counts as one). While the session is open, only requests that name it may change that
 *     card. Ends:
 *       - the client ends it, keeping the card as it is ("keep") or asking for the start values ("start");
 *       - the client stops answering (killed, crashed, hung): after 20 s without a heartbeat the session is given up,
 *         and after the QUIET WAIT - 15 s after that, 15 s after the service started, and 15 s after the last reset the
 *         kernel reported for the card - the service reads the card and, where it differs from the start values,
 *         writes them back. ONE attempt, as an ordinary change through every check of the planner: the driver's
 *         ranges, the floor, no overvolt, the clock ceiling, the card's power maximum, every other value the commit
 *         sends along (foreign-value), a sleeping card is not woken, and the LACT gate: "test anyway" only when the
 *         session itself was begun with it (LACT ran then, and root allows it; design 7.v item 2). Only the two typed
 *         confirmations are implied: these are values the card had at the start (design 7.z item 5). A refusal for a
 *         reason that passes - with nothing planned or written: busy, a GPU reset a moment ago, the card asleep, LACT
 *         running, another GPU tool, the agreement or the limits file not usable, the state folder not writable - is
 *         NOT that attempt: the session waits for the next quiet wait and tries again, for at most BS_GIVE_UP_MS
 *         (1 h; then FAILED, said loudly). The attempt is spent only when the writes begin (bd_write calls back:
 *         "returning = 1" is written to disk first, and if that cannot be written nothing is written to the card).
 *         If it cannot - or if the card is gone or another card - it says so loudly (an error line in the service's
 *         log, "last_return" in status, the window and burner status) and leaves the card alone.
 *
 * The start values are what the driver's table showed when the session began (amdgpu's pp_od_clk_voltage shows its
 * STAGED table; design 7.v item 12a). tuning_session_begin first checks that the automatic return of exactly those
 * values could pass the planner (a dry run of each value): if not (outside the limits in force, a value in the table
 * that a commit would carry, LACT without "test anyway"), no session is begun - unless the request says the user typed
 * that this session has NO automatic return ("accept_no_return"); gpu_capabilities shows the same check per card
 * ("auto_return"), so the window can say so before any change.
 *
 * A session record is dropped at the service's start (no return, an error line) when its last heartbeat is more than
 * BS_STALE_MS (10 min, CLOCK_BOOTTIME: the time the service was stopped counts) old: a service stopped with a session
 * open does not put values back hours later.
 *
 * Test build only: SRS_BURNERD_TEST_HEARTBEAT_MS, SRS_BURNERD_TEST_QUIET_MS, SRS_BURNERD_TEST_STALE_MS and
 * SRS_BURNERD_TEST_GIVE_UP_MS shorten the waits, and the state folder is the test's own (SRS_BURNERD_STATE).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_SESSION_H
#define BURNERD_SESSION_H

#include "burnerd_api.h"
#include "burner_card.h"

#include <stddef.h>

#define BS_HEARTBEAT_EVERY_MS 5000      /* the client sends one this often */
#define BS_HEARTBEAT_TIMEOUT_MS 20000   /* none for this long = the client is gone */
#define BS_GIVE_UP_MS (60 * 60 * 1000LL)   /* a return refused for passing reasons is tried again this long, then FAILED */
#define BS_STALE_MS (10 * 60 * 1000LL)     /* a session record whose last heartbeat is older is dropped at the start */
#define BS_HB_SAVE_MS 60000             /* the last heartbeat's time goes to disk at most this often */
#define BS_PUB_LEN 16                   /* a session's public id: 16 hex digits (3.0 triple check; never the secret token) */

typedef struct {
    const char *root;               /* in front of /proc (the boot's id) and /sys ("" = the real system) */
    const char *state_dir;          /* the service's state folder; NULL or "" = nothing is kept on disk */
    long owner_uid;                 /* who must own that folder and its files (root; the test build: the test's user) */
    int heartbeat_ms, quiet_ms;     /* 0 = the defaults */
    long long stale_ms, giveup_ms;  /* 0 = the defaults */
    int test_build;
    int test_return_pause_ms;       /* the test build only (SRS_BURNERD_TEST_RETURN_PAUSE_MS): the automatic return waits this
                                       long after it noted "returning = 1" and before its first write (3.0 triple check: a GPU
                                       reset in that moment is tried there); 0 = none */
    void (*gates)(bd_gates *g);     /* the service's gates (agreement, limits), for the automatic return */
} bs_conf;

/* once, before anything else (the fuzz target and the unit tests call it with no state folder) */
void bs_configure(const bs_conf *c);
/* at the service's start: a session record of this boot goes on (its client has the heartbeat time to answer); one of
   an earlier boot is dropped. Logs what it did */
void bs_load(void);
/* the thread that gives up a silent session and makes the return; 0 = running */
int  bs_start_thread(void);
void bs_stop_thread(void);
/* tests only: forget the session, the last return and every "how it was" in memory (nothing on disk is touched) */
void bs_forget_all(void);

/* tuning_session_begin / _heartbeat / _end */
void bs_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o);
/* status: ,"session":{..}|null,"last_return":{..}|null (uid: who asks) */
void bs_status_json(bd_buf *o, unsigned uid);
/* gpu_capabilities, per card: ,"start_values":{..}|null,"session":"none"|"yours"|"other"|"returning" */
void bs_card_json(bd_buf *o, const bc_card *g, unsigned uid);

/* bd_write, under the write lock, before anything is planned: may this request change its card now? (the session:
   only a request that names it - or the service's own return, ctx->internal - may change the session's card; a
   request naming a session that is not open, or is being given up, is refused). A request naming the open session
   counts as its heartbeat. 0 = yes; -1 = refused (*code, msg) */
int  bs_write_gate(const bd_ctx *ctx, const bd_request *rq, const char **code, char *msg, size_t n);
/* a change that named the open session has ended: a heartbeat of that session (3.0 triple check) */
void bs_write_seen(const bd_ctx *ctx, const bd_request *rq);
/* bd_write, right before the first write of a change: note "how it was" for this card unless it is known for this
   boot. 1 = noted now (bs_forget_start takes it back if nothing reached the card), 0 = known already */
int  bs_note_start(const bc_card *before);
void bs_forget_start(const bc_card *card);
/* (3.0 phase 11 triple check) an NVIDIA card's "how it was" values, if known for this boot. 1 = known */
int  bs_nv_start(const bc_card *g, int *core, int *mem, int *power, int *lmin, int *lmax);

/* the state folder, for the start-up profile's records (burnerd_boot.c): this boot's id ("" = not known), whether the
   folder can be used (and the boot's id is known), the root in front of /proc /sys /run /etc, who owns the folder;
   a record NAME in it: put (whole, synced, 0600; -1 = not written), get (1 = read into buf, 0 = none, -1 = there but
   not to be trusted: why), drop */
const char *bs_boot_id(void);
int  bs_state_disk(void);
const char *bs_state_root(void);
long bs_state_owner(void);
int  bs_state_put(const char *name, const char *body);
int  bs_state_get(const char *name, char *buf, size_t n, char *why, size_t wn);
void bs_state_drop(const char *name);
/* (4.0 Task 8) a record renamed in the state folder (rename(2): whole, at once; replaces a record called to; the folder synced):
   0 = done, -1 = not (nothing kept on disk, or an error: errno). And a record's last change (lstat's st_mtime, seconds since
   1970; a rename keeps it): 0 = *sec set, -1 = no such record */
int  bs_state_rename(const char *from, const char *to);
int  bs_state_mtime(const char *name, long long *sec);
/* (4.0, Task 7) bytes random bytes (getrandom; at most BD_TOKEN_LEN / 2) as 2 * bytes lower-case hex digits and a 0 in t:
   the token of a session (BD_TOKEN_LEN / 2 bytes) and its public id (BS_PUB_LEN / 2). *ok = 0 when no random numbers came.
   The GPU session and the CPU CO session (burnerd_cpu.c) both use it */
void bs_new_hex(char *t, size_t bytes, int *ok);

#endif
