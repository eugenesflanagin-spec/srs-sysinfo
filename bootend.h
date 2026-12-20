/* bootend.h - how the last start-up ended (SRS 4.3, Boot Check): one class, in plain words, from the previous start-up's
 * journal lines that srs-root's boot step saved (<root cache>/boot-check/) or, without them, from the journal read as the
 * user. Read only; nothing is written. The classifier (be_classify) is pure: it reads only the texts it is given.
 *
 * Classes (first match wins, in the order of the plan's Task 12): not known, a clean shutdown (certain or less certain), a
 * shutdown that did not finish, a kernel panic, a hardware error, a GPU reset, a watchdog, no shutdown at all.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_BOOTEND_H
#define SRS_BOOTEND_H

#include <stddef.h>
#include "reset_hist.h"

enum { BE_NOT_KNOWN, BE_CLEAN, BE_UNFINISHED, BE_PANIC, BE_HWERR, BE_GPU_RESET, BE_WATCHDOG, BE_NO_SHUTDOWN, BE_N };
#define BE_NEAR_END_S 300   /* a GPU reset / machine check / watchdog line or a pstore record counts when this close to the log's end */
#define BE_WHY_ONLY_THIS "the journal keeps only this start-up"   /* the one "not known" that no later reading can change */
#define BE_QUIET_MIN 3      /* this many earlier start-ups listed, none with a shutdown line: the journal may not record them */
#define BE_TAIL 20
typedef struct {
    int cls;                    /* BE_* (first match wins, in the order of Task 12) */
    int certain;                /* BE_CLEAN: 1 = a completion line was seen, 0 = asked for, no completion and no hang seen */
    int kind;                   /* the kind of the start-up's shutdown line: RH_RESTART, RH_POWEROFF, RH_HALT, RH_KEXEC or RH_CLEAN;
                                   0 = it has none (BE_PANIC .. BE_WATCHDOG: the sentence then says no shutdown was recorded) */
    long long last_us, event_us;   /* the previous start-up's last journal line; the deciding line (wall clock us, 0 = none) */
    char client[48];            /* comm from logind's "requested from client PID N ('comm')" ("" = not named) */
    char waiting[256];          /* BE_UNFINISHED: the unit of the last stop-job timeout line, whole ("" = none) */
    char detail[256];           /* HWERR: bank/core or the chipset's words; GPU: the card; WATCHDOG: which watchdog; a less
                                   certain BE_CLEAN: the unit of a stop job that timed out, whole */
    int fch_have; unsigned fch; char fch_text[400];   /* the AMD reset reason this start-up's kernel logged */
    int mce_corr, mce_other, pstore, gpu_resets;
    int quiet_boots;            /* BE_NO_SHUTDOWN: how many of the start-ups -2 .. -6 are listed when none of them has a shutdown
                                   line and they are BE_QUIET_MIN or more (this PC's journal may not record shutdowns: said in
                                   the sentence, no notification); else 0 */
    int ntail; char tail[BE_TAIL][240];   /* the last warning-or-worse lines of that start-up, oldest first */
    int from_root;              /* 1 = srs-root's boot data, 0 = the journal read as the user */
    char why[300];              /* BE_NOT_KNOWN: why */
} be_result;
/* the texts srs-root writes in <root cache>/boot-check/ (contract, Task 3); NULL = file missing */
typedef struct { const char *list, *markers, *kernel, *tail, *logind, *ras, *pstore, *habit, *cur_kernel, *status; } be_input;
int  be_classify(const be_input *in, be_result *r);        /* pure; 0 = done (cls may be BE_NOT_KNOWN with why) */
/* <root_cache>/boot-check/ + <root_cache>/dmesg.txt. 0 = srs-root's answer, final. -1 = not there, or not final (class and why
   are kept): "not known" for any reason but BE_WHY_ONLY_THIS (its journal queries failed or were skipped at boot), or a class
   decided without the previous start-up's kernel lines (prev-kernel.json failed or skipped); read the journal as the user */
int  be_from_root(const char *root_cache, be_result *r);
int  be_from_live(be_result *r);                           /* journalctl as the user (rh_collect + extra queries) */
const char *be_class_key(int cls);                         /* "not-known" "clean" "unfinished" "panic" "hardware-error" "gpu-reset" "watchdog" "no-shutdown" */
                                                           /* (a class outside 0 .. BE_N-1 gives "not-known"; never NULL) */
int  be_class_of_key(const char *key);                     /* -1 = unknown key (or NULL) */
void be_sentence(const be_result *r, char *out, size_t n); /* one plain sentence, local time */
int  be_notifies(const be_result *r, int notify_clean);    /* 1 for UNFINISHED..NO_SHUTDOWN (not NO_SHUTDOWN with quiet_boots); CLEAN: notify_clean; NOT_KNOWN: 0 */

#endif
