/* run_record.h - the run-record helpers shared by the long CPU tests (the Core Cycler, the CO search, Memory Test):
 * the state folder, a synced whole-file write, this boot's identity and the flock run locks. Split out of cycler.c
 * unchanged (4.0): every helper behaves exactly as the Core Cycler's did in 3.2.
 *
 * The pattern each run follows: take its run lock (rr_lock_take) for as long as it goes (the lock = "its owner is
 * alive", whatever happens to pid numbers); write its record (rr_write_synced) with this boot's identity (rr_boot_ident)
 * before each step; at the next start, a record still saying "running" is told apart with rr_lock_share (a live run
 * holds the lock) and rr_boot_kind (a crash of the PC = another boot).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_RUN_RECORD_H
#define SRS_RUN_RECORD_H

#include <stddef.h>

/* rr_boot_kind: the record's boot against this one */
enum { RR_SAME, RR_OTHER, RR_UNSURE };

/* $XDG_STATE_HOME/srs/NAME (when XDG_STATE_HOME is an absolute path) or ~/.local/state/srs/NAME, in b (n bytes; 600 is
   enough for any path SRS makes). mk = 1 makes the srs folder (and its parents) first, 0700. Returns b */
const char *rr_state_path(char *b, size_t n, const char *name, int mk);

/* a whole file to PATH.new, synced, renamed over PATH, the folder synced: a reader never sees half a file, and the
   record is on the disk when this returns. 0 = done; -1 = not written (errno; PATH.new removed); -2 = in place, but the
   folder could not be synced (errno) */
int rr_write_synced(const char *path, const char *body);

/* this boot's identity, two kinds kept apart: uuid = /proc/sys/kernel/random/boot_id (exact), bt = the boot time from
   /proc/stat (only a hint: it moves when the clock is stepped); "" = not readable.
   Test hook (SRS_TESTING=1): SRS_TEST_CYCLER_BOOT=none (neither readable) or btime (boot_id not readable) */
void rr_boot_ident(char *uuid, size_t un, char *bt, size_t bn);

/* a record's boot (ruuid, rbt as rr_boot_ident wrote them) against this one, like kinds only. Both boot_ids known:
   equal = RR_SAME, different = RR_OTHER (the PC restarted). Otherwise both boot times known: equal = RR_SAME,
   different = RR_UNSURE (the clock may have been stepped). No kind in common: RR_UNSURE */
int rr_boot_kind(const char *ruuid, const char *rbt);

/* the run lock NAME in the state folder (made if missing): an fd holding flock(LOCK_EX), or -1 (errno EWOULDBLOCK:
   another open file description holds it, in this process or another). A short shared probe (rr_lock_share) is not a
   run: it is tried a few times (about 0.1 s). Close the fd to let go */
int rr_lock_take(const char *name);

/* a shared hold on the run lock NAME, for reading a record while no run can start: fd >= 0 = held (flock(LOCK_UN) and
   close it when done); -1 and *busy = 1 = a run holds it (another process, or this one through its own descriptor);
   -1 and *busy = 0 = no lock file (no run ever took it) */
int rr_lock_share(const char *name, int *busy);

/* is the run lock NAME held? 1 = another open file description holds it (a run of another process, or of this one: the
   probe opens the file anew), 0 = not held, or no lock file (no run ever took it). A short LOCK_SH probe as
   rr_lock_share, let go at once; it makes no file or folder. A reader's shared hold (rr_lock_share) is not a run: 0.
   An unreadable lock file reads as not held (0) */
int rr_lock_busy(const char *name);

#endif
