/* tests/bootend_unit.c - SRS 4.3: unit tests of how the last start-up ended (bootend.h).
 * Task 1 (the shared scaffold): the class keys (be_class_key / be_class_of_key, complete in Task 1). Task 12: be_classify on
 * made-up journals, one folder per ending under tests/bootend_fixtures/<case>/ (the root cache's layout: boot-check/ with
 * srs-root's files, and this start-up's dmesg.txt beside it), read from the repository root (where make runs the unit), and
 * be_notifies. Every boot ID and line is made up. Build and run: make test-bootend
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../bootend.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void t_class_keys(void)
{
    static const char *const want[BE_N] = { "not-known", "clean", "unfinished", "panic", "hardware-error", "gpu-reset",
                                            "watchdog", "no-shutdown" };
    for (int c = 0; c < BE_N; c++) {
        const char *k = be_class_key(c);
        CHECK(k && !strcmp(k, want[c]), "be_class_key(%d) = \"%s\", want \"%s\"", c, k ? k : "(NULL)", want[c]);
        CHECK(be_class_of_key(want[c]) == c, "be_class_of_key(\"%s\") = %d, want %d", want[c], be_class_of_key(want[c]), c);
    }
}

static void t_class_out_of_range(void)
{
    const int bad[] = { -1, BE_N, BE_N + 1, -1000, 1000 };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        const char *k = be_class_key(bad[i]);
        CHECK(k && !strcmp(k, "not-known"), "be_class_key(%d) = \"%s\", want \"not-known\"", bad[i], k ? k : "(NULL)");
    }
    CHECK(be_class_of_key(NULL) == -1, "be_class_of_key(NULL) = %d, want -1", be_class_of_key(NULL));
    CHECK(be_class_of_key("") == -1, "be_class_of_key(\"\") = %d, want -1", be_class_of_key(""));
    CHECK(be_class_of_key("crash") == -1, "be_class_of_key(\"crash\") = %d, want -1", be_class_of_key("crash"));
    CHECK(be_class_of_key("Clean") == -1, "be_class_of_key(\"Clean\") = %d, want -1 (exact match)", be_class_of_key("Clean"));
    CHECK(be_class_of_key("clean ") == -1, "be_class_of_key(\"clean \") = %d, want -1 (exact match)", be_class_of_key("clean "));
}

/* ---- Task 12: be_classify on made-up journals ---- */

#define FX_DIR "tests/bootend_fixtures"
#define PREVID "6d1f0a9e3b2c4d5e8f7a6b5c4d3e2f10"     /* the fixtures' previous start-up (made up) */
#define E_US 1797669478000000LL                     /* its last journal line: Sat 2026-12-19 08:37:58 UTC */
/* one JSON line of the previous start-up at wall-clock microseconds ts (a string), with more fields */
#define JL(ts, rest) "{\"__REALTIME_TIMESTAMP\":\"" ts "\",\"_BOOT_ID\":\"" PREVID "\"," rest "}\n"
#define KL(ts, msg) JL(ts, "\"MESSAGE\":\"" msg "\",\"PRIORITY\":\"3\"")
#define T_E5    "1797669473000000"   /* E - 5 s */
#define T_E20   "1797669458000000"   /* E - 20 s */
#define T_E400  "1797669078000000"   /* E - 400 s: further back than BE_NEAR_END_S */
#define T_E600  "1797668878000000"   /* E - 600 s */

typedef struct { char *list, *markers, *kernel, *tail, *logind, *ras, *pstore, *habit, *cur_kernel, *status; } fx;

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    char *b;
    long n;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) || !(b = malloc((size_t)n + 1))) { fclose(f); return NULL; }
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    b[n] = 0;
    fclose(f);
    return b;
}

static char *fx_file(const char *cs, const char *name)
{
    char p[512];
    snprintf(p, sizeof p, "%s/%s/%s", FX_DIR, cs, name);
    return slurp(p);
}

/* a case's files (a missing one stays NULL, an empty one is "") */
static void fx_load(fx *x, const char *cs)
{
    memset(x, 0, sizeof *x);
    x->list = fx_file(cs, "boot-check/list.txt");
    x->markers = fx_file(cs, "boot-check/prev-markers.json");
    x->kernel = fx_file(cs, "boot-check/prev-kernel.json");
    x->tail = fx_file(cs, "boot-check/prev-tail.json");
    x->logind = fx_file(cs, "boot-check/prev-logind.json");
    x->ras = fx_file(cs, "boot-check/prev-ras.json");
    x->pstore = fx_file(cs, "boot-check/pstore.txt");
    x->habit = fx_file(cs, "boot-check/habit.txt");
    x->status = fx_file(cs, "boot-check/status.txt");
    x->cur_kernel = fx_file(cs, "dmesg.txt");
    CHECK(x->list && x->markers && x->status && x->cur_kernel, "fixture %s: its files are there (run from the repository root)", cs);
}

static void fx_free(fx *x)
{
    free(x->list); free(x->markers); free(x->kernel); free(x->tail); free(x->logind); free(x->ras); free(x->pstore);
    free(x->habit); free(x->cur_kernel); free(x->status);
    memset(x, 0, sizeof *x);
}

static void fx_set(char **f, const char *v) { free(*f); *f = v ? strdup(v) : NULL; }

static void fx_add(char **f, const char *more)   /* more lines after a file's own */
{
    size_t a = *f ? strlen(*f) : 0, b = strlen(more);
    char *x = realloc(*f, a + b + 1);
    if (!x) abort();
    memcpy(x + a, more, b + 1);
    *f = x;
}

static void fx_run(const fx *x, be_result *r)
{
    be_input in = { x->list, x->markers, x->kernel, x->tail, x->logind, x->ras, x->pstore, x->habit, x->cur_kernel, x->status };
    memset(r, 0x5a, sizeof *r);   /* be_classify fills all of it */
    CHECK(be_classify(&in, r) == 0, "be_classify returns 0");
}

static be_result g_r;

static const be_result *run_case(const char *cs)
{
    fx x;
    fx_load(&x, cs);
    fx_run(&x, &g_r);
    fx_free(&x);
    return &g_r;
}

#define CLS(r, want) CHECK((r)->cls == (want), "%s: class %s, want %s", __func__, be_class_key((r)->cls), be_class_key(want))

static int tail_has(const be_result *r, const char *s)
{
    for (int i = 0; i < r->ntail && i < BE_TAIL; i++) if (strstr(r->tail[i], s)) return 1;
    return 0;
}

static void t_be_clean_poweroff_plasma(void)
{
    const be_result *r = run_case("clean_poweroff_plasma");
    CLS(r, BE_CLEAN);
    CHECK(r->certain == 1, "plasma: certain 1 (the /home unmount after the scx_loader timeout), got %d", r->certain);
    CHECK(r->kind == RH_POWEROFF, "plasma: kind power off, got %d", r->kind);
    CHECK(!strcmp(r->client, "plasma-shutdown"), "plasma: client \"plasma-shutdown\" (15 characters, the limit), got \"%s\"", r->client);
    CHECK(r->last_us == E_US, "plasma: last_us %lld, want %lld", r->last_us, E_US);
    CHECK(r->event_us == E_US - 2000000, "plasma: event_us = the unmount line, got %lld", r->event_us);
    CHECK(!r->waiting[0] && !r->why[0], "plasma: no waiting unit, no why");
    CHECK(r->fch_have == 1 && r->fch == 0x01000800u && strstr(r->fch_text, "failed boot timer"), "plasma: this start-up's reset reason (noise) kept, got %d 0x%08x \"%s\"", r->fch_have, r->fch, r->fch_text);
    CHECK(r->gpu_resets == 0 && r->pstore == 0 && r->mce_other == 0, "plasma: no GPU reset, pstore record or machine check");
    CHECK(r->ntail == 4, "plasma: 4 tail lines (SRS's own and a repeat dropped), got %d", r->ntail);
    CHECK(!tail_has(r, "srs-gui") && !tail_has(r, "SRS itself"), "plasma: SRS's own line dropped");
    if (r->ntail == 4) {
        CHECK(strstr(r->tail[0], "Broken pipe") != NULL, "plasma: tail oldest first: [0] \"%s\"", r->tail[0]);
        CHECK(strstr(r->tail[1], "Atomic modeset") != NULL, "plasma: the repeated line once, at its last place: [1] \"%s\"", r->tail[1]);
        CHECK(strstr(r->tail[2], "scx_loader") != NULL, "plasma: [2] \"%s\"", r->tail[2]);
        CHECK(strstr(r->tail[3], "Failed unmounting /home.") != NULL, "plasma: [3] \"%s\"", r->tail[3]);
    }
    CHECK(be_notifies(r, 0) == 0 && be_notifies(r, 1) == 1, "plasma: a clean end notifies only with notify_clean");
}

static void t_be_clean_notice_level(void)
{
    const be_result *r = run_case("clean_notice_level");
    CLS(r, BE_CLEAN);
    CHECK(r->certain == 0, "notice level: less certain (no completion line, none in earlier shutdowns), got %d", r->certain);
    CHECK(r->kind == RH_RESTART, "notice level: kind restart, got %d", r->kind);
    CHECK(!strcmp(r->client, "systemctl"), "notice level: client \"systemctl\", got \"%s\"", r->client);
    CHECK(r->event_us == E_US - 10000000, "notice level: event_us = the shutdown line, got %lld", r->event_us);
    CHECK(!r->waiting[0] && !r->detail[0], "notice level: no waiting unit, no detail");
    CHECK(r->fch_have && r->fch == 0x01100800u, "notice level: reset reason 0x%08x", r->fch);
}

static void t_be_clean_after_gpu_reset(void)
{
    const be_result *r = run_case("clean_after_gpu_reset");
    CLS(r, BE_CLEAN);
    CHECK(r->certain == 1 && r->kind == RH_RESTART, "12-16: clean restart, certain (got certain %d kind %d)", r->certain, r->kind);
    CHECK(r->gpu_resets == 2, "12-16: two GPU resets counted (one per incident, not per line), got %d", r->gpu_resets);
}

static void t_be_unfinished_85s(void)
{
    const be_result *r = run_case("unfinished_85s");
    CLS(r, BE_UNFINISHED);
    CHECK(r->kind == RH_RESTART, "85 s: kind restart, got %d", r->kind);
    CHECK(!strcmp(r->waiting, "bootvine-kmscon.service"), "85 s: waiting \"bootvine-kmscon.service\", got \"%s\"", r->waiting);
    CHECK(r->event_us == E_US - 88000000, "85 s: event_us = the shutdown line (Task 13: the sentence says when it started), got %lld", r->event_us);
    CHECK(!strcmp(r->client, "plasma-shutdown"), "85 s: client, got \"%s\"", r->client);
    CHECK(be_notifies(r, 0) == 1, "85 s: notifies");
}

/* a reboot whose first unmounts failed at the shutdown line, then another unit's stop timed out 45 s later and the log ends there
   (the real shape found by Task 14; the unit may already have been killed when the PC stopped) */
static void t_be_unfinished_after_unmount(void)
{
    const be_result *r = run_case("unfinished_after_unmount");
    CLS(r, BE_UNFINISHED);
    CHECK(r->kind == RH_RESTART, "after unmount: kind restart, got %d", r->kind);
    CHECK(!strcmp(r->waiting, "scx_loader.service"), "after unmount: waiting \"scx_loader.service\", got \"%s\"", r->waiting);
    CHECK(!strcmp(r->client, "systemctl"), "after unmount: client \"systemctl\", got \"%s\"", r->client);
    CHECK(r->last_us == 1797669390000000LL + 45000000LL, "after unmount: last_us = shutdown line + 45 s, got %lld", r->last_us);
}

/* the same journal on a PC whose shutdowns never logged completion lines: clean, less certain, the unit kept in detail */
static void t_be_unfinished_after_unmount_habit0(void)
{
    fx x;
    be_result r;
    fx_load(&x, "unfinished_after_unmount");
    fx_set(&x.habit, "boot -2 completion 0 request 1\nboot -3 completion 0 request 1\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_CLEAN && r.certain == 0, "after unmount, habit 0: clean, less certain (got %s, %d)", be_class_key(r.cls), r.certain);
    CHECK(!strcmp(r.detail, "scx_loader.service") && !r.waiting[0], "after unmount, habit 0: the unit in detail \"%s\", waiting \"%s\"", r.detail, r.waiting);
    fx_free(&x);
}

static void t_be_unfinished_frozen_pid1(void)
{
    const be_result *r = run_case("unfinished_frozen_pid1");
    CLS(r, BE_UNFINISHED);
    CHECK(r->kind == RH_RESTART && !r->waiting[0], "frozen PID 1: restart, waiting \"\" (got kind %d \"%s\")", r->kind, r->waiting);
    CHECK(r->event_us == E_US, "frozen PID 1: event_us = the shutdown line, got %lld", r->event_us);
}

static void t_be_panic_pstore(void)
{
    const be_result *r = run_case("panic_pstore");
    CLS(r, BE_PANIC);
    CHECK(r->pstore == 1, "pstore: one record of that start-up (the old one is not), got %d", r->pstore);
    CHECK(r->event_us == E_US - 2000000, "pstore: event_us = the record's time, got %lld", r->event_us);
    CHECK(be_notifies(r, 0) == 1, "pstore: notifies");
}

static void t_be_hwerr_mce(void)
{
    const be_result *r = run_case("hwerr_mce");
    CLS(r, BE_HWERR);
    CHECK(strstr(r->detail, "bank 3") != NULL, "MCE: detail names the bank, got \"%s\"", r->detail);
    CHECK(r->mce_other >= 1 && r->mce_corr >= 1, "MCE: counts (corrected %d, other %d)", r->mce_corr, r->mce_other);
    CHECK(r->event_us == E_US - 12000000, "MCE: event_us = the uncorrected report, got %lld", r->event_us);
}

static void t_be_hwerr_fch_sync_flood(void)
{
    const be_result *r = run_case("hwerr_fch_sync_flood");
    CLS(r, BE_HWERR);
    CHECK(r->fch_have && r->fch == 0x08000800u, "sync flood: reset reason 0x%08x", r->fch);
    CHECK(strstr(r->detail, "sync flood") != NULL, "sync flood: the chipset's words in detail, got \"%s\"", r->detail);
}

static void t_be_gpu_reset_end(void)
{
    const be_result *r = run_case("gpu_reset_end");
    CLS(r, BE_GPU_RESET);
    CHECK(!strcmp(r->detail, "0000:03:00.0"), "GPU: the card in detail, got \"%s\"", r->detail);
    CHECK(r->gpu_resets == 1, "GPU: one reset, got %d", r->gpu_resets);
    CHECK(r->event_us >= E_US - 20000000 && r->event_us <= E_US, "GPU: event_us near the end, got %lld", r->event_us);
}

static void t_be_watchdog_fch(void)
{
    const be_result *r = run_case("watchdog_fch");
    CLS(r, BE_WATCHDOG);
    CHECK(r->fch == 0x02000800u && strstr(r->detail, "watchdog"), "watchdog: bit 25, detail \"%s\"", r->detail);
}

static void t_be_no_shutdown(void)
{
    const be_result *r = run_case("no_shutdown");
    CLS(r, BE_NO_SHUTDOWN);
    CHECK(r->gpu_resets == 1, "no shutdown: the GPU reset 30 minutes before the end is counted, got %d", r->gpu_resets);
    CHECK(r->kind == 0 && !r->client[0], "no shutdown: no kind, no client");
    CHECK(r->last_us == E_US, "no shutdown: last_us %lld", r->last_us);
    CHECK(be_notifies(r, 0) == 1, "no shutdown: notifies");
}

static void t_be_no_previous_boot(void)
{
    const be_result *r = run_case("no_previous_boot");
    CLS(r, BE_NOT_KNOWN);
    CHECK(!strcmp(r->why, "the journal keeps only this start-up"), "no previous: why \"%s\"", r->why);
    CHECK(be_notifies(r, 1) == 0, "not known never notifies");
}

static void t_be_journal_unreadable(void)
{
    const be_result *r = run_case("journal_unreadable");
    CLS(r, BE_NOT_KNOWN);
    CHECK(!strcmp(r->why, "journal not readable"), "unreadable: why \"%s\"", r->why);
}

static void t_be_fch_noise_clean(void)
{
    const be_result *r = run_case("fch_noise_clean");
    CLS(r, BE_CLEAN);
    CHECK(r->certain == 1 && r->kind == RH_RESTART, "0x01100800: clean restart, certain");
    CHECK(r->fch_have && r->fch == 0x01100800u && strstr(r->fch_text, "0xE"), "0x01100800: kept as logged, \"%s\"", r->fch_text);
}

/* ---- variants of the fixtures ---- */

static void t_be_not_collected(void)
{
    fx x;
    be_result r;
    fx_load(&x, "clean_poweroff_plasma");
    fx_set(&x.status, NULL);
    fx_run(&x, &r);
    CHECK(r.cls == BE_NOT_KNOWN && !strcmp(r.why, "boot data not collected"), "no status.txt: \"%s\"", r.why);
    fx_free(&x);
    fx_load(&x, "clean_poweroff_plasma");
    fx_set(&x.markers, NULL);
    fx_run(&x, &r);
    CHECK(r.cls == BE_NOT_KNOWN && !strcmp(r.why, "boot data not collected"), "no prev-markers.json: \"%s\"", r.why);
    fx_set(&x.markers, "");
    fx_set(&x.list, NULL);
    fx_run(&x, &r);
    CHECK(r.cls == BE_NOT_KNOWN && !strcmp(r.why, "boot data not collected"), "no list.txt: \"%s\"", r.why);
    fx_free(&x);
    fx_load(&x, "clean_poweroff_plasma");
    fx_set(&x.status, "list.txt failed 1\nprev-markers.json ok\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_NOT_KNOWN && !strcmp(r.why, "journal not readable"), "list.txt failed: \"%s\"", r.why);
    fx_free(&x);
    {
        be_input in;
        memset(&in, 0, sizeof in);
        CHECK(be_classify(&in, &r) == 0 && r.cls == BE_NOT_KNOWN && !strcmp(r.why, "boot data not collected"), "all NULL: \"%s\"", r.why);
        CHECK(be_classify(NULL, &r) == 0 && r.cls == BE_NOT_KNOWN, "NULL input: not known");
        CHECK(be_classify(&in, NULL) == -1, "NULL result: -1");
    }
}

/* ruling T12-a: a stop-job timeout on a PC whose shutdowns never logged completion lines is not "unfinished"; the boot goes
   on down the list and ends clean, less certain, the unit kept in detail */
static void t_be_habit0_hang(void)
{
    fx x;
    be_result r;
    fx_load(&x, "clean_notice_level");
    fx_add(&x.markers, JL(T_E5, "\"MESSAGE_ID\":\"d9b373ed55a64feb8242e02dbe79a49c\",\"UNIT\":\"bootvine-kmscon.service\",\"UNIT_RESULT\":\"timeout\",\"MESSAGE\":\"bootvine-kmscon.service: Failed with result 'timeout'.\""));
    fx_run(&x, &r);
    CHECK(r.cls == BE_CLEAN && r.certain == 0, "habit 0 + hang: clean, less certain (got %s, %d)", be_class_key(r.cls), r.certain);
    CHECK(!strcmp(r.detail, "bootvine-kmscon.service") && !r.waiting[0], "habit 0 + hang: the unit in detail \"%s\", waiting \"%s\"", r.detail, r.waiting);
    /* ... and a GPU reset near the end decides it, as the list goes on */
    fx_add(&x.kernel, KL(T_E20, "amdgpu 0000:03:00.0: amdgpu: GPU reset begin!"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_GPU_RESET, "habit 0 + hang + GPU reset at the end: gpu-reset, got %s", be_class_key(r.cls));
    fx_free(&x);
}

static void t_be_habit1_order(void)
{
    fx x;
    be_result r;
    /* a hang (habit 1) comes before a GPU reset in the list */
    fx_load(&x, "unfinished_85s");
    fx_add(&x.kernel, KL(T_E20, "amdgpu 0000:03:00.0: amdgpu: ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_UNFINISHED && !strcmp(r.waiting, "bootvine-kmscon.service"), "hang beats a GPU reset, got %s", be_class_key(r.cls));
    fx_free(&x);
    /* no hang (habit 1): a GPU reset at the end comes first */
    fx_load(&x, "unfinished_frozen_pid1");
    fx_add(&x.kernel, KL(T_E20, "amdgpu 0000:03:00.0: amdgpu: MODE1 reset"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_GPU_RESET, "a GPU reset beats a silent unfinished shutdown, got %s", be_class_key(r.cls));
    fx_free(&x);
    /* a machine check at the end beats even a hang */
    fx_load(&x, "unfinished_85s");
    fx_set(&x.cur_kernel, "[    0.091234] x86/amd: Previous system reset reason [0x80000800]: a software sync flood event occurred\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_HWERR, "hardware error beats a hang, got %s", be_class_key(r.cls));
    fx_free(&x);
}

/* the chipset's reset reason alone never overrules a finished shutdown */
static void t_be_fch_fault_after_clean(void)
{
    fx x;
    be_result r;
    fx_load(&x, "clean_poweroff_plasma");
    fx_set(&x.cur_kernel, "[    0.091234] x86/amd: Previous system reset reason [0x08000800]: an uncorrected error caused a data fabric sync flood event\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_CLEAN && r.certain == 1 && r.fch == 0x08000800u, "sync-flood bit after a finished power off: clean, got %s", be_class_key(r.cls));
    fx_set(&x.cur_kernel, "[    0.091234] x86/amd: Previous system reset reason [0x02000000]: hardware watchdog timer expired\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_CLEAN && r.certain == 1, "watchdog bit after a finished power off: clean, got %s", be_class_key(r.cls));
    /* an uncorrected machine check at the end of a finished power off: still clean, and detail stays empty */
    fx_add(&x.kernel, KL(T_E5, "[Hardware Error]: Uncorrected, software containable error."));
    fx_add(&x.kernel, KL(T_E5, "[Hardware Error]: CPU:4 (19:61:2) MC3_STATUS[-|UE|MiscV|-|PCC|-|SyndV|-|-|-]: 0xb820000000010150"));
    fx_add(&x.kernel, KL(T_E5, "[Hardware Error]: Decode Unit Ext. Error Code: 1"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_CLEAN && r.certain == 1 && !r.detail[0], "MCE at the end of a finished power off: clean, detail \"%s\"", r.detail);
    fx_free(&x);
}

static void t_be_kernel_lines(void)
{
    fx x;
    be_result r;
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E5, "Oops: general protection fault, probably for non-canonical address 0xdead000000000100: 0000 [#1] SMP NOPTI"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_PANIC, "an Oops at the end: panic, got %s", be_class_key(r.cls));
    CHECK(r.event_us == E_US - 5000000, "Oops: event_us, got %lld", r.event_us);
    fx_free(&x);
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E600, "Oops: general protection fault, probably for non-canonical address 0xdead000000000100: 0000 [#1] SMP NOPTI"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "an Oops 10 minutes before the end: no shutdown, got %s", be_class_key(r.cls));
    fx_free(&x);
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E5, "Kernel panic - not syncing: Fatal exception"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_PANIC, "Kernel panic at the end: panic, got %s", be_class_key(r.cls));
    fx_free(&x);
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E5, "BUG: kernel NULL pointer dereference, address: 0000000000000008"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_PANIC, "BUG: at the end: panic, got %s", be_class_key(r.cls));
    fx_free(&x);
    /* a soft lockup's line says "BUG:" after "watchdog: ": a kernel-error line (4.3 final review, B4: the class stays, its
       sentence says "a kernel error (panic, Oops or BUG)"), which comes before the watchdog */
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E5, "watchdog: BUG: soft lockup - CPU#3 stuck for 22s! [kworker/3:1:123]"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_PANIC, "soft lockup at the end: the kernel-error class (BUG: after \"watchdog: \"), got %s", be_class_key(r.cls));
    fx_free(&x);
    /* B4: "BUG:" inside a word, or in the middle of a sentence, is no kernel error line */
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E5, "made_up_driver 0000:05:00.0: DEBUG: link state 3"));
    fx_add(&x.kernel, KL(T_E5, "made_up_driver: see the note on BUG: reports in the manual"));
    fx_add(&x.kernel, KL(T_E5, "DEBUG: made-up trace point"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "B4: DEBUG: and a BUG: in the middle of a line at the end: no shutdown, got %s", be_class_key(r.cls));
    fx_free(&x);
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E5, "BUG: workqueue lockup - pool cpus=3 node=0 flags=0x0 nice=0 stuck for 31s!"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_PANIC, "B4: BUG: at the start of a line: the kernel-error class, got %s", be_class_key(r.cls));
    fx_free(&x);
    /* the RCU stall check is not one of the plan's watchdog lines */
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E5, "rcu: INFO: rcu_preempt self-detected stall on CPU"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "an RCU stall at the end: no shutdown, got %s", be_class_key(r.cls));
    fx_free(&x);
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E5, "watchdog: CPU5: Watchdog detected hard LOCKUP on cpu 5"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_WATCHDOG && strstr(r.detail, "hard"), "hard lockup at the end: watchdog, got %s \"%s\"", be_class_key(r.cls), r.detail);
    fx_free(&x);
    /* watchdog words that are not a watchdog firing */
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E5, "watchdog: watchdog0: watchdog did not stop!"));
    fx_add(&x.kernel, KL(T_E5, "NMI watchdog: Enabled. Permanently consumes one hw-PMU counter."));
    fx_add(&x.kernel, KL(T_E5, "sp5100_tco: Using 0xfeb00000 for watchdog MMIO address"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "watchdog words that are not a firing: no shutdown, got %s", be_class_key(r.cls));
    fx_free(&x);
    /* a GPU line further back than BE_NEAR_END_S does not decide it; a corrected machine check at the end does not either */
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E400, "amdgpu 0000:03:00.0: amdgpu: GPU reset begin!"));
    fx_add(&x.kernel, KL(T_E5, "mce: [Hardware Error]: Machine check events logged"));
    fx_add(&x.kernel, KL(T_E5, "[Hardware Error]: Corrected error, no action required."));
    fx_add(&x.kernel, KL(T_E5, "[Hardware Error]: CPU:3 (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150"));
    fx_add(&x.kernel, KL(T_E5, "[Hardware Error]: Decode Unit Ext. Error Code: 1"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN && r.gpu_resets == 2 && r.mce_corr >= 1, "old GPU reset + corrected MCE: no shutdown (got %s, resets %d, corr %d)", be_class_key(r.cls), r.gpu_resets, r.mce_corr);
    fx_free(&x);
}

static void t_be_rasdaemon(void)
{
    fx x;
    be_result r;
    fx_load(&x, "no_shutdown");
    fx_set(&x.ras, JL(T_E5, "\"MESSAGE\":\"<...>-0 [004] 0.000000: mce_record: 2026-12-19 08:37:53 +0000 Unified Memory Controller (bank=18), status= bc00080001010135, Uncorrected error, cpu=4\""));
    fx_run(&x, &r);
    CHECK(r.cls == BE_HWERR && strstr(r.detail, "Unified Memory Controller"), "rasdaemon uncorrected at the end: hardware error, got %s \"%s\"", be_class_key(r.cls), r.detail);
    fx_set(&x.ras, JL(T_E5, "\"MESSAGE\":\"<...>-0 [004] 0.000000: mce_record: 2026-12-19 08:37:53 +0000 Unified Memory Controller (bank=18), status= 9c00080001010135, Corrected error, cpu=4\""));
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "rasdaemon corrected at the end: not a hardware error, got %s", be_class_key(r.cls));
    fx_set(&x.ras, JL(T_E5, "\"MESSAGE\":\"ras:mc_event event enabled\"") JL(T_E5, "\"MESSAGE\":\"mce:mce_record event enabled\"")
                   JL(T_E5, "\"MESSAGE\":\"ras:aer_event event enabled\"") JL(T_E5, "\"MESSAGE\":\"<...>-0 [004] 0.000000: mce_record: Unified Memory Controller (bank=18), status= bc00080001010135, cpu=4\""));
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "rasdaemon's start lines and a record that says neither: no shutdown, got %s", be_class_key(r.cls));
    fx_set(&x.ras, JL(T_E600, "\"MESSAGE\":\"<...>-0 [004] 0.000000: mce_record: 2026-12-19 08:27:58 +0000 Unified Memory Controller (bank=18), status= bc00080001010135, Uncorrected error, cpu=4\""));
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "rasdaemon uncorrected 10 minutes before the end: no shutdown, got %s", be_class_key(r.cls));
    fx_free(&x);
}

static void t_be_client(void)
{
    static const struct { const char *line, *want; } c[] = {
        { "reboot requested from client PID 77 ('a-very-long-name') (unit x).", "" },   /* 16 characters: not a comm */
        { "reboot requested from client PID 77 ('caf\xc3\xa9') (unit x).", "" },             /* not plain ASCII */
        { "reboot requested from client PID 77 ('') (unit x).", "" },
        { "reboot requested from client PID ('nopid') (unit x).", "" },
        { "poweroff requested from client PID 9 ('systemd-logind') (unit x).", "systemd-logind" },
        { "halt requested from client PID 12 ('it's') (unit x).", "it's" },
        { "kexec requested from client PID 12 ('systemctl') (unit x).", "systemctl" },
        /* 4.3 final review (B9): logind writes the same line for every action; only a shutdown's own names who ended the start-up */
        { "suspend requested from client PID 77 ('plasma-shutdown') (unit x).", "" },
        { "hibernate requested from client PID 77 ('systemctl') (unit x).", "" },
        { "suspend-then-hibernate requested from client PID 77 ('systemctl') (unit x).", "" },
        { "soft-reboot requested from client PID 77 ('systemctl') (unit x).", "" },
    };
    fx x;
    be_result r;
    for (size_t i = 0; i < sizeof c / sizeof *c; i++) {
        char line[400];
        fx_load(&x, "clean_notice_level");
        snprintf(line, sizeof line, JL(T_E20, "\"MESSAGE\":\"%s\""), c[i].line);
        fx_set(&x.logind, line);
        fx_run(&x, &r);
        CHECK(!strcmp(r.client, c[i].want), "client of \"%s\": \"%s\", want \"%s\"", c[i].line, r.client, c[i].want);
        fx_free(&x);
    }
}

static void t_be_tail_limit(void)
{
    fx x;
    be_result r;
    char line[400];
    fx_load(&x, "no_shutdown");
    fx_set(&x.tail, "");
    for (int i = 0; i < 30; i++) {
        snprintf(line, sizeof line, "{\"__REALTIME_TIMESTAMP\":\"%lld\",\"_BOOT_ID\":\"" PREVID "\",\"MESSAGE\":\"made-up warning %02d\",\"SYSLOG_IDENTIFIER\":\"%s\",\"PRIORITY\":\"4\"}\n",
                 E_US - 1000000LL * (60 - i), i, i % 5 == 4 ? "sysreport-search" : "made-up-daemon");
        fx_add(&x.tail, line);
        fx_add(&x.tail, "not json at all\n{\"MESSAGE\":\n");
    }
    fx_run(&x, &r);
    CHECK(r.ntail == 20, "tail: 20 lines kept of 24 (6 of SRS's own dropped), got %d", r.ntail);
    CHECK(r.ntail == 20 && strstr(r.tail[19], "warning 28") && strstr(r.tail[0], "warning 05") && !tail_has(&r, "warning 04"),
          "tail: the newest, oldest first: [0] \"%s\" [19] \"%s\"", r.tail[0], r.tail[19]);
    fx_free(&x);
}

/* 4.3 final review (X7, X8): a tail line is cut at a space, so an identifier at the cut is never left as a fragment (the
   redaction only knows whole ones); a long escaped unit name keeps its whole name, so the UUID in it can be masked */
#define T_UUID "1a2b3c4d-5e6f-4a1b-8c9d-0123456789ab"   /* made up */
#define T_LUKS "systemd-cryptsetup@luks\\x2d1a2b3c4d\\x2d5e6f\\x2d4a1b\\x2d8c9d\\x2d0123456789ab.service"   /* as tj_text gives it */
static void t_be_tail_cut(void)
{
    fx x;
    be_result r;
    char line[1200], msg[400];
    size_t o = 0, lim = sizeof r.tail[0] - 1;
    fx_load(&x, "no_shutdown");
    fx_set(&x.tail, "");
    /* "made-up-daemon: " and words up to the byte where a UUID then straddles the limit (20 of its 36 characters fit) */
    o = (size_t)snprintf(msg, sizeof msg, "resume device");
    while (strlen("made-up-daemon: ") + o + 1 + strlen("UUID=") + 20 < lim) o += (size_t)snprintf(msg + o, sizeof msg - o, " w");
    snprintf(msg + o, sizeof msg - o, " UUID=" T_UUID " did not show up in time");
    snprintf(line, sizeof line, "{\"__REALTIME_TIMESTAMP\":\"%lld\",\"_BOOT_ID\":\"" PREVID "\",\"MESSAGE\":\"%s\",\"SYSLOG_IDENTIFIER\":\"made-up-daemon\",\"PRIORITY\":\"3\"}\n",
             E_US - 30000000LL, msg);
    fx_add(&x.tail, line);
    /* a short line is not touched; a unit name longer than 63 characters stays whole (journal JSON doubles the backslash) */
    snprintf(line, sizeof line, "{\"__REALTIME_TIMESTAMP\":\"%lld\",\"_BOOT_ID\":\"" PREVID "\",\"MESSAGE\":\"short warning, whole\",\"SYSLOG_IDENTIFIER\":\"made-up-daemon\",\"PRIORITY\":\"4\"}\n",
             E_US - 20000000LL);
    fx_add(&x.tail, line);
    snprintf(line, sizeof line, "{\"__REALTIME_TIMESTAMP\":\"%lld\",\"_BOOT_ID\":\"" PREVID "\",\"MESSAGE\":\"Failed with result 'timeout'.\","
             "\"_SYSTEMD_UNIT\":\"systemd-cryptsetup@luks\\\\x2d1a2b3c4d\\\\x2d5e6f\\\\x2d4a1b\\\\x2d8c9d\\\\x2d0123456789ab.service\",\"PRIORITY\":\"3\"}\n", E_US - 10000000LL);
    fx_add(&x.tail, line);
    fx_run(&x, &r);
    CHECK(r.ntail == 3, "tail cut: three lines, got %d", r.ntail);
    if (r.ntail == 3) {
        size_t l = strlen(r.tail[0]);
        CHECK(!strstr(r.tail[0], "1a2b3c4d") && !strstr(r.tail[0], "UUID="), "a line cut inside a UUID keeps no part of it (got ... \"%s\")", l > 40 ? r.tail[0] + l - 40 : r.tail[0]);
        CHECK(l > 150 && l <= lim && !strcmp(r.tail[0] + l - 4, " w w") && !strncmp(r.tail[0], "made-up-daemon: resume device w w", 33),
              "  ... it ends at the last whole word before the limit (%zu bytes, ends \"%s\")", l, l > 8 ? r.tail[0] + l - 8 : r.tail[0]);
        CHECK(!strcmp(r.tail[1], "made-up-daemon: short warning, whole"), "a short line is kept as it is (got \"%s\")", r.tail[1]);
        CHECK(!strcmp(r.tail[2], T_LUKS ": Failed with result 'timeout'."), "a long escaped unit name is whole (got \"%s\")", r.tail[2]);
    }
    fx_free(&x);
}

/* a file whose last line ends "\r" with no "\n" (each line's "\r" is cut; the reading ends) */
static void t_be_crlf(void)
{
    fx x;
    be_result r;
    fx_load(&x, "clean_notice_level");
    fx_set(&x.status, "list.txt ok\r\nprev-markers.json ok\r");
    fx_set(&x.habit, "boot -2 completion 1 request 1\r");
    fx_run(&x, &r);
    CHECK(r.cls == BE_UNFINISHED && !r.waiting[0], "CR line ends: read (habit 1: unfinished), got %s", be_class_key(r.cls));
    fx_free(&x);
}

static void t_be_broken_json(void)
{
    fx x;
    be_result r;
    fx_load(&x, "unfinished_85s");
    fx_add(&x.markers, "{\"broken\n\n{}\n[1,2]\n\"x\"\n{\"__REALTIME_TIMESTAMP\":\"abc\",\"_BOOT_ID\":7}\n");
    fx_add(&x.kernel, "{\n{\"MESSAGE\":[1,2,3]}\n");
    fx_add(&x.logind, "}{\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_UNFINISHED && !strcmp(r.waiting, "bootvine-kmscon.service"), "broken JSON lines are skipped, got %s", be_class_key(r.cls));
    fx_free(&x);
}

/* a start-up shorter than 5 minutes that just stops: the initrd's "Journal stopped" (srs-root's markers query has no
   "Journal started" lines to tell it from an end) never makes it a finished shutdown */
static void t_be_short_crash(void)
{
    fx x;
    be_result r;
    fx_load(&x, "no_shutdown");
    fx_set(&x.list, "IDX BOOT ID                          FIRST ENTRY                 LAST ENTRY\n"
                    " -1 " PREVID " Sat 2026-12-19 08:34:58 UTC Sat 2026-12-19 08:37:58 UTC\n"
                    "  0 9a8b7c6d5e4f30211203f4e5d6c7b8a9 Sat 2026-12-19 08:39:10 UTC Sat 2026-12-19 08:50:00 UTC\n");
    fx_set(&x.markers, JL("1797669303000000", "\"MESSAGE_ID\":\"d93fb3c9c24d451a97cea615ce59c00b\",\"MESSAGE\":\"Journal stopped\""));
    fx_set(&x.kernel, "");
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "a 3-minute start-up with the initrd's Journal stopped: no shutdown, got %s certain %d", be_class_key(r.cls), r.certain);
    /* with "Journal started" lines in the data, rh_classify's rule decides: a stop with no start after it ends the start-up */
    fx_set(&x.markers, JL("1797669300000000", "\"MESSAGE_ID\":\"f77379a8490b408bbe5f6940505a777b\",\"MESSAGE\":\"Journal started\"")
                       JL("1797669303000000", "\"MESSAGE_ID\":\"d93fb3c9c24d451a97cea615ce59c00b\",\"MESSAGE\":\"Journal stopped\"")
                       JL("1797669304000000", "\"MESSAGE_ID\":\"f77379a8490b408bbe5f6940505a777b\",\"MESSAGE\":\"Journal started\""));
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "... the initrd's stop followed by a start: no shutdown, got %s", be_class_key(r.cls));
    fx_set(&x.markers, JL("1797669300000000", "\"MESSAGE_ID\":\"f77379a8490b408bbe5f6940505a777b\",\"MESSAGE\":\"Journal started\"")
                       JL("1797669477000000", "\"MESSAGE_ID\":\"d93fb3c9c24d451a97cea615ce59c00b\",\"MESSAGE\":\"Journal stopped\""));
    fx_run(&x, &r);
    CHECK(r.cls == BE_CLEAN && r.certain == 1 && r.kind == RH_CLEAN, "... a last stop with no start after it: clean, certain, got %s %d", be_class_key(r.cls), r.certain);
    fx_free(&x);
}

/* a shutdown line and the log going on longer than RH_BEGAN_SECS: decided like any shutdown line (here: no completion, habit 0) */
static void t_be_began(void)
{
    fx x;
    be_result r;
    fx_load(&x, "no_shutdown");
    fx_add(&x.markers, JL(T_E600, "\"MESSAGE_ID\":\"98268866d1d54a499c4e98921d93bc40\",\"MESSAGE\":\"System is powering down.\""));
    fx_run(&x, &r);
    CHECK(r.cls == BE_CLEAN && r.certain == 0 && r.kind == RH_POWEROFF, "log ran on after the shutdown line: clean, less certain (got %s %d)", be_class_key(r.cls), r.certain);
    fx_set(&x.habit, "boot -2 completion 1 request 1\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_UNFINISHED, "... with completions the PC's habit: unfinished, got %s", be_class_key(r.cls));
    fx_free(&x);
}

/* ---- Task 13: be_from_root (srs-root's files), be_from_live (the stand-in journalctl), be_sentence ---- */

#define CUR_ID   "9a8b7c6d5e4f30211203f4e5d6c7b8a9"   /* the fixtures' this start-up (boot.txt; made up) */
#define DAY0     1797638400LL                        /* Sat 2026-12-19 00:00:00 UTC (the fixtures' day) */
#define AT(h, m, s) ((DAY0 + (h) * 3600LL + (m) * 60LL + (s)) * 1000000LL)

static const char *const fx_cases[] = { "clean_poweroff_plasma", "clean_notice_level", "clean_after_gpu_reset", "unfinished_85s",
    "unfinished_after_unmount", "unfinished_frozen_pid1", "panic_pstore", "hwerr_mce", "hwerr_fch_sync_flood", "gpu_reset_end", "watchdog_fch",
    "no_shutdown", "no_previous_boot", "journal_unreadable", "fch_noise_clean" };

static void set_now(long long s)   /* be_sentence's "today" (SRS_TESTING only) */
{
    char b[32];
    snprintf(b, sizeof b, "%lld", s);
    setenv("SRS_TEST_BOOTEND_NOW", b, 1);
}

static void sentence_is(const be_result *r, const char *want, const char *what)
{
    char s[600];
    memset(s, 'x', sizeof s);
    be_sentence(r, s, sizeof s);
    CHECK(!strcmp(s, want), "%s: sentence\n    got  \"%s\"\n    want \"%s\"", what, s, want);
}

/* a be_result for a sentence: class, kind, client, times as given, the rest empty */
static be_result mk(int cls, int certain, int kind, const char *client, long long event_us, long long last_us)
{
    be_result r;
    memset(&r, 0, sizeof r);
    r.cls = cls; r.certain = certain; r.kind = kind; r.event_us = event_us; r.last_us = last_us;
    snprintf(r.client, sizeof r.client, "%s", client ? client : "");
    return r;
}

/* 4.3 final review (B3): a pstore record decides only near the end of the start-up; systemd-pstore's saved copies count */
static void t_be_pstore_near_end(void)
{
    fx x;
    be_result r;
    fx_load(&x, "no_shutdown");
    fx_set(&x.pstore, "dmesg-efi-179762000001001 9120 1797620000\n");   /* an Oops 13 hours before the end; the PC ran on */
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN && r.pstore == 1, "B3: a record from hours before the end: no shutdown, the record still counted for the page (got %s, %d)", be_class_key(r.cls), r.pstore);
    fx_set(&x.pstore, "dmesg-efi-179766948801001 9120 1797669488\n");   /* 10 s after the last journal line (the journal was not flushed) */
    fx_run(&x, &r);
    CHECK(r.cls == BE_PANIC && r.event_us == 1797669488000000LL, "B3: a record 10 s after the last entry: kernel error, its time (got %s, %lld)", be_class_key(r.cls), r.event_us);
    fx_set(&x.pstore, "1797669476/dmesg.txt 9120 1797669555 var\n");   /* saved by systemd-pstore 5 s into this start-up */
    fx_run(&x, &r);
    CHECK(r.cls == BE_PANIC && r.pstore == 1, "B3: a /var/lib/systemd/pstore record saved in this start-up's first minutes: kernel error (got %s, pstore %d)", be_class_key(r.cls), r.pstore);
    CHECK(r.event_us == 0, "  ... its time is when it was saved, not when the kernel wrote it: no event time (got %lld)", r.event_us);
    fx_set(&x.pstore, "1797669476/dmesg.txt 9120 1797673150 var\n");   /* saved an hour into this start-up: not this ending's */
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "B3: a saved record from an hour into this start-up: no shutdown (got %s)", be_class_key(r.cls));
    /* 4.3 re-review (N1): the newest records are the ones kept - a folder of saved records only grows, and the new crash's
       record is listed after 40 older ones (dated folder names sort oldest first) */
    {
        char many[8192];
        size_t u = 0;
        for (int i = 0; i < 40; i++) u += (size_t)snprintf(many + u, sizeof many - u, "17650000%02d/dmesg.txt 9120 %d var\n", i, 1765000000 + i);
        snprintf(many + u, sizeof many - u, "1797669476/dmesg.txt 9120 1797669555 var\n");
        fx_set(&x.pstore, many);
        fx_run(&x, &r);
        CHECK(r.cls == BE_PANIC && r.pstore == 1, "N1: 40 older saved records listed before the new one: still kernel error (got %s, pstore %d)", be_class_key(r.cls), r.pstore);
        u = 0;   /* exactly the cap: 31 older ones and the new one */
        for (int i = 0; i < RH_MAX_PSTORE - 1; i++) u += (size_t)snprintf(many + u, sizeof many - u, "17650000%02d/dmesg.txt 9120 %d var\n", i, 1765000000 + i);
        snprintf(many + u, sizeof many - u, "1797669476/dmesg.txt 9120 1797669555 var\n");
        fx_set(&x.pstore, many);
        fx_run(&x, &r);
        CHECK(r.cls == BE_PANIC && r.pstore == 1, "N1: exactly %d records, the new one last: kernel error (got %s, pstore %d)", RH_MAX_PSTORE, be_class_key(r.cls), r.pstore);
    }
    fx_free(&x);
    /* a finished shutdown stays clean whatever pstore holds */
    fx_load(&x, "clean_poweroff_plasma");
    fx_set(&x.pstore, "1797669476/dmesg.txt 9120 1797669555 var\ndmesg-efi-179766947601001 17853 1797669476\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_CLEAN && r.certain == 1, "B3: records after a finished power off: clean (got %s)", be_class_key(r.cls));
    fx_free(&x);
}

/* 4.3 final review (B5): the kind of a shutdown line is kept for every class, so the sentence can say whether one was recorded */
static void t_be_kind_kept(void)
{
    fx x;
    be_result r;
    set_now(DAY0 + 12 * 3600);
    fx_load(&x, "clean_notice_level");
    fx_add(&x.kernel, KL(T_E20, "amdgpu 0000:03:00.0: amdgpu: GPU reset begin!"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_GPU_RESET && r.kind == RH_RESTART, "B5: a GPU reset, then a restart was asked for: the kind is kept (got %s, kind %d)", be_class_key(r.cls), r.kind);
    sentence_is(&r, "The graphics card reset at 08:37; settings on the card may be back to defaults.", "B5: GPU reset before a recorded shutdown");
    fx_free(&x);
    r = *run_case("gpu_reset_end");
    CHECK(r.kind == 0, "B5: gpu_reset_end has no shutdown line: kind 0 (got %d)", r.kind);
    {
        char s[600];
        be_sentence(&r, s, sizeof s);
        CHECK(strstr(s, "The graphics card reset at 08:37; settings on the card may be back to defaults. No shutdown was recorded after it (last entry 08:37:58).") == s,
              "B5: gpu_reset_end says the log then stopped (got \"%s\")", s);
    }
}

/* 4.3 final review (B14): a PC whose journal stores no shutdown line at all (MaxLevelStore=warning): the class stays, the
   sentence says so, and it does not notify at every login */
static void t_be_never_records(void)
{
    fx x;
    be_result r;
    set_now(DAY0 + 12 * 3600);
    fx_load(&x, "no_shutdown");
    fx_set(&x.habit, "boot -2 completion 0 request 0\nboot -3 completion 0 request 0\nboot -4 completion 0 request 0\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_NO_SHUTDOWN, "B14: no shutdown line in the last three start-ups either: the class stays (got %s)", be_class_key(r.cls));
    CHECK(be_notifies(&r, 0) == 0 && be_notifies(&r, 1) == 0, "B14: ... and it does not notify");
    sentence_is(&r, "The PC lost power or froze: no shutdown was recorded (last entry 08:37:58). A power cut, a tripped breaker, a freeze "
                    "or a hard reset look the same from here. This PC's journal recorded no shutdown for the last 3 start-ups either, so "
                    "it may not record them at all.", "B14: the added words");
    fx_set(&x.habit, "boot -2 completion 0 request 0\nboot -3 completion 0 request 0\nboot -4 completion 0 request 0\nboot -5 completion 0 request 0\nboot -6 completion 0 request 0\n");
    fx_run(&x, &r);
    {
        char s[600];
        be_sentence(&r, s, sizeof s);
        CHECK(be_notifies(&r, 0) == 0 && strstr(s, "for the last 5 start-ups either"), "B14: five such start-ups: no notification, \"the last 5\" (got \"%s\")", s);
    }
    fx_set(&x.habit, "boot -2 completion 0 request 0\nboot -3 completion 0 request 0\n");
    fx_run(&x, &r);
    CHECK(be_notifies(&r, 0) == 1, "B14: only two earlier start-ups listed: it notifies");
    sentence_is(&r, "The PC lost power or froze: no shutdown was recorded (last entry 08:37:58). A power cut, a tripped breaker, a freeze "
                    "or a hard reset look the same from here.", "B14: two start-ups: no added words");
    fx_set(&x.habit, "boot -2 completion 0 request 0\nboot -3 completion 0 request 1\nboot -4 completion 0 request 0\nboot -5 completion 0 request 0\n");
    fx_run(&x, &r);
    CHECK(be_notifies(&r, 0) == 1, "B14: one of them has a shutdown line: this PC records them, it notifies");
    fx_free(&x);
    /* another class is not touched by it */
    fx_load(&x, "gpu_reset_end");
    fx_set(&x.habit, "boot -2 completion 0 request 0\nboot -3 completion 0 request 0\nboot -4 completion 0 request 0\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_GPU_RESET && be_notifies(&r, 0) == 1, "B14: a GPU reset still notifies (got %s)", be_class_key(r.cls));
    fx_free(&x);
}

/* 4.3 final review (the unit buffers): a unit name is kept whole (255 characters at most), so the UUID in an escaped one is
   never left as a fragment the redaction cannot know */
#define T_RESUME "systemd-hibernate-resume@dev-disk-by\\\\x2duuid-1a2b3c4d\\\\x2d5e6f\\\\x2d4a1b\\\\x2d8c9d\\\\x2d0123456789ab.service"   /* as the journal's JSON has it (made up) */
#define T_RESUME_UNIT "systemd-hibernate-resume@dev-disk-by\\x2duuid-1a2b3c4d\\x2d5e6f\\x2d4a1b\\x2d8c9d\\x2d0123456789ab.service"   /* the unit name */
static void t_be_long_unit(void)
{
    fx x;
    be_result r;
    const char *want = T_RESUME_UNIT;
    char s[900];
    CHECK(strlen(want) > 95, "the made-up unit name is longer than the old 95-character limit (%zu)", strlen(want));
    set_now(DAY0 + 12 * 3600);
    fx_load(&x, "unfinished_85s");
    fx_set(&x.markers, JL("1797669390000000", "\"MESSAGE_ID\":\"98268866d1d54a499c4e98921d93bc40\",\"MESSAGE\":\"System is rebooting.\"")
                       JL("1797669473000000", "\"MESSAGE_ID\":\"d9b373ed55a64feb8242e02dbe79a49c\",\"UNIT\":\"" T_RESUME "\",\"UNIT_RESULT\":\"timeout\",\"MESSAGE\":\"Failed with result 'timeout'.\""));
    fx_run(&x, &r);
    CHECK(r.cls == BE_UNFINISHED && !strcmp(r.waiting, want), "long unit: waiting holds the whole name (got \"%s\")", r.waiting);
    be_sentence(&r, s, sizeof s);
    CHECK(strstr(s, want) != NULL, "long unit: the sentence has the whole name (got \"%s\")", s);
    fx_set(&x.habit, "boot -2 completion 0 request 1\n");
    fx_run(&x, &r);
    CHECK(r.cls == BE_CLEAN && r.certain == 0 && !strcmp(r.detail, want), "long unit, habit 0: detail holds the whole name (got \"%s\")", r.detail);
    be_sentence(&r, s, sizeof s);
    CHECK(strstr(s, want) != NULL, "long unit, habit 0: the sentence has the whole name (got \"%s\")", s);
    fx_free(&x);
}

/* 4.3 final review (B7): the fixture's unmount line is a real completion line; without the later timeout it reads clean, certain */
static void t_be_after_unmount_shape(void)
{
    fx x;
    be_result r;
    char *p, *nl;
    fx_load(&x, "unfinished_after_unmount");
    CHECK(x.markers && strstr(x.markers, "\"MESSAGE_ID\":\"9d1aaa27d60140bd96365438aad20286\""), "B7: the fixture's unmount line has systemd's own MESSAGE_ID");
    if (x.markers && (p = strstr(x.markers, "\"MESSAGE_ID\":\"d9b373ed55a64feb8242e02dbe79a49c\""))) {   /* cut the timeout line out */
        while (p > x.markers && p[-1] != '\n') p--;
        nl = strchr(p, '\n');
        memmove(p, nl ? nl + 1 : p + strlen(p), nl ? strlen(nl + 1) + 1 : 1);
    }
    fx_run(&x, &r);
    CHECK(r.cls == BE_CLEAN && r.certain == 1 && r.kind == RH_RESTART, "B7: the unmount at the shutdown line, no timeout after it: clean, certain (got %s, %d)", be_class_key(r.cls), r.certain);
    fx_free(&x);
}

/* 4.3 final review (B10): the weekday is English in every program, whatever LC_TIME says */
#include <locale.h>
static void t_sentence_weekday_locale(void)
{
    be_result r;
    const char *got = setlocale(LC_ALL, "de_DE.UTF-8");
    if (!got) got = setlocale(LC_ALL, "de_DE.utf8");
    if (!got) got = setlocale(LC_ALL, "fr_FR.UTF-8");
    if (!got) { printf("note: no de_DE / fr_FR locale here: the weekday is checked in the C locale only\n"); }
    set_now(DAY0 + 3 * 86400 + 12 * 3600);
    r = mk(BE_CLEAN, 1, RH_POWEROFF, "plasma-shutdown", AT(8, 37, 56), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally: Plasma's Shut Down at Sat 08:37.", "B10: the weekday under a non-English LC_TIME");
    r = mk(BE_NO_SHUTDOWN, 0, 0, "", 0, AT(14, 49, 8));
    sentence_is(&r, "The PC lost power or froze: no shutdown was recorded (last entry Sat 14:49:08). A power cut, a tripped breaker, a "
                    "freeze or a hard reset look the same from here.", "B10: the last entry's weekday too");
    setlocale(LC_ALL, "C");
    set_now(DAY0 + 12 * 3600);
}

static void t_be_notifies(void)
{
    be_result r;
    memset(&r, 0, sizeof r);
    for (int c = 0; c < BE_N; c++) {
        r.cls = c;
        int want0 = c >= BE_UNFINISHED && c <= BE_NO_SHUTDOWN, want1 = want0 || c == BE_CLEAN;
        CHECK(be_notifies(&r, 0) == want0 && be_notifies(&r, 1) == want1, "be_notifies(%s): %d %d", be_class_key(c), be_notifies(&r, 0), be_notifies(&r, 1));
    }
    r.cls = BE_N; CHECK(be_notifies(&r, 1) == 0, "be_notifies(out of range) = 0");
    r.cls = -1; CHECK(be_notifies(&r, 1) == 0, "be_notifies(-1) = 0");
    CHECK(be_notifies(NULL, 1) == 0, "be_notifies(NULL) = 0");
}

static void t_sentence_each_class(void)
{
    be_result r;
    set_now(DAY0 + 12 * 3600);   /* noon the same day: "%H:%M" */
    r = mk(BE_CLEAN, 1, RH_POWEROFF, "plasma-shutdown", AT(8, 37, 56), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally: Plasma's Shut Down at 08:37.", "clean, Plasma power off (the plan's)");
    r = mk(BE_CLEAN, 0, RH_POWEROFF, "", AT(8, 37, 0), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally at 08:37 (no 'finished' line was logged).", "clean, less certain");
    r = mk(BE_UNFINISHED, 0, RH_RESTART, "plasma-shutdown", AT(8, 37, 10), AT(8, 39, 2));
    snprintf(r.waiting, sizeof r.waiting, "bootvine-kmscon.service");
    sentence_is(&r, "The last shutdown started at 08:37 but did not finish: the last thing it was waiting for was bootvine-kmscon.service (last entry 08:39:02).", "unfinished, a unit (R2)");
    r = mk(BE_UNFINISHED, 0, RH_RESTART, "", AT(8, 37, 10), AT(8, 39, 2));
    sentence_is(&r, "The last shutdown started at 08:37 but did not finish: the PC froze while shutting down (last entry 08:39:02).", "unfinished, no unit (R2)");
    r = mk(BE_PANIC, 0, 0, "", AT(8, 37, 40), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended after a kernel error (panic, Oops or BUG) at 08:37. No shutdown was recorded after it (last entry 08:37:58).", "kernel error (B4), no shutdown line (B5)");
    r.kind = RH_RESTART;
    sentence_is(&r, "The last start-up ended after a kernel error (panic, Oops or BUG) at 08:37.", "kernel error after a shutdown line: no added sentence");
    r = mk(BE_HWERR, 0, 0, "", AT(8, 37, 46), AT(8, 37, 58));
    snprintf(r.detail, sizeof r.detail, "uncorrected machine check, bank 5, core 3");
    sentence_is(&r, "The last start-up ended with a hardware error: uncorrected machine check, bank 5, core 3. No shutdown was recorded after it (last entry 08:37:58).", "hardware error (B5)");
    r = mk(BE_GPU_RESET, 0, 0, "", AT(9, 31, 5), AT(9, 33, 0));
    snprintf(r.detail, sizeof r.detail, "0000:03:00.0");
    sentence_is(&r, "The graphics card reset at 09:31; settings on the card may be back to defaults. No shutdown was recorded after it (last entry 09:33:00).", "GPU reset (B5: the log then stopped)");
    r.kind = RH_POWEROFF;
    sentence_is(&r, "The graphics card reset at 09:31; settings on the card may be back to defaults.", "GPU reset, then a shutdown line: no added sentence");
    r = mk(BE_WATCHDOG, 0, 0, "", 0, AT(8, 37, 58));
    snprintf(r.detail, sizeof r.detail, "the chipset's hardware watchdog timer");
    sentence_is(&r, "The last start-up ended after a watchdog fired (the chipset's hardware watchdog timer). No shutdown was recorded after it (last entry 08:37:58).", "watchdog, the chipset's (B5)");
    r = mk(BE_WATCHDOG, 0, 0, "", AT(8, 37, 50), AT(8, 37, 58));
    snprintf(r.detail, sizeof r.detail, "the kernel's hard-lockup watchdog");
    sentence_is(&r, "The last start-up ended after a watchdog fired at 08:37 (the kernel's hard-lockup watchdog). No shutdown was recorded after it (last entry 08:37:58).", "watchdog, the kernel's, with its time (B5)");
    r = mk(BE_WATCHDOG, 0, 0, "", 0, 0);
    sentence_is(&r, "The last start-up ended after a watchdog fired. No shutdown was recorded after it.", "watchdog, nothing known");
    set_now(DAY0 + 23 * 3600);   /* (the last entry 14:49:08, later than noon) */
    r = mk(BE_NO_SHUTDOWN, 0, 0, "", 0, AT(14, 49, 8));
    sentence_is(&r, "The PC lost power or froze: no shutdown was recorded (last entry 14:49:08). A power cut, a tripped breaker, a freeze "
                    "or a hard reset look the same from here.", "no shutdown (spec 6: never says which)");
    set_now(DAY0 + 12 * 3600);
    r = mk(BE_NOT_KNOWN, 0, 0, "", 0, 0);
    snprintf(r.why, sizeof r.why, "your account cannot read the system journal");
    sentence_is(&r, "How the last start-up ended is not known: your account cannot read the system journal.", "not known");
}

static void t_sentence_clients(void)   /* R4: the client's words follow the kind */
{
    be_result r;
    set_now(DAY0 + 12 * 3600);
    r = mk(BE_CLEAN, 1, RH_RESTART, "plasma-shutdown", AT(8, 37, 0), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally: Plasma's Restart at 08:37.", "Plasma restart");
    r.kind = RH_KEXEC;
    sentence_is(&r, "The last start-up ended normally: Plasma's Restart at 08:37.", "Plasma kexec = a restart");
    r.kind = RH_HALT;
    sentence_is(&r, "The last start-up ended normally: Plasma's Shut Down at 08:37.", "Plasma halt = Shut Down");
    r.kind = RH_CLEAN;
    sentence_is(&r, "The last start-up ended normally: Plasma's Shut Down at 08:37.", "Plasma, plain shutdown = Shut Down");
    r = mk(BE_CLEAN, 1, RH_POWEROFF, "gnome-session-b", AT(8, 37, 0), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally: GNOME's Power Off at 08:37.", "GNOME power off");
    r.kind = RH_RESTART;
    sentence_is(&r, "The last start-up ended normally: GNOME's Restart at 08:37.", "GNOME restart");
    r = mk(BE_CLEAN, 1, RH_RESTART, "systemctl", AT(8, 37, 0), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally: systemctl at 08:37.", "systemctl");
    r = mk(BE_CLEAN, 1, RH_POWEROFF, "shutdown", AT(8, 37, 0), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally: a program (shutdown) at 08:37.", "another program");
    r = mk(BE_CLEAN, 1, RH_POWEROFF, "", AT(8, 37, 0), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally at 08:37.", "no client: the 'ended normally at' form");
    /* less certain: the client is not named (the plan's sentence), the timed-out unit is (R3) */
    r = mk(BE_CLEAN, 0, RH_POWEROFF, "plasma-shutdown", AT(8, 37, 0), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally at 08:37 (no 'finished' line was logged).", "less certain with a client");
    snprintf(r.detail, sizeof r.detail, "scx_loader.service");
    sentence_is(&r, "The last start-up ended normally at 08:37 (no 'finished' line was logged; a stop job timed out: scx_loader.service).", "less certain, a timed-out unit (R3)");
}

static void t_sentence_edges(void)
{
    be_result r;
    char s[600], tiny[4];
    /* another day: "%a %H:%M", and the last entry "%a %H:%M:%S" */
    set_now(DAY0 + 3 * 86400 + 12 * 3600);
    r = mk(BE_CLEAN, 1, RH_POWEROFF, "plasma-shutdown", AT(8, 37, 56), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally: Plasma's Shut Down at Sat 08:37.", "another day: the weekday");
    r = mk(BE_NO_SHUTDOWN, 0, 0, "", 0, AT(14, 49, 8));
    sentence_is(&r, "The PC lost power or froze: no shutdown was recorded (last entry Sat 14:49:08). A power cut, a tripped breaker, a "
                    "freeze or a hard reset look the same from here.", "no shutdown, another day");
    r = mk(BE_UNFINISHED, 0, RH_RESTART, "", AT(8, 37, 10), AT(8, 39, 2));
    sentence_is(&r, "The last shutdown started at Sat 08:37 but did not finish: the PC froze while shutting down (last entry Sat 08:39:02).", "unfinished, another day");
    set_now(DAY0 + 12 * 3600);
    /* no time known: never 1970 */
    r = mk(BE_PANIC, 0, 0, "", 0, 0);
    sentence_is(&r, "The last start-up ended after a kernel error (panic, Oops or BUG). No shutdown was recorded after it.", "kernel error, no time");
    r = mk(BE_PANIC, 0, 0, "", 0, AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended after a kernel error (panic, Oops or BUG) at 08:37. No shutdown was recorded after it (last entry 08:37:58).", "kernel error, a pstore record with no time: the last entry");
    r = mk(BE_GPU_RESET, 0, 0, "", 0, 0);
    sentence_is(&r, "The graphics card reset; settings on the card may be back to defaults. No shutdown was recorded after it.", "GPU, no time");
    r = mk(BE_NO_SHUTDOWN, 0, 0, "", 0, 0);
    sentence_is(&r, "The PC lost power or froze: no shutdown was recorded. A power cut, a tripped breaker, a freeze or a hard reset "
                    "look the same from here.", "no shutdown, no last entry");
    r = mk(BE_UNFINISHED, 0, RH_RESTART, "", 0, 0);
    snprintf(r.waiting, sizeof r.waiting, "x.service");
    sentence_is(&r, "The last shutdown did not finish: the last thing it was waiting for was x.service.", "unfinished, no times");
    r = mk(BE_HWERR, 0, 0, "", 0, 0);
    sentence_is(&r, "The last start-up ended with a hardware error. No shutdown was recorded after it.", "hardware error, no detail");
    snprintf(r.detail, sizeof r.detail, "data fabric sync flood event.");
    sentence_is(&r, "The last start-up ended with a hardware error: data fabric sync flood event. No shutdown was recorded after it.", "hardware error: one full stop");
    /* journal text is untrusted: control characters become spaces */
    snprintf(r.detail, sizeof r.detail, "bad\nline\tend\x1b[31m");
    sentence_is(&r, "The last start-up ended with a hardware error: bad line end [31m. No shutdown was recorded after it.", "control characters in detail");
    r = mk(BE_UNFINISHED, 0, RH_RESTART, "", AT(8, 37, 10), AT(8, 39, 2));
    snprintf(r.waiting, sizeof r.waiting, "x\r.service");
    sentence_is(&r, "The last shutdown started at 08:37 but did not finish: the last thing it was waiting for was x .service (last entry 08:39:02).", "control characters in waiting");
    r = mk(BE_CLEAN, 1, RH_POWEROFF, "a\x01" "b", AT(8, 37, 0), AT(8, 37, 58));
    sentence_is(&r, "The last start-up ended normally: a program (a b) at 08:37.", "control characters in the client");
    r = mk(BE_NOT_KNOWN, 0, 0, "", 0, 0);
    sentence_is(&r, "How the last start-up ended is not known.", "not known, no why");
    r.cls = BE_N;
    sentence_is(&r, "How the last start-up ended is not known.", "a class out of range");
    sentence_is(NULL, "How the last start-up ended is not known.", "NULL result");
    be_sentence(&r, NULL, 10);   /* (no crash) */
    memset(tiny, 'x', sizeof tiny);
    be_sentence(&r, tiny, 1);
    CHECK(tiny[0] == 0 && tiny[1] == 'x', "n = 1: an empty string, nothing written past it");
    be_sentence(&r, tiny, sizeof tiny);
    CHECK(strlen(tiny) == 3 && !strncmp(tiny, "How", 3), "a short buffer: cut, NUL-terminated (got \"%s\")", tiny);
    memset(s, 0, sizeof s);
    be_sentence(&r, s, 0);
    CHECK(s[0] == 0, "n = 0: nothing written");
}

/* ---- be_from_root ---- */

static void t_from_root_fixture(void)
{
    be_result want, got;
    char path[600];
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", "9A8B7C6D-5E4F-3021-1203-F4E5D6C7B8A9", 1);   /* /proc's shape: dashes; upper case too */
    for (size_t i = 0; i < sizeof fx_cases / sizeof *fx_cases; i++) {
        fx x;
        int rc;
        fx_load(&x, fx_cases[i]);
        fx_run(&x, &want);
        fx_free(&x);
        want.from_root = 1;
        snprintf(path, sizeof path, "%s/%s", FX_DIR, fx_cases[i]);
        memset(&got, 0x5a, sizeof got);
        rc = be_from_root(path, &got);
        {   /* 4.3 final review (B1): "not known" for any reason but "the journal keeps only this start-up" is -1 (class and why
               kept), so the caller reads the journal as the user */
            int want_rc = want.cls == BE_NOT_KNOWN && strcmp(want.why, "the journal keeps only this start-up") ? -1 : 0;
            CHECK(rc == want_rc, "be_from_root(%s) = %d, want %d", fx_cases[i], rc, want_rc);
        }
        CHECK(got.from_root == 1, "be_from_root(%s): from_root 1, got %d", fx_cases[i], got.from_root);
        CHECK(!memcmp(&got, &want, sizeof got), "be_from_root(%s) = be_classify on the same files (class %s, want %s; why \"%s\")",
              fx_cases[i], be_class_key(got.cls), be_class_key(want.cls), got.why);
    }
    set_now(DAY0 + 12 * 3600);
    snprintf(path, sizeof path, "%s/clean_poweroff_plasma", FX_DIR);
    CHECK(be_from_root(path, &got) == 0, "plasma from root");
    sentence_is(&got, "The last start-up ended normally: Plasma's Shut Down at 08:37.", "plasma from root");
    snprintf(path, sizeof path, "%s/unfinished_85s", FX_DIR);
    CHECK(be_from_root(path, &got) == 0, "85 s from root");
    sentence_is(&got, "The last shutdown started at 08:36 but did not finish: the last thing it was waiting for was bootvine-kmscon.service (last entry 08:37:58).", "85 s from root (started = the shutdown line)");
    snprintf(path, sizeof path, "%s/no_shutdown", FX_DIR);
    CHECK(be_from_root(path, &got) == 0, "no shutdown from root");
    sentence_is(&got, "The PC lost power or froze: no shutdown was recorded (last entry 08:37:58). A power cut, a tripped breaker, a freeze "
                      "or a hard reset look the same from here.", "no shutdown from root");
    unsetenv("SRS_TEST_BOOTCHECK_BOOT_ID");
}

static char g_tmp[400];

static void mk_tmp(void)
{
    const char *td = getenv("TMPDIR");
    snprintf(g_tmp, sizeof g_tmp, "%s/bootend.XXXXXX", td && td[0] == '/' ? td : "/tmp");
    if (!mkdtemp(g_tmp)) { g_tmp[0] = 0; CHECK(0, "mkdtemp"); }
}

static void put(const char *rel, const char *text)
{
    char p[700];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", g_tmp, rel);
    if (!(f = fopen(p, "w"))) { CHECK(0, "write %s", p); return; }
    fputs(text, f);
    fclose(f);
}

static void rm_tree(const char *dir)   /* the scratch folder (two levels, made here) */
{
    char cmd[900];
    if (!dir[0] || strncmp(dir, "/", 1) || !strstr(dir, "/bootend")) return;
    snprintf(cmd, sizeof cmd, "rm -rf -- '%s'", dir);
    if (system(cmd)) CHECK(0, "rm %s", dir);
}

static void t_from_root_other_boot(void)
{
    be_result r;
    char path[600], p[700];
    setenv("SRS_TESTING", "1", 1);
    snprintf(path, sizeof path, "%s/clean_poweroff_plasma", FX_DIR);
    /* the files are about an earlier start-up (boot.txt has another ID): not used */
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", "6d1f0a9e3b2c4d5e8f7a6b5c4d3e2f10", 1);
    memset(&r, 0x5a, sizeof r);
    CHECK(be_from_root(path, &r) == -1, "another start-up's boot.txt: -1");
    CHECK(r.cls == BE_NOT_KNOWN && !strcmp(r.why, "srs-root's boot data is from an earlier start-up") && !strstr(r.why, "6d1f"),
          "another start-up: not known, why (no boot ID), got %s \"%s\"", be_class_key(r.cls), r.why);
    CHECK(r.from_root == 1 && r.ntail == 0 && r.event_us == 0, "another start-up: the rest is empty, from_root 1");
    /* this start-up's ID not known: never /proc in a test */
    unsetenv("SRS_TEST_BOOTCHECK_BOOT_ID");
    CHECK(be_from_root(path, &r) == -1 && r.cls == BE_NOT_KNOWN && !strcmp(r.why, "this start-up's ID could not be read"),
          "test mode without SRS_TEST_BOOTCHECK_BOOT_ID: -1, got \"%s\"", r.why);
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", "not-an-id", 1);
    CHECK(be_from_root(path, &r) == -1 && !strcmp(r.why, "this start-up's ID could not be read"), "a broken test ID: -1, got \"%s\"", r.why);
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", CUR_ID, 1);
    /* no folder, NULL */
    CHECK(be_from_root(FX_DIR "/no-such-case", &r) == -1 && !strcmp(r.why, "srs-root's boot data was not collected"),
          "no folder: -1, got \"%s\"", r.why);
    CHECK(be_from_root(NULL, &r) == -1 && r.cls == BE_NOT_KNOWN, "NULL folder: -1");
    CHECK(be_from_root(path, NULL) == -1, "NULL result: -1");
    /* boot.txt: missing, unreadable ID, a folder in its place */
    mk_tmp();
    if (!g_tmp[0]) return;
    snprintf(p, sizeof p, "%s/boot-check", g_tmp);
    mkdir(p, 0700);
    CHECK(be_from_root(g_tmp, &r) == -1 && !strcmp(r.why, "srs-root's boot data was not collected"), "no boot.txt: -1, got \"%s\"", r.why);
    put("boot-check/boot.txt", "collected=1797670140\nboot_id=9a8b7c6d5e4f3021\n");
    CHECK(be_from_root(g_tmp, &r) == -1 && !strcmp(r.why, "srs-root's boot data has no readable start-up ID"), "a short boot_id: -1, got \"%s\"", r.why);
    put("boot-check/boot.txt", "boot_id=9a8b7c6d5e4f30211203f4e5d6c7b8a9zz\n");
    CHECK(be_from_root(g_tmp, &r) == -1 && !strcmp(r.why, "srs-root's boot data has no readable start-up ID"), "boot_id with more after it: -1");
    put("boot-check/boot.txt", "boot_id=9a8b7c6d-5e4f-3021-1203-f4e5d6c7b8a9\n");
    CHECK(be_from_root(g_tmp, &r) == -1, "boot_id with dashes (not the contract's form): -1");
    /* this start-up's boot.txt (CRLF too) and nothing else: read, not known (status.txt missing) */
    put("boot-check/boot.txt", "boot_id=" CUR_ID "\r\ncollected=1797670140\r\n");
    memset(&r, 0x5a, sizeof r);
    CHECK(be_from_root(g_tmp, &r) == -1 && r.cls == BE_NOT_KNOWN && !strcmp(r.why, "boot data not collected") && r.from_root == 1,
          "only boot.txt: -1 (B1), not known \"boot data not collected\", got %s \"%s\"", be_class_key(r.cls), r.why);
    /* a FIFO where a file should be is never opened for reading (it would wait for a writer): left out */
    {
        char src[700], dst[700];
        static const char *const files[] = { "list.txt", "prev-markers.json", "prev-tail.json", "prev-logind.json", "prev-ras.json",
                                             "pstore.txt", "habit.txt", "status.txt" };
        for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
            char *t;
            snprintf(src, sizeof src, "%s/clean_poweroff_plasma/boot-check/%s", FX_DIR, files[i]);
            snprintf(dst, sizeof dst, "boot-check/%s", files[i]);
            t = slurp(src);
            put(dst, t ? t : "");
            free(t);
        }
        snprintf(dst, sizeof dst, "%s/boot-check/prev-kernel.json", g_tmp);
        CHECK(mkfifo(dst, 0600) == 0, "mkfifo");
        snprintf(dst, sizeof dst, "%s/dmesg.txt", g_tmp);
        CHECK(mkdir(dst, 0700) == 0, "a folder named dmesg.txt");
        memset(&r, 0x5a, sizeof r);
        CHECK(be_from_root(g_tmp, &r) == 0 && r.cls == BE_CLEAN && r.certain == 1 && r.fch_have == 0,
              "a FIFO and a folder in place of files: left out, still clean (got %s, fch_have %d)", be_class_key(r.cls), r.fch_have);
    }
    rm_tree(g_tmp);
}

/* a case's files copied into a new scratch folder (g_tmp), boot.txt this start-up's */
static int copy_case(const char *cs)
{
    static const char *const files[] = { "list.txt", "prev-markers.json", "prev-kernel.json", "prev-tail.json", "prev-logind.json",
                                         "prev-ras.json", "pstore.txt", "habit.txt", "status.txt" };
    char src[700], dst[700], *t;
    mk_tmp();
    if (!g_tmp[0]) return -1;
    snprintf(dst, sizeof dst, "%s/boot-check", g_tmp);
    mkdir(dst, 0700);
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        snprintf(src, sizeof src, "%s/%s/boot-check/%s", FX_DIR, cs, files[i]);
        snprintf(dst, sizeof dst, "boot-check/%s", files[i]);
        if ((t = slurp(src))) { put(dst, t); free(t); }
    }
    snprintf(src, sizeof src, "%s/%s/dmesg.txt", FX_DIR, cs);
    if ((t = slurp(src))) { put("dmesg.txt", t); free(t); }
    put("boot-check/boot.txt", "boot_id=" CUR_ID "\ncollected=1797670140\n");
    return 0;
}

/* 4.3 final review (B1): srs-root's journal queries timed out or were skipped at boot (a slow disk, the idle I/O class): its
   answer is not final. be_from_root says -1 (class and why kept), and its callers read the journal as the user */
static void t_from_root_not_final(void)
{
    be_result r;
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_BOOTCHECK_BOOT_ID", CUR_ID, 1);
    if (copy_case("no_shutdown")) return;
    memset(&r, 0x5a, sizeof r);
    CHECK(be_from_root(g_tmp, &r) == 0 && r.cls == BE_NO_SHUTDOWN && r.from_root == 1, "B1: every file ok: 0, no shutdown (got %s)", be_class_key(r.cls));
    put("boot-check/status.txt", "list.txt failed 124\nprev-markers.json ok\nprev-kernel.json ok\n");
    memset(&r, 0x5a, sizeof r);
    CHECK(be_from_root(g_tmp, &r) == -1 && r.cls == BE_NOT_KNOWN && !strcmp(r.why, "journal not readable") && r.from_root == 1,
          "B1: list.txt failed 124 (timed out at boot): -1, not known \"journal not readable\" kept (got %s \"%s\")", be_class_key(r.cls), r.why);
    put("boot-check/status.txt", "list.txt ok\nprev-markers.json skipped time budget\nprev-kernel.json skipped time budget\n");
    memset(&r, 0x5a, sizeof r);
    CHECK(be_from_root(g_tmp, &r) == -1 && r.cls == BE_NOT_KNOWN && !strcmp(r.why, "boot data not collected"),
          "B1: prev-markers.json skipped (time budget): -1, not known (got %s \"%s\")", be_class_key(r.cls), r.why);
    /* the class was decided without the kernel lines (no GPU reset, machine check or panic line could be seen): not final either */
    put("boot-check/status.txt", "list.txt ok\nprev-markers.json ok\nprev-kernel.json failed 124\nprev-tail.json ok\n");
    memset(&r, 0x5a, sizeof r);
    CHECK(be_from_root(g_tmp, &r) == -1 && r.cls == BE_NO_SHUTDOWN && r.from_root == 1,
          "B1: prev-kernel.json failed 124: -1, the class without kernel lines kept (got %s)", be_class_key(r.cls));
    put("boot-check/status.txt", "list.txt ok\nprev-markers.json ok\nprev-kernel.json skipped time budget\n");
    memset(&r, 0x5a, sizeof r);
    CHECK(be_from_root(g_tmp, &r) == -1 && r.cls == BE_NO_SHUTDOWN, "B1: prev-kernel.json skipped: -1 (got %s)", be_class_key(r.cls));
    /* only the optional files failed: final */
    put("boot-check/status.txt", "list.txt ok\nprev-markers.json ok\nprev-kernel.json ok\nprev-ras.json failed 124\nprev-tail.json skipped time budget\n");
    memset(&r, 0x5a, sizeof r);
    CHECK(be_from_root(g_tmp, &r) == 0 && r.cls == BE_NO_SHUTDOWN, "B1: only prev-ras.json / prev-tail.json failed: 0 (got %s)", be_class_key(r.cls));
    rm_tree(g_tmp);
    /* the journal keeps only this start-up: final (srs-root marks every prev-* file skipped or failed there) */
    if (copy_case("no_previous_boot")) return;
    put("boot-check/status.txt", "list.txt ok\nprev-markers.json skipped no previous start-up in the journal\nprev-kernel.json skipped no previous start-up in the journal\n");
    memset(&r, 0x5a, sizeof r);
    CHECK(be_from_root(g_tmp, &r) == 0 && r.cls == BE_NOT_KNOWN && !strcmp(r.why, "the journal keeps only this start-up"),
          "B1: the journal keeps only this start-up: 0, final (got %s \"%s\")", be_class_key(r.cls), r.why);
    rm_tree(g_tmp);
    unsetenv("SRS_TEST_BOOTCHECK_BOOT_ID");
}

/* ---- be_from_live, through the stand-in journalctl ---- */

static char g_live[400];

/* a scratch folder: journalctl -> the stand-in, case -> a fixture, live -> a live_* folder (or none) */
static int live_setup(const char *cs, const char *live)
{
    char p[700], t[700], abs[4096];
    const char *td = getenv("TMPDIR");
    snprintf(g_live, sizeof g_live, "%s/bootend-live.XXXXXX", td && td[0] == '/' ? td : "/tmp");
    if (!mkdtemp(g_live)) { CHECK(0, "mkdtemp"); g_live[0] = 0; return -1; }
    if (!realpath(FX_DIR "/journalctl-standin.sh", abs)) { CHECK(0, "the stand-in is there (run from the repository root)"); return -1; }
    snprintf(p, sizeof p, "%s/journalctl", g_live);
    CHECK(symlink(abs, p) == 0, "link the stand-in");
    snprintf(t, sizeof t, "%s/%s", FX_DIR, cs);
    if (!realpath(t, abs)) { CHECK(0, "case %s is there", cs); return -1; }
    snprintf(p, sizeof p, "%s/case", g_live);
    CHECK(symlink(abs, p) == 0, "link the case");
    if (live) {
        snprintf(t, sizeof t, "%s/%s", FX_DIR, live);
        if (!realpath(t, abs)) { CHECK(0, "live folder %s is there", live); return -1; }
        snprintf(p, sizeof p, "%s/live", g_live);
        CHECK(symlink(abs, p) == 0, "link the live folder");
    }
    /* the case's pstore.txt as made-up files in a scratch /sys/fs/pstore (the user lists it: names and dates only) */
    {
        char *ps, *line, *save = NULL;
        snprintf(t, sizeof t, "%s/%s/boot-check/pstore.txt", FX_DIR, cs);
        unsetenv("SRS_TEST_RESETS_PSTORE");
        if ((ps = slurp(t)) && ps[0]) {
            snprintf(p, sizeof p, "%s/pstore", g_live); mkdir(p, 0700);
            snprintf(p, sizeof p, "%s/pstore/sys", g_live); mkdir(p, 0700);
            for (line = strtok_r(ps, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
                char name[160], f[900];
                long long size, mt;
                FILE *o;
                if (sscanf(line, "%159s %lld %lld", name, &size, &mt) != 3) continue;
                snprintf(f, sizeof f, "%s/pstore/sys/%s", g_live, name);
                if ((o = fopen(f, "w"))) { fputs("made-up\n", o); fclose(o); }
                struct timespec ts[2] = { { (time_t)mt, 0 }, { (time_t)mt, 0 } };
                CHECK(utimensat(AT_FDCWD, f, ts, 0) == 0, "date the made-up pstore file");
            }
            snprintf(p, sizeof p, "%s/pstore", g_live);
            setenv("SRS_TEST_RESETS_PSTORE", p, 1);
        }
        free(ps);
    }
    snprintf(p, sizeof p, "%s/journalctl", g_live);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_RESETS_JOURNALCTL", p, 1);
    return 0;
}

static char *live_args(void)
{
    char p[700];
    snprintf(p, sizeof p, "%s/args.log", g_live);
    return slurp(p);
}

static void live_done(void)
{
    unsetenv("SRS_TEST_RESETS_JOURNALCTL");
    unsetenv("SRS_TEST_RESETS_PSTORE");
    rm_tree(g_live);
    g_live[0] = 0;
}

/* every query on earlier start-ups bounded: -n N (the newest N); this start-up's kernel lines without -n (the first lines
   that fit are the oldest, on every systemd: before 254, "-n +N" is read as the newest N) */
#define SIX_IDS " MESSAGE_ID=98268866d1d54a499c4e98921d93bc40 + MESSAGE_ID=39f53479d3a045ac8e11786248231fbf + " \
                "MESSAGE_ID=d93fb3c9c24d451a97cea615ce59c00b + MESSAGE_ID=9d1aaa27d60140bd96365438aad20286 + " \
                "MESSAGE_ID=d9b373ed55a64feb8242e02dbe79a49c + MESSAGE_ID=f77379a8490b408bbe5f6940505a777b "
/* want_prev / want_older: how many queries on the previous start-up (-b -1) and on the older ones (-b -2 .. -6) */
static void check_args(const char *log, const char *what, int want_prev, int want_older)
{
    const char *p = log;
    int lines = 0, list = 0, cur = 0, prev = 0, older = 0;
    CHECK(log != NULL, "%s: the stand-in ran", what);
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        char line[2000];
        size_t l = nl ? (size_t)(nl - p) : strlen(p);
        snprintf(line, sizeof line, " %.*s ", (int)(l < sizeof line - 3 ? l : sizeof line - 3), p);
        lines++;
        CHECK(strstr(line, " --no-pager ") && strstr(line, " -q "), "%s: --no-pager -q: %s", what, line);
        if (strstr(line, " --list-boots ")) list++;
        else if (strstr(line, " -b 0 ")) { cur++; CHECK(strstr(line, " -k ") && !strstr(line, " -n "), "%s: this start-up's kernel lines, no -n (the oldest): %s", what, line); }
        else if (strstr(line, " -b -1 ")) {
            prev++;
            CHECK(strstr(line, " -o json ") && strstr(line, " -n ") && !strstr(line, " -n +"), "%s: -b -1 bounded to the newest: %s", what, line);
            /* 4.3 final review (B6): the marker query carries all six IDs, "Journal started" too, as srs-root's does */
            if (strstr(line, " MESSAGE_ID=")) CHECK(strstr(line, SIX_IDS) != NULL, "%s: the -b -1 marker query has the six IDs: %s", what, line);
        } else if (strstr(line, " -b -")) {
            older++;
            CHECK(strstr(line, " -n ") && strstr(line, SIX_IDS), "%s: an older start-up's shutdown lines, the six IDs: %s", what, line);
        } else CHECK(0, "%s: a query that is none of the set: %s", what, line);
        p = nl ? nl + 1 : p + l;
    }
    CHECK(list == 1 && cur == 1, "%s: one list, one query for this start-up's kernel lines (got %d %d)", what, list, cur);
    CHECK(prev == want_prev && older == want_older, "%s: %d queries on the previous start-up and %d on older ones (got %d and %d)", what, want_prev, want_older, prev, older);
    (void)lines;
}

static void t_from_live_standin(void)
{
    be_result want, got;
    char *log;
    int rc;
    setenv("SRS_TESTING", "1", 1);
    set_now(DAY0 + 12 * 3600);
    /* the cases whose habit.txt says "no completions" (their lists keep no older start-up, so the live habit is 0 too): the
       same result as srs-root's files, from_root 0 */
    static const char *const same[] = { "clean_poweroff_plasma", "clean_notice_level", "panic_pstore" /* (its pstore files made up) */, "hwerr_mce",
        "hwerr_fch_sync_flood", "gpu_reset_end", "watchdog_fch", "no_shutdown", "no_previous_boot", "fch_noise_clean" };
    for (size_t i = 0; i < sizeof same / sizeof *same; i++) {
        fx x;
        if (live_setup(same[i], NULL)) { live_done(); continue; }
        fx_load(&x, same[i]);
        fx_run(&x, &want);
        fx_free(&x);
        memset(&got, 0x5a, sizeof got);
        rc = be_from_live(&got);
        CHECK(rc == 0 && got.from_root == 0, "be_from_live(%s) = %d, from_root %d", same[i], rc, got.from_root);
        got.from_root = want.from_root;
        CHECK(!memcmp(&got, &want, sizeof got), "be_from_live(%s) = be_classify on the same lines (class %s, want %s; why \"%s\")",
              same[i], be_class_key(got.cls), be_class_key(want.cls), got.why);
        log = live_args();
        check_args(log, same[i], strcmp(same[i], "no_previous_boot") ? 5 : 0, 0);
        free(log);
        live_done();
    }
    /* this PC's habit from its own earlier start-ups: -2's unmount after its shutdown line -> the hang did not finish */
    if (!live_setup("unfinished_85s", "live_habit_done")) {
        memset(&got, 0x5a, sizeof got);
        CHECK(be_from_live(&got) == 0, "live habit done: 0");
        CHECK(got.cls == BE_UNFINISHED && !strcmp(got.waiting, "bootvine-kmscon.service") && got.from_root == 0,
              "live habit done: unfinished, waiting bootvine-kmscon.service, got %s \"%s\"", be_class_key(got.cls), got.waiting);
        sentence_is(&got, "The last shutdown started at 08:36 but did not finish: the last thing it was waiting for was bootvine-kmscon.service (last entry 08:37:58).", "live habit done");
        log = live_args();
        check_args(log, "live habit done", 5, 2);
        CHECK(log && strstr(log, " -b -2 ") && strstr(log, " -b -3 ") && !strstr(log, " -b -4 "),
              "live habit done: the older start-ups the list has (-2, -3), no more");
        free(log);
    }
    live_done();
    /* -2's only unmount came before its shutdown line (a USB stick): no habit -> clean, less certain, the unit in detail */
    if (!live_setup("unfinished_85s", "live_habit_early")) {
        memset(&got, 0x5a, sizeof got);
        CHECK(be_from_live(&got) == 0, "live habit early: 0");
        CHECK(got.cls == BE_CLEAN && got.certain == 0 && !strcmp(got.detail, "bootvine-kmscon.service"),
              "live habit early: clean, less certain, detail the unit, got %s %d \"%s\"", be_class_key(got.cls), got.certain, got.detail);
        sentence_is(&got, "The last start-up ended normally at 08:36 (no 'finished' line was logged; a stop job timed out: bootvine-kmscon.service).", "live habit early");
    }
    live_done();
    /* 4.3 final review (B2): the last five start-ups logged 0, 0, 3, 4, 4 "Failed unmounting" lines after their shutdown lines (a
       busy /home) and nothing that proves this PC logs a good shutdown; the last one is an ordinary power off: a shutdown line
       and nothing after it. Clean, less certain - never "did not finish" */
    if (!live_setup("clean_notice_level", "live_habit_failed_mix")) {
        memset(&got, 0x5a, sizeof got);
        CHECK(be_from_live(&got) == 0, "B2 failed-unmount mix: 0");
        CHECK(got.cls == BE_CLEAN && got.certain == 0 && got.kind == RH_POWEROFF && !got.detail[0],
              "B2: 0, 0, 3, 4, 4 failed unmounts in the earlier shutdowns are no habit: clean, less certain, got %s %d", be_class_key(got.cls), got.certain);
        sentence_is(&got, "The last start-up ended normally at 08:37 (no 'finished' line was logged).", "B2 failed-unmount mix");
        CHECK(be_notifies(&got, 0) == 0, "B2 failed-unmount mix: no notification");
        log = live_args();
        check_args(log, "B2 failed-unmount mix", 5, 5);
        free(log);
    }
    live_done();
    /* ... and one good unmount (JOB_RESULT=done) among them proves this PC logs them: the same power off did not finish */
    if (!live_setup("clean_notice_level", "live_habit_one_done")) {
        memset(&got, 0x5a, sizeof got);
        CHECK(be_from_live(&got) == 0, "B2 one done unmount: 0");
        CHECK(got.cls == BE_UNFINISHED && !got.waiting[0], "B2: one JOB_RESULT=done unmount in the window: habit 1, unfinished, got %s", be_class_key(got.cls));
    }
    live_done();
    /* 4.3 final review (B6): a start-up that ended with journald's final "Journal stopped" alone (no logind line): read as the
       user it is the same clean end srs-root's files give (the query asks for "Journal started" lines too) */
    if (!live_setup("no_shutdown", "live_journal_stop_only")) {
        memset(&got, 0x5a, sizeof got);
        CHECK(be_from_live(&got) == 0, "B6 journal stop only: 0");
        CHECK(got.cls == BE_CLEAN && got.certain == 1 && got.kind == RH_CLEAN, "B6: the final Journal stopped alone, read as the user: clean, certain, got %s %d", be_class_key(got.cls), got.certain);
    }
    live_done();
    /* 4.3 final review (B3): systemd-pstore moved the crash record to /var/lib/systemd/pstore in this start-up's first
       seconds; the folder is listed (names and dates only) and the record counts for the start-up before */
    if (!live_setup("no_shutdown", NULL)) {
        char p[900];
        FILE *o;
        struct timespec ts[2] = { { (time_t)(E_US / 1000000 + 80), 0 }, { (time_t)(E_US / 1000000 + 80), 0 } };
        snprintf(p, sizeof p, "%s/pstore", g_live); mkdir(p, 0700);
        snprintf(p, sizeof p, "%s/pstore/var", g_live); mkdir(p, 0700);
        snprintf(p, sizeof p, "%s/pstore/var/1797669476", g_live); mkdir(p, 0700);
        snprintf(p, sizeof p, "%s/pstore/var/1797669476/dmesg.txt", g_live);
        if ((o = fopen(p, "w"))) { fputs("made-up\n", o); fclose(o); }
        CHECK(utimensat(AT_FDCWD, p, ts, 0) == 0, "date the made-up saved record");
        snprintf(p, sizeof p, "%s/pstore", g_live);
        setenv("SRS_TEST_RESETS_PSTORE", p, 1);
        memset(&got, 0x5a, sizeof got);
        CHECK(be_from_live(&got) == 0, "B3 saved record: 0");
        CHECK(got.cls == BE_PANIC && got.pstore == 1, "B3: a record systemd-pstore saved in this start-up's first minutes: kernel error, got %s, pstore %d", be_class_key(got.cls), got.pstore);
    }
    live_done();
    /* 4.3 re-review (N1): the newest records are kept, not the first ones met. (a) 33 old records in the firmware's folder
       (listed first) and the new saved one in /var; (b) 40 old saved records and the new one, all in /var; (c) exactly the
       cap: 31 old ones and the new one */
    for (int v = 0; v < 3; v++) {
        if (!live_setup("no_shutdown", NULL)) {
            char p[900];
            FILE *o;
            int nold = v == 0 ? 33 : v == 1 ? 40 : RH_MAX_PSTORE - 1;
            struct timespec ts[2] = { { (time_t)(E_US / 1000000 + 80), 0 }, { (time_t)(E_US / 1000000 + 80), 0 } };
            snprintf(p, sizeof p, "%s/pstore", g_live); mkdir(p, 0700);
            snprintf(p, sizeof p, "%s/pstore/sys", g_live); mkdir(p, 0700);
            snprintf(p, sizeof p, "%s/pstore/var", g_live); mkdir(p, 0700);
            for (int i = 0; i < nold; i++) {
                struct timespec to[2] = { { (time_t)(1765000000 + i), 0 }, { (time_t)(1765000000 + i), 0 } };
                if (v == 0) snprintf(p, sizeof p, "%s/pstore/sys/dmesg-efi-17650000%02d001", g_live, i);
                else { snprintf(p, sizeof p, "%s/pstore/var/17650000%02d", g_live, i); mkdir(p, 0700); snprintf(p, sizeof p, "%s/pstore/var/17650000%02d/dmesg.txt", g_live, i); }
                if ((o = fopen(p, "w"))) { fputs("made-up\n", o); fclose(o); }
                if (utimensat(AT_FDCWD, p, to, 0)) CHECK(0, "date an old made-up record");
            }
            snprintf(p, sizeof p, "%s/pstore/var/1797669476", g_live); mkdir(p, 0700);
            snprintf(p, sizeof p, "%s/pstore/var/1797669476/dmesg.txt", g_live);
            if ((o = fopen(p, "w"))) { fputs("made-up\n", o); fclose(o); }
            CHECK(utimensat(AT_FDCWD, p, ts, 0) == 0, "date the made-up saved record");
            snprintf(p, sizeof p, "%s/pstore", g_live);
            setenv("SRS_TEST_RESETS_PSTORE", p, 1);
            memset(&got, 0x5a, sizeof got);
            CHECK(be_from_live(&got) == 0, "N1 live (%d old): 0", nold);
            CHECK(got.cls == BE_PANIC && got.pstore == 1, "N1: %d older records %s and the new saved one: kernel error, got %s, pstore %d", nold,
                  v == 0 ? "in the firmware's folder" : "in the saved folder", be_class_key(got.cls), got.pstore);
        }
        live_done();
    }
    /* the user's own journal only: no kernel lines for either start-up, no system lines -> not known, never "no shutdown" */
    if (!live_setup("journal_unreadable", "live_no_access")) {
        memset(&got, 0x5a, sizeof got);
        CHECK(be_from_live(&got) == 0, "no access: 0");
        CHECK(got.cls == BE_NOT_KNOWN && !strcmp(got.why, "your account cannot read the system journal") && got.from_root == 0,
              "no access: not known \"your account cannot read the system journal\", got %s \"%s\"", be_class_key(got.cls), got.why);
        CHECK(be_notifies(&got, 1) == 0, "no access: no notification");
        sentence_is(&got, "How the last start-up ended is not known: your account cannot read the system journal.", "no access");
    }
    live_done();
    /* test mode without the stand-in: nothing is run, not known */
    unsetenv("SRS_TEST_RESETS_JOURNALCTL");
    memset(&got, 0x5a, sizeof got);
    CHECK(be_from_live(&got) == 0 && got.cls == BE_NOT_KNOWN && !strcmp(got.why, "journal not readable") && got.from_root == 0,
          "no stand-in: not known \"journal not readable\", got %s \"%s\"", be_class_key(got.cls), got.why);
    CHECK(be_from_live(NULL) == -1, "be_from_live(NULL) = -1");
}

int main(void)
{
    /* every test: test mode (the real journal and /proc are never read), times in UTC */
    setenv("SRS_TESTING", "1", 1);
    setenv("TZ", "UTC", 1);
    tzset();
    t_class_keys();
    t_class_out_of_range();
    t_be_clean_poweroff_plasma();
    t_be_clean_notice_level();
    t_be_clean_after_gpu_reset();
    t_be_unfinished_85s();
    t_be_unfinished_after_unmount();
    t_be_unfinished_after_unmount_habit0();
    t_be_unfinished_frozen_pid1();
    t_be_panic_pstore();
    t_be_hwerr_mce();
    t_be_hwerr_fch_sync_flood();
    t_be_gpu_reset_end();
    t_be_watchdog_fch();
    t_be_no_shutdown();
    t_be_no_previous_boot();
    t_be_journal_unreadable();
    t_be_fch_noise_clean();
    t_be_not_collected();
    t_be_habit0_hang();
    t_be_habit1_order();
    t_be_fch_fault_after_clean();
    t_be_kernel_lines();
    t_be_rasdaemon();
    t_be_client();
    t_be_tail_limit();
    t_be_tail_cut();
    t_be_crlf();
    t_be_broken_json();
    t_be_short_crash();
    t_be_began();
    t_be_pstore_near_end();
    t_be_kind_kept();
    t_be_never_records();
    t_be_long_unit();
    t_be_after_unmount_shape();
    t_be_notifies();
    t_sentence_each_class();
    t_sentence_clients();
    t_sentence_edges();
    t_from_root_fixture();
    t_from_root_other_boot();
    t_from_root_not_final();
    t_from_live_standin();
    t_sentence_weekday_locale();
    printf("bootend-unit: %s (%d of %d checks failed)\n", g_fail ? "FAILED" : "all ok", g_fail, g_n);
    return g_fail != 0;
}
