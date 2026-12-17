/* reset_hist.h - Reset history: "Why did my PC restart?" (SRS 4.2.1, owner item 20b).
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
 *   began   such a line, but the journal goes on more than RH_BEGAN_SECS after it (a shutdown that took long or stalled);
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
#define RH_MAX_PSTORE 32
#define RH_BEGAN_SECS 300     /* a shutdown line and the log going on longer than this after it: "began", not "clean" */
#define RH_JOURNAL_SECS 10    /* each journalctl run's time limit */
#define RH_TOTAL_SECS 30      /* the whole reading's time limit */

enum { RH_RUNNING, RH_RESTART, RH_POWEROFF, RH_HALT, RH_KEXEC, RH_CLEAN, RH_BEGAN, RH_ABRUPT, RH_UNKNOWN };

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
/* one JSON line of the shutdown-line query: its _BOOT_ID, MESSAGE_ID, UNIT, MESSAGE and __REALTIME_TIMESTAMP */
void rh_marker(rh_report *r, const char *json);
/* one start-up's kernel lines (journalctl -k -b ID -o cat): the reset reason and the machine checks */
void rh_kernel_text(rh_boot *b, const char *text);
/* one pstore file of a folder (var: 0 /sys/fs/pstore, 1 /var/lib/systemd/pstore), its time in seconds */
void rh_pstore_add(rh_report *r, const char *name, long long t, long long size, int var);
/* how each start-up ended, the pstore records to their start-ups, newest first */
void rh_classify(rh_report *r);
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
