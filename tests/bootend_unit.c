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
    CHECK(r->event_us == E_US - 1000000, "85 s: event_us = the timeout line, got %lld", r->event_us);
    CHECK(!strcmp(r->client, "plasma-shutdown"), "85 s: client, got \"%s\"", r->client);
    CHECK(be_notifies(r, 0) == 1, "85 s: notifies");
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
    /* a soft lockup's line says "BUG:": a panic line in the plan's list, which comes before the watchdog */
    fx_load(&x, "no_shutdown");
    fx_add(&x.kernel, KL(T_E5, "watchdog: BUG: soft lockup - CPU#3 stuck for 22s! [kworker/3:1:123]"));
    fx_run(&x, &r);
    CHECK(r.cls == BE_PANIC, "soft lockup at the end: panic (the plan's BUG:), got %s", be_class_key(r.cls));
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

int main(void)
{
    t_class_keys();
    t_class_out_of_range();
    t_be_clean_poweroff_plasma();
    t_be_clean_notice_level();
    t_be_clean_after_gpu_reset();
    t_be_unfinished_85s();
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
    t_be_crlf();
    t_be_broken_json();
    t_be_short_crash();
    t_be_began();
    t_be_notifies();
    printf("bootend-unit: %s (%d of %d checks failed)\n", g_fail ? "FAILED" : "all ok", g_fail, g_n);
    return g_fail != 0;
}
