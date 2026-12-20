/* reset_hist.h - Reset history: "Why did my PC restart?" (SRS 4.2.1).
 *
 * For each recent start-up (boot) of this PC: when it started and when its log ends, how it ended (a clean restart, power off
 * or shutdown that the system logged, or a log that just stops), the AMD chipset's reset reason that the NEXT start-up's kernel
 * logged ("x86/amd: Previous system reset reason [0x...]: <the kernel's words>", Linux 6.16 and newer on AMD Zen), the
 * machine-check reports in that start-up's kernel lines, and the crash records in pstore. Read only, from what is already on
 * the PC: the systemd journal (journalctl, as the user, a fixed argument list, no shell), /sys/fs/pstore and
 * /var/lib/systemd/pstore (listed, never read or removed). Nothing is written, nothing is sent.
 *
 * How it ended (rh_classify), from this start-up's own journal lines:
 *   clean   systemd-logind's "System is rebooting." / "System is powering down." / "System is halting." (MESSAGE_ID
 *           98268866d1d54a499c4e98921d93bc40), systemd's "Reached target" of shutdown / reboot / poweroff / halt / kexec
 *           (39f53479d3a045ac8e11786248231fbf with UNIT=), or journald's own "Journal stopped" (d93fb3c9c24d451a97cea615ce59c00b)
 *           when no "Journal started" (f77379a8490b408bbe5f6940505a777b) follows it in that start-up;
 *           the kind (restart / power off / halt) from logind's or systemd's line, else plain "clean shutdown";
 *           (4.3) "certain" when the shutdown finished: a completion line at or after the shutdown line and at or after the last
 *           stop-job timeout - an unmount or swapoff stop job (9d1aaa27d60140bd96365438aad20286 with JOB_TYPE=stop, UNIT *.mount /
 *           *.swap), "Reached target" umount / final / shutdown / reboot / poweroff / halt / kexec, or that "Journal stopped".
 *           Without one it is still clean but less certain (a PC that logs at notice level: a timeout is logged, a good unmount
 *           is not), unless this PC's earlier shutdowns logged lines that prove it logs a good shutdown (habit_completion: an
 *           unmount or swapoff stop job with JOB_RESULT=done, a "Reached target" completion or that "Journal stopped"; a
 *           "Failed unmounting" line is a completion for its own start-up but proves nothing about the others): then it did
 *           not finish;
 *   unfinished (4.3) a shutdown line and no completion line after it (or the last one before a stop-job timeout:
 *           d9b373ed55a64feb8242e02dbe79a49c with UNIT_RESULT=timeout and UNIT=, the system manager's; a user manager's
 *           USER_UNIT= timeout never counts) on a PC whose shutdowns normally log completion lines (a timeout names the
 *           unit; with none a frozen PID 1 wrote nothing);
 *   began   such a line, but the journal goes on more than RH_BEGAN_SECS after it and no completion line follows the last
 *           stop-job timeout (a shutdown that stalled; one that took long and then finished is clean, certain);
 *   abrupt  none of them, though this start-up's kernel lines were readable (a crash, a reset or a power loss);
 *   unknown none of them and no kernel lines either (this user may not read the system journal, or it was not kept);
 *   running the start-up SRS runs in.
 * Never more than the log shows: the reset reason and the machine checks are shown as logged, not interpreted.
 *
 * Test hooks (SRS_TESTING=1 only; the real journal and pstore folders are never read in a test):
 *   SRS_TEST_RESETS_JOURNALCTL=/abs/path  a stand-in program run the way journalctl is (the same arguments, the pipe, the
 *                                         time limit); without it a test never runs journalctl (the report says so)
 *   SRS_TEST_RESETS_PSTORE=/abs/dir       pstore folders below it: DIR/sys (as /sys/fs/pstore), DIR/var (as /var/lib/systemd/pstore);
 *                                         without it a test reads none
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_RESET_HIST_H
#define SRS_RESET_HIST_H

#include <stddef.h>

#define RH_DEFAULT_BOOTS 20
#define RH_MAX_BOOTS 100
#define RH_MAX_PSTORE 32      /* pstore records kept: the newest by their date (4.3 re-review, N1) */
#define RH_PSTORE_SCAN 4096   /* folder entries Boot Check looks at in the two pstore folders together before it stops (files and
                                 folders; srs-root has the same limit for the saved-records folder): a bound on time for a huge
                                 or hostile folder. Past it, a record met later is not seen */
#define RH_BEGAN_SECS 300     /* a shutdown line and the log going on longer than this after it: "began", not "clean" */
#define RH_JOURNAL_SECS 10    /* each journalctl run's time limit */
#define RH_TOTAL_SECS 30      /* the whole reading's time limit */

enum { RH_RUNNING, RH_RESTART, RH_POWEROFF, RH_HALT, RH_KEXEC, RH_CLEAN, RH_BEGAN, RH_ABRUPT, RH_UNKNOWN,
       RH_UNFINISHED };   /* (4.3) "shutdown started but did not finish" */

typedef struct {
    char id[33];               /* the boot ID (matching only; never printed) */
    int index;                 /* journalctl's: 0 = this start-up, -1 = the one before, ... */
    long long first_us, last_us;   /* the start-up's first and last journal line, wall-clock microseconds (0 = not known) */
    int shut_kind;             /* the kind a shutdown line named: 0 none, RH_RESTART / RH_POWEROFF / RH_HALT / RH_KEXEC / RH_CLEAN */
    long long shut_us;         /* the first shutdown line's time (0 = none) */
    long long jstop_us, jstart_us;   /* journald's newest "Journal stopped" / "Journal started" in this start-up (0 = none) */
    int journal_stopped;       /* (rh_classify) a "Journal stopped" with no "Journal started" after it, near the log's end: the
                                  journal of the start-up from the initrd (it stops when the real system takes over) and a restarted
                                  journald (an update) have a "Journal started" after their stop, so they never count */
    int kernel_lines;          /* this start-up's kernel lines read from the journal (0 = none: not kept or not readable) */
    int kernel_read;           /* 1 = journalctl ran for this start-up's kernel lines */
    int fch_have;              /* this start-up's kernel logged a reset reason (about the start-up BEFORE it) */
    unsigned fch;              /* its value */
    int fch_other;             /* a second, different value was logged too (only the first is kept) */
    char fch_text[400];        /* the kernel's words for each bit it named, "; " between them */
    int mce_corr, mce_other;   /* machine-check reports in this start-up's kernel lines: corrected / not corrected or not decoded */
    int mce_more;              /* more reports than SRS counts (RH_MCE_MAX) */
    int pstore;                /* pstore records that belong to this start-up */
    int end;                   /* RH_* (rh_classify) */
    long long done_us;         /* (4.3) the last completion line: an unmount/swapoff stop job (9d1aaa27, JOB_TYPE=stop, UNIT *.mount /
                                  *.swap, any JOB_RESULT), "Reached target" umount/final/shutdown/reboot/poweroff/halt/kexec (39f53479),
                                  or Journal stopped (0 = none). rh_marker keeps the newest of any time; after rh_classify only one at
                                  or after the shutdown line (or a "Journal stopped" that ends the start-up) is kept */
    long long hang_us;         /* (4.3) the last stop-job timeout after the shutdown line (d9b373ed, UNIT_RESULT=timeout, with UNIT=: the
                                  system manager's; a user manager's USER_UNIT= timeout is ignored; 0 = none;
                                  rh_marker keeps the newest of any time, rh_classify clears one before the shutdown line) */
    char hang_unit[256];       /* its unit, whole: a unit name is 255 characters at most ("" = none; a longer text is no unit
                                  name and is shown as RH_UNIT_TOO_LONG, never cut: a cut could leave half an identifier) */
    long long proof_us;        /* (4.3) the newest line that proves this PC logs a good shutdown: an unmount/swapoff stop job with
                                  JOB_RESULT=done or a "Reached target" completion (0 = none; any time, see rh_habit_proof) */
    int certain;               /* (4.3, rh_classify) clean kinds: 1 = a completion line was seen, 0 = none (less certain) */
} rh_boot;

typedef struct {
    char name[160];            /* the file's path below its folder ("dmesg-efi-176...", "1766../dmesg-efi-...") */
    long long t;               /* its time (seconds), 0 = not known */
    long long size;
    int var;                   /* 0 = /sys/fs/pstore (the firmware's own store), 1 = /var/lib/systemd/pstore (saved by systemd-pstore) */
} rh_pstore;

typedef struct {
    int ok;                    /* 1 = the boot list was read; 0 = why says why (the rest is empty) */
    char why[300];
    int wanted;                /* how many start-ups were asked for */
    int nall;                  /* how many the journal keeps (its whole boot list) */
    int nboot;                 /* newest first after rh_classify */
    rh_boot boot[RH_MAX_BOOTS];
    int markers_read;          /* 1 = the shutdown-line query ran */
    int habit_completion;      /* (4.3) 1 = at least one of the start-ups -2 .. -6 (journalctl's index) that had a shutdown line also
                                  had a line after it that proves a good shutdown is logged here (rh_habit_proof; a failed
                                  unmount is not one); 0 = none did or not known. Set by rh_collect from its own start-ups
                                  (or by the caller before rh_classify); rh_classify reads it for every start-up, never sets it */
    int pstore_sys, pstore_var;   /* per folder: 1 listed, 0 not there, -1 needs root, -2 not read (test mode) */
    int npstore, pstore_more;
    rh_pstore ps[RH_MAX_PSTORE];
    int nnote;
    char note[6][300];         /* what could not be read and why, in plain words */
} rh_report;

#define RH_MCE_MAX 512

/* Reads everything (journalctl several times, the pstore folders): the last nboots start-ups (1 .. RH_MAX_BOOTS). Any thread.
   Takes up to RH_TOTAL_SECS. Always fills r (r->ok 0 + r->why when the boot list could not be read). */
void rh_collect(rh_report *r, int nboots);

/* ---- the parts, pure (the unit test feeds them made-up journal text) ---- */
/* the boot list: `journalctl --list-boots -o json` (a JSON array) or the plain table (with or without its header; times in
   UTC, the ones TZ=UTC gives). Keeps the newest `wanted` start-ups, oldest first. Returns how many, -1 = not a boot list */
int  rh_parse_boots(rh_report *r, const char *text, int wanted);
#define RH_UNIT_TOO_LONG "(a unit name too long to show)"
/* one JSON line of the shutdown-line query: its _BOOT_ID, MESSAGE_ID, UNIT, JOB_TYPE, JOB_RESULT, UNIT_RESULT, MESSAGE and
   __REALTIME_TIMESTAMP (JOB_TYPE=stop and UNIT_RESULT=timeout are checked here, so unfiltered lines are fine) */
void rh_marker(rh_report *r, const char *json);
/* one start-up's kernel lines (journalctl -k -b ID -o cat): the reset reason and the machine checks */
void rh_kernel_text(rh_boot *b, const char *text);
/* one pstore file of a folder (var: 0 /sys/fs/pstore, 1 /var/lib/systemd/pstore), its time in seconds */
void rh_pstore_add(rh_report *r, const char *name, long long t, long long size, int var);
/* how each start-up ended, the pstore records to their start-ups, newest first */
void rh_classify(rh_report *r);
/* (4.3) 1 = this start-up's shutdown proves that this PC logs a good shutdown's lines: it has a shutdown line and, at or after
   it, an unmount or swapoff stop job with JOB_RESULT=done, a "Reached target" completion, or the final "Journal stopped".
   Before or after rh_classify */
int  rh_habit_proof(const rh_boot *b);
/* (4.3) journalctl with argv (argv[0] = "journalctl", a fixed list, no shell) the way rh_collect runs it: a small fixed
   environment, RH_JOURNAL_SECS time limit, SRS_TESTING=1 runs only SRS_TEST_RESETS_JOURNALCTL. Its output lines go to out
   ('\n' after each, NUL-terminated), whole lines only, the first ones that fit in n bytes (the rest are left out). Returns how
   many lines are in out, -1 = it could not be run (no journalctl, an error status with no output, the time limit, test mode
   without the stand-in) or out/n unusable. A query with no "-n" and no "--list-boots" (the oldest lines are the ones wanted)
   that was stopped by the time limit or the 64 MB limit keeps the first lines that fitted and returns their number */
int  rh_journal_lines(const char *const *argv, char *out, size_t n);
/* the words for an end (RH_*) */
const char *rh_end_words(int end);
/* 1 = a reset reason value has a bit that points at a fault (thermal trip, CPU shutdown, watchdog, sync flood, parity,
   the FCH / MP1 handshake), from the kernel's own table in arch/x86/kernel/cpu/amd.c */
int  rh_fch_fault(unsigned v);

struct srs_out;
void rh_render(struct srs_out *o, const rh_report *r);

/* srs-gui's hook for the [resets] item (sec_os.c): the report, read in a worker thread; NULL while that runs. Without the hook
   (the command line, -save, Find) the item reads it itself */
extern const rh_report *(*srs_resets_async)(void);

#endif
