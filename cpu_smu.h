/* cpu_smu.h - the CPU's SMU: which AMD Ryzen family the ryzen_smu driver found (its codename number), each core's Curve
 * Optimizer (CO) value in effect (the BIOS's, unless a boot-time SMU tool such as ZenSMU, ZenTune or ryzenadj changed it)
 * (SRS 3.2, design section 13) and, from 4.0 (chain A Task 5), ONE write: one core's CO.
 *
 * The messages this file sends (cpu_smu_msgs.c, the one table A's CO path uses): RSMU 0xD5 GetDldoPsmMargin (read one
 * core's CO) and RSMU 0x06 SetDldoPsmMargin (set one core's CO), only for Zen 4 Raphael (cs_family.verified /
 * .write_ok). Both go through cs_smu_send, the ONE place that writes the driver's smu_args and rsmu_cmd: it refuses a
 * message on the shared never-list (checked first: RSMU 0x07, the all-core CO set, is one; every MP1 and HSMP message is
 * another - mp1_smu_cmd and hsmp_smu_cmd are never opened), a message not in the table it was given, an argument that
 * fails that row's own check, and a short write. The all-core set messages (RSMU 0x07, MP1 0x36) are never compiled in
 * as a message SRS can send: they appear only on the never-list.
 * THE STATUS OF A SET PROVES NOTHING: ryzen_smu answers OK for a command the SMU refused or did not answer in time,
 * so srs-burnerd reads every core back (cs_smu_read, then cs_vec_diff) after every set.
 *
 * Writes: only Zen 4 Raphael (desktop: a "HX" model name is Dragon Range, read only, Q8 interim), one CCD, core ids
 * 0 .. 7, all 8 cores of the CCD present (ruling V1: only then is a core's slot in the mask proven to be its core_id);
 * cs_write_gate says so and cs_smu_set checks the same again by itself. Only srs-burnerd calls cs_smu_set (never the
 * window or the command line). Checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one CCD) for the read (-25 while -25 was
 * applied and -10 after the BIOS was set to -10); the set is from public sources and was checked on the same CPU by the
 * owner's hands-on tests (one core one step toward 0 and back on 2026-12-08, then the 4.0 CPU-write checks: several cores
 * set by hand, each read back and returned).
 *
 * Message IDs (facts, credited in CREDITS.md and the guide; no code copied; the set message's sources are in
 * cpu_smu_msgs.c): RSMU 0xD5 for Zen 4 Raphael / Dragon Range
 * and Zen 5 Granite Ridge, 0x7C Zen 3 Vermeer, 0xC3 Zen 3 Cezanne, 0xE1 Zen 4 Phoenix / Hawk Point - from ZenSMU
 * (brauliobo/zensmu, MIT; crates/zensmu-core/src/hw/profiles/mod.rs) and ZenStates-Core (irusanov/ZenStates-Core,
 * GPL-3.0; the Hardware/Smu/Settings folder); the argument (the core's mask, (ccd << 28) | (core_in_ccd << 20), or the core's
 * number on an APU) and the answer (the low 16 bits of the first argument, a signed number) from the same two. How
 * ryzen_smu's files work (smu_args = six 32-bit little-endian words, rsmu_cmd = the message ID, read back = the status,
 * 1 = OK) from its README and drv.c / smu.c (leogx9r/ryzen_smu, amkillam/ryzen_smu; the driver is not shipped).
 *
 * Who calls what:
 *   - srs-burnerd (root) answers "cpu_co_read" with cs_smu_read(its root) and cs_json; the client cannot name a message;
 *     4.0: its CPU CO session sends cs_smu_set and reads every core back (the client sends only "Core N" and a value);
 *   - the window and the command line ask srs-burnerd through gpu_tune.c (gtune_cpu_co), which first runs cs_precheck
 *     (no root needed: the driver's folder and its codename file are readable by everybody), and turn the answer back
 *     into a cs_read with cs_from_json; when SRS itself runs as root it calls cs_smu_read directly.
 *
 * The driver has ONE argument buffer (smu_args) for all programs and no lock between them (ZenTune's daemon, ZenSMU,
 * ryzen_monitor ... may send their own commands at the same time), and it answers "OK" for a command the SMU refused
 * when the refusal comes at once (smu.c step 6), leaving the arguments as they were. So a reading is accepted only when:
 * every command's status is OK, no core with a non-zero argument got its own argument back (an echo = not answered),
 * every value is within -50 .. 50, and two passes over all cores in a row give the same values; up to 3 tries, else
 * "could not be read reliably" (naming the other SMU program when one is seen running) - or, when every try was refused
 * with an echo by every core (the SMU does not know the message), "the SMU did not answer this read message (0xD5)"
 * (COS_FAILED). One reading at a time in a process (a lock). The raw answer words of the last pass are kept (nraw / raw)
 * shown in the tooltip and with SRS_DEBUG_CO=1; a word whose upper 16 bits are not the sign extension of bit 15 is not
 * believed (treated like an echo).
 *
 * Tests (SRS_TESTING=1): the root is a made-up tree (tests/fake_sysfs.c makes its ryzen_smu files behave like the
 * driver); with SRS_TESTING=1 and no made-up root nothing is read or sent at all - never the real /sys/kernel/ryzen_smu_drv.
 * cs_smu_send itself refuses, in test mode: "" and any root that resolves to "/", a made-up root whose driver folder
 * resolves outside it (a symlinked or bind-mounted component), and any driver file that is on sysfs (fstatfs on the open
 * file); outside test mode the real driver's files (root "") must be on sysfs. Every SMU command goes through it.
 *
 * Writes need srs-burnerd's switch (cs_smu_writes_enable, called only in srs-burnerd's main; make test-co-search fails if
 * any other program source calls it): the window and the command line link this file for the read but can never send a
 * write row, not even as root.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_SMU_H
#define SRS_CPU_SMU_H

#include <stddef.h>
#include "cpu_smu_msgs.h"
#include "cpu_topo.h"

#define CS_CO_NONE (-1000)          /* "no CO value" (0 and -1 are real CO values) */
#define CS_CO_MIN (-50)             /* the widest CO range (Zen 4 / Zen 5): a value outside is not believed */
#define CS_CO_MAX 50
#define CS_TRIES 3

enum {
    COS_UNREAD,                      /* not read yet (being read) */
    COS_OK,                          /* co[] holds every core's CO */
    COS_NO_DRIVER,                   /* "CO: needs the ryzen_smu driver" */
    COS_NO_SERVICE,                  /* "CO: needs the SRS GPU service (Setup on the SRS Burner page)" */
    COS_NOT_YET,                     /* "CO: not read on this CPU yet": a family whose reading is not verified, or unknown */
    COS_UNRELIABLE,                  /* "CO: could not be read reliably (another SMU program is busy: NAME)" */
    COS_FAILED,                      /* could not be read: why says why (a file error, no answer in time ...) */
    COS_NOT_ASKED                    /* nothing real was asked: a test without a made-up tree, a sandbox (why says which) */
};

enum { CS_ARG_CCD_CORE, CS_ARG_INDEX };   /* the message's argument: the core's mask, or its number (APUs) */

typedef struct {
    int codename;                   /* ryzen_smu's codename number (its README / smu.h enum) */
    const char *name;               /* "Raphael" */
    const char *zen;                /* "Zen 4" */
    unsigned msg;                   /* the RSMU message that reads one core's CO; 0 = none known */
    int arg;                        /* CS_ARG_* */
    int verified;                   /* 1 = the one family SRS reads (Raphael: checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one
                                       CCD), 2026-12-05: -25 while -25 was applied, -10 after the BIOS
                                       was set to -10); 0 = known, but no message is sent */
    unsigned set_msg;               /* 4.0: the RSMU message that sets one core's CO (CS_MSG_SET_CO); 0 = none */
    int write_ok;                   /* 4.0: 1 = writes allowed (Raphael only); 0 = read only */
} cs_family;

typedef struct cs_read_s {
    int state;                      /* COS_* */
    int codename;                   /* ryzen_smu's codename number, -1 = not known */
    char family[24];                /* "Raphael" ("" = not known) */
    int layout_ok;                  /* 1 = one CCD and core ids without gaps (the tested layout); 0 = read, but the core
                                       numbering is not verified (more than one CCD, disabled cores) */
    int n;                          /* cores read (COS_OK) */
    int core[CT_MAX_CORES];         /* "Core N" (ct_core.index) */
    int co[CT_MAX_CORES];           /* its CO */
    int tries;                      /* passes pairs used, 1 .. CS_TRIES (0 = none) */
    char busy[64];                  /* another SMU program seen running ("ZenTune"), "" = none seen */
    int nraw;                       /* the raw answers of the last pass sent (shown for checks): */
    int raw_core[CT_MAX_CORES];     /*   "Core N" */
    unsigned raw[CT_MAX_CORES];     /*   the answer's first 32-bit word as the SMU gave it (0xFFFFFFE7 = -25) */
    char why[240];                  /* the details, a plain sentence ("" = nothing to add) */
} cs_read;

/* the family of a ryzen_smu codename number; NULL = not one SRS knows */
const cs_family *cs_family_of(int codename);
/* the name of any ryzen_smu codename number ("Raphael"; NULL = not known) */
const char *cs_codename_name(int codename);
/* the argument of the read message for one core */
unsigned cs_core_arg(const cs_family *f, int ccd, int core_in_ccd, int index);
/* is the answer's first word a sign-extended 16-bit value (upper half 0xFFFF when bit 15 is set, else 0x0000)? The real
   SMU answers so (0xFFFFFFE7 = -25, 0xFFFFFFF6 = -10 on a Ryzen 7 7800X3D) */
int cs_sign_extended(unsigned raw);
/* the answer's first word -> a CO value: 0 = believable (sign-extended and CS_CO_MIN .. CS_CO_MAX), -1 = not */
int cs_decode(unsigned raw, int *co);
/* the CCD and core-in-CCD of each core (c[0..n-1] as ct_cores gives them, sorted): the CCDs numbered by their L3 cache in
   order; a core's position in its CCD is its core_id % 8 (not its place in the list, so an offline core does not shift the
   others). Returns 1 when the layout is the tested one (one package, one CCD, every L3 known, core ids 0 .. n-1), 0
   otherwise, -1 when two cores of one CCD would get the same position (the CO cannot be read then) */
int cs_layout(const ct_core *c, int n, int *ccd, int *core_in_ccd);

/* the driver's folder and its codename (no root needed, sends nothing). Returns 1 when a reading is worth asking for
   (driver there, the family's reading verified); else 0 with out->state = COS_NO_DRIVER / COS_NOT_YET / COS_FAILED / COS_NOT_ASKED.
   root: in front of /sys ("" = the real system; with SRS_TESTING=1 "" is refused: COS_NOT_ASKED) */
int cs_precheck(const char *root, cs_read *out);
/* the reading itself (needs root: it writes the driver's command files). 0 = out->state is COS_OK. It takes smu_mu
   (cs_smu_lock) for the whole reading */
int cs_smu_read(const char *root, cs_read *out);
/* smu_mu, the one SMU lock of this process (4.0, contract section 2): every SMU, SMN or PM-table access in srs-burnerd
   (the driver's smu_args, rsmu_cmd, smn and pm_table files) goes through it, so two commands never mix their arguments
   and answers. A plain (not recursive) mutex: never call cs_smu_read, or anything else that takes it, while holding it.
   smu_mu is a leaf lock: take any other lock (session, state) before it, never while holding it, and never wait on a
   socket or a sleep longer than one SMU command while holding it */
void cs_smu_lock(void);
void cs_smu_unlock(void);
/* another SMU program running (root's /proc), named for the message: "" = none seen. RyzenAdj is one: it drives the
   mailbox itself over the driver's smn file, past the driver's own lock, so no lock SRS takes can keep it out */
void cs_busy_program(const char *root, char *b, size_t n);

/* ------------------------------------------------------------------ 4.0 (chain A Task 5): the one per-core CO set */
/* what a send or a set did (fix round 1, I-2). THE RULE: after any result other than CS_NOT_SENT, read every core back */
#define CS_NOT_SENT (-1)            /* refused or failed before rsmu_cmd was written: the SMU got nothing from SRS */
#define CS_SENT_UNKNOWN (-2)        /* the message was written to rsmu_cmd (or may have been), and then a file error or a
                                       status other than OK: the outcome is unknown - read back */
/* srs-burnerd's write switch: off until srs-burnerd's main turns it on (once, before it serves); cs_smu_send refuses every
   write row while it is off ("SMU writes go only through srs-burnerd"). Only srs_burnerd.c may call cs_smu_writes_enable
   (make test-co-search greps the sources; the unit test calls it too) */
void cs_smu_writes_enable(void);
int cs_smu_writes_enabled(void);
void cs_smu_writes_disable(void);   /* switch off again (always safe: only refuses more; the unit test uses it) */
/* is the open file fd on the right file system? real = 1: it must be on sysfs (the real driver); real = 0: it must NOT
   be (test mode: a file on sysfs is a real kernel file). 1 = yes; 0 = no (why). Exported for the unit test */
int cs_fd_fs_ok(int fd, int real, char *why, size_t n);
/* (fix round 3) a write's built-in gate (cs_ops.gate) - CS_G_CO = the CO write gate; an unknown gate says no. 1 = this CPU
   may receive the message with this argument; 0 = no (why). cs_smu_send runs it for every write; exported for the unit
   test. Chain D adds its case here.
   (fix round 4) it is given arg0. CS_G_CO: the core arg0 names (CCD in bits 31:28, slot in 22:20) must be one of this
   CPU's cores, on a CCD that is there with all 8 cores - the layout the gate has just checked (one CCD, core ids 0 to 7,
   its L3 cache id 0, the CPU's name giving the same core count: a part with a disabled CCD is refused) */
int cs_builtin_gate(int gate, const char *root, int codename, unsigned opcode, unsigned arg0, char *why, size_t n);
/* (fix round 3) the driver's codename file, strictly: 1 to 4 digits (0 .. 1000), no leading zero, and at most one newline.
   0 = *v set */
int cs_parse_codename(const char *s, long *v);
/* the set message's argument for one core: (ccd << 28) | (core_in_ccd << 20) | (co & 0xFFFF). 0; -1 = co outside
   CS_CO_MIN..CS_CO_MAX, f has no set_msg, ccd outside 0..15, a slot outside 0..7 (refused, never folded), or a result with
   bits 27:24 / 19:16 set (V2). It only encodes: whether the argument is sent is cs_smu_send's (a set: CCD 0, CO ..0) */
int cs_set_arg(const cs_family *f, int ccd, int core_in_ccd, int co, unsigned *arg);
/* may this CPU receive writes? 1 = yes and *start holds every core's CO (a COS_OK read); 0 = no, why says why in plain words
   (family read-only, layout not the tested one, fewer than 8 cores in the CCD (V1), Dragon Range (Q8), a CCD that may be disabled in the BIOS - the one
   CCD's L3 cache id is not 0, or the CPU's name gives another core count than is there (fix round 4) -, the read failed).
   Never writes anything: the read-only cases send nothing at all; the last step is a reading (cs_smu_read). Do not call
   it holding smu_mu */
int cs_write_gate(const char *root, cs_read *start, char *why, size_t n);
/* (4.0 Task 8) the same, with a typed reason (instead of telling the cases apart by the sentence): *reason = CS_WG_OK (1 is
   returned), CS_WG_READ_ONLY (this CPU may never be written: nothing was sent) or CS_WG_UNREADABLE (it may be written, but its
   CO could not be read: the start values are not known) */
enum { CS_WG_OK, CS_WG_READ_ONLY, CS_WG_UNREADABLE };
int cs_write_gate_r(const char *root, cs_read *start, int *reason, char *why, size_t n);
/* (4.0 Task 8) everything cs_write_gate checks BUT the reading - no SMU command at all (srs-burnerd's status, "write"): 1 = this
   CPU may receive CO writes ("" in why); 0 = read-only (why, the same words as cs_write_gate) */
int cs_write_static(const char *root, char *why, size_t n);
/* one set command for "Core N" (index in the cs_layout order): 0 = sent and status OK (NOT proof - read back);
   CS_NOT_SENT (-1) = refused before anything reached rsmu_cmd (the same checks as cs_write_gate but the reading, the
   value, the core, srs-burnerd's write switch, a file error on smu_args); CS_SENT_UNKNOWN (-2) = it reached rsmu_cmd and
   then a file error or a status other than OK (why) - the outcome is unknown. Read every core back after anything but
   CS_NOT_SENT. Takes the SMU mutex (smu_mu) for the command; never call it holding smu_mu. The caller takes ZenSMU's lock
   (cs_zensmu_lock) around the set AND its read-back */
int cs_smu_set(const char *root, int core, int co, char *why, size_t n);
/* the cores whose value in got differs from want (same core order); returns the count, list in diff[]. V3: the core whose
   mask is 0 (CCD 0, slot 0 = Core 0 on every CPU that may be written) expected at 0 and read as 0 is NOT counted as a match
   or a difference: *unconfirmed = 1 (an echo of its zero mask reads the same); otherwise *unconfirmed = 0. A got that is
   not COS_OK, or that lacks a wanted core, counts that core as a difference (never a match) */
int cs_vec_diff(const cs_read *got, const int *want_core, const int *want_co, int n, int *diff, int *unconfirmed);
/* the ONE place that writes the driver's smu_args + rsmu_cmd (IR-1: it takes a table of allowed messages). In order it
   refuses (CS_NOT_SENT, nothing written): any opcode on the never-list (checked FIRST); a root that is not a made-up one
   in test mode (see the top of this file); a driver codename file it cannot read (it reads it itself, every send); an
   opcode with no row in the table for THIS CPU's codename (rows match codename and opcode); an arg0 that fails that row's
   own check (V2); a row whose `which` disagrees with the central list (cs_ops in cpu_smu_msgs.c), or an argument that
   fails that list's central rule (allowed bits, value range: 0x06 = mask | CO CS_CO_MIN..0) - the row's own check runs
   after it and can only refuse more. Whether the message
   is a WRITE comes from that central list, never from the caller's row: anything not listed as a read is a write, and a
   write is refused unless it has a built-in gate there, srs-burnerd's write switch is on, the built-in gate says yes
   (0x06: the CO write gate - Raphael desktop, one CCD, all 8 cores) and the row's own extra gate, if any, says yes too
   - whoever the caller is. Then
   it writes smu_args (exactly 24 bytes: arg0 and five zero words) and rsmu_cmd (exactly 4 bytes, the opcode as a
   binary word) - a short write is an error and nothing more is sent - and reads the status and the answer's first word
   back. 0 = sent: *status (1 = OK, which proves nothing for a set) and *out filled; CS_NOT_SENT (-1) = refused, or a
   file error before rsmu_cmd was written; CS_SENT_UNKNOWN (-2) = rsmu_cmd was written (or may have been) and then a
   file error (why): read back. root: in front of /sys ("" = the real system). The caller holds smu_mu (cs_smu_lock).
   A's CO path passes cs_co_msgs (0xD5 / 0x06 only); chain D passes its own table later */
int cs_smu_send(const char *root, const cs_msg_row *tab, size_t ntab, unsigned opcode, unsigned arg0, unsigned *out,
                unsigned *status, char *why, size_t n);
/* ZenSMU's lock file (ROOT/run/lock/zensmu.lock; ZenSMU flocks it around each command), taken as cooperation around a set
   and its read-back. Opened read-only and only when it exists (SRS never creates it: srs-burnerd's /run is read-only),
   flock(LOCK_EX) tried every 10 ms for up to wait_ms. 0 = go on: *fd = the held lock, or -1 when there is no lock file
   (no ZenSMU has sent a command since boot); -1 = still held by another program after wait_ms, or test mode with a real
   root (why; *fd = -1). Take it BEFORE smu_mu (it may wait), never while holding smu_mu. Keep the hold well under
   ZenSMU's own 5 s wait */
int cs_zensmu_lock(const char *root, int wait_ms, int *fd, char *why, size_t n);
void cs_zensmu_unlock(int fd);   /* -1 = nothing to let go */
/* (4.0, Task 7) the same for every SMU tool whose lock file SRS knows: cs_tool_locks[which] (0 = ZenSMU, its path and
   sentence as cs_zensmu_lock's; 1 = linux-ryzen-undervolt, ROOT/var/run/ruv.lock). Opened read-only, never created, never
   blocking, never followed (fix round 1, I1); only a plain file owned by owner (root; the test build: the test's stand-in) is
   a lock. 0 = go on (*fd = the held lock, or -1 when the file is not there); 1 = the path is there but is no lock (a FIFO, a
   folder, a link, another owner, an open error): go on, why says what it is (log it); -1 = held by another program after
   wait_ms (a bounded LOCK_NB poll; why names the tool) or test mode with a real root. srs-burnerd's CPU session takes every
   one of them (one shared deadline) BEFORE smu_mu, around each set and its read-back - and its return's - and never writes
   while one stays held ("smu-tool-locked"; a return then fails, naming the tool) */
typedef struct { const char *name, *path, *doing; } cs_tool_lock_def;
extern const cs_tool_lock_def cs_tool_locks[];
extern const size_t cs_tool_nlocks;
int cs_tool_lock(const char *root, size_t which, int wait_ms, long owner, int *fd, char *why, size_t n);
void cs_tool_unlock(int fd);
/* (fix round 1b, fail-closed since fix round 2) who holds cs_tool_locks[which]: ROOT/proc/locks read to its end (a seq_file;
   a read error, a cut-short or oversized file is "not known") matched to the lock file's dev:inode (FLOCK holders, not
   waiters), each holder's REAL uid from ROOT/proc/PID/status. (4.0 Task 8) Bounded: all its reads together take at most
   CS_HOLDER_MS (a read that has not ended by then - a stalled file - is "not known"), and /proc/locks over CS_LOCKS_MAX bytes is
   "not known" without reading further (one buffer of at most that size, parsed in place: no copy). 2 = a holder is owner (root; the test build: its stand-in);
   1 = positively identified: every holder line found has a live pid whose real uid is not owner (*uid = one of them); 0 = not
   identified (no line, a dead pid, a line found only by inode, any doubt); -1 = /proc/locks or the lock file cannot be read.
   srs-burnerd's return passes the lock ONLY on 1; everything else counts (a set refuses any holder) */
int cs_tool_lock_holder(const char *root, size_t which, long owner, long *uid);
#define CS_HOLDER_MS 300            /* (4.0 Task 8) the holder check's time, all its reads together */
#define CS_LOCKS_MAX (4u << 20)     /* (4.0 Task 8) the largest /proc/locks believed: 4 MB, about 70 000 lock lines of about 60
                                       bytes (a desktop has a few hundred). Larger = "not known": the lock counts, the return fails
                                       honestly and never writes. 4 MB is also the peak memory of one check (was 64 MB + a copy) */

/* the reading as srs-burnerd's answer object {"state":...}; malloc'd, NULL = out of memory */
char *cs_json(const cs_read *r);
/* srs-burnerd's answer object back into *out; 0 = understood, -1 = not (out->state = COS_FAILED) */
int cs_from_json(const char *obj, cs_read *out);
const char *cs_state_word(int state);

/* what the CO column says for a core without a value ("needs the ryzen_smu driver", ...) */
const char *cs_short(int state);
/* the line above the table: "CO (read from the CPU): all-core -25", "... per core, -25 to -18", "CO: needs ..." */
void cs_line(const cs_read *r, char *b, size_t n);
/* the raw answer words of the last pass, "core 0 0xFFFFFFE7, core 1 0xFFFFFFE7" ("" = none): for the tooltip's details
   and SRS_DEBUG_CO=1 on the command line */
void cs_raw_text(const cs_read *r, char *b, size_t n);
/* the CO of core (ct_core.index) in r: 1 = found */
int cs_co_of(const cs_read *r, int core, int *co);

/* ==== chain D: PBO limit set messages (4.0 CPU writes, Task 3) - appended; Zen 4 Raphael only ==== */
enum { CS_LIM_PPT, CS_LIM_TDC, CS_LIM_EDC, CS_LIM_TCTL, CS_LIM_N };
/* D's table of the limit messages (cs_msg_row, as A's cs_co_msgs; lo / hi in the row's unit: mW, mA, C) for cs_smu_send: four
   rows, Raphael only, each with its public source. A limit with no row is not changeable */
extern const cs_msg_row cs_lim_msgs[];
extern const size_t cs_lim_nmsgs;
/* W / A / degrees C (whole numbers) -> the message word (PPT, TDC, EDC: x 1000 = mW / mA; Tctl: as is). 0 = *arg set; -1 = no
   row for this codename and limit, or the value is outside the row's range (nothing is set) */
int cs_lim_arg(int codename, int which, int value, unsigned *arg);
/* 1 = a confirmed row exists for this codename and limit (table and central list both) */
int cs_lim_ok(int codename, int which);
/* the limit write gate, CS_G_LIM of cs_builtin_gate: codename 20, one of the four opcodes, and the CO set's CPU layout gate */
int cs_lim_gate(const char *root, int codename, unsigned opcode, unsigned arg0, char *why, size_t n);
/* one limit set through cs_smu_send (A's one write function), under smu_mu (never call it holding smu_mu). The caller takes the
   tool locks (cs_tool_lock) first and holds them over the PM-table read-back. Like cs_smu_set: 0 = sent, status OK - NOT proof;
   CS_NOT_SENT (-1) = refused, nothing written (why); CS_SENT_UNKNOWN (-2) = it reached rsmu_cmd and then a file error or a
   status other than OK (why): read the four limits back. The status of a set proves nothing: the caller always reads back.
   PRECONDITION (the owner's rule for these UNCONFIRMED opcodes: only the PM-table read-back proves a set): call it only when the
   caller has first read all four start limits in this session through C's PM reader (cpw_pm_limits) from a table whose version
   it knows (0x540104). If they cannot be read, the answer is `limits-unreadable` and nothing is sent; this function does NOT
   check that (C's reader is merged later; Task 11 owns the check and its test lim-pm-unknown-version).
   The caller also enforces R-10: never a Tctl above the fused Tjmax, or above the start value when Tjmax is unknown (115 is only
   the message's range, not a safe bound), and the limits' return to their start values */
int cs_smu_lim_set(const char *root, int which, int value, char *why, size_t n);
/* 1 = the row's unit is a thousandth (mW, mA: the word is the value x 1000), 0 = plain (C), -1 = an unknown unit (refused) */
int cs_lim_milli(const cs_msg_row *r);
/* 1 = a PM-table float is within 0.5 of the asked value (R-6) */
int cs_lim_match(double got, int want);

#endif
