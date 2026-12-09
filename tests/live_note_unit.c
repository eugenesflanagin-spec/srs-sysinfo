/* tests/live_note_unit.c - 4.0 chain D, Task 16: the Stress & Burnin report (burn_render) and the benchmark / GPU-test reports (bench_save_render, the one
 * place every benchmark and GPU test saves and prints its report through) carry the one "live CPU settings in effect" line when the service says a live
 * session exists, and are byte for byte as before when it does not. The made-up service status (core 3 CO -28, PPT 120 W) is the stub
 * ctune_live_note() below: this unit does not link cpu_tune.c, so live_note.h's weak symbol is this one. Nothing is loaded or measured: the reports
 * are written from made-up numbers, in a scratch HOME.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burner.h"
#include "bench.h"
#include "live_note.h"
#include "sec.h"
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } else printf("  ok    %s\n", msg); } while (0)

/* mode 0 = no session, 1 = live, 2 = live at the first question only (the session ended during the run), 3 = the service cannot be read */
static int stub_live, stub_calls;
#define STUB_NOTE "live CPU settings in effect: core 3 CO -28, PPT 120 W"
#define STUB_UNKNOWN "CPU settings: unknown (SRS could not read the service: no answer)"
const char *ctune_live_note(void)
{
    stub_calls++;
    if (stub_live == 1 || (stub_live == 2 && stub_calls == 1)) return STUB_NOTE;
    return stub_live == 3 ? STUB_UNKNOWN : "";
}

/* the units this one links burner.c / bench.c without (the item tables sec_core.c names; as tests/cycler_unit.c) */
int gpu_busy(void) { return 0; }
int gtr_running(int *pid, char *run, size_t rn) { if (pid) *pid = 0; if (rn) run[0] = 0; return 0; }
void gpu_claim_text(const char *who, char *buf, size_t n) { (void)who; if (n) buf[0] = 0; }
const char *gpu_claim_holder(void) { return NULL; }
const srs_item sec_tools[1], sec_cpu[1], sec_machine[1], sec_sensors[1], sec_storage[1], sec_network[1], sec_os[1], sec_gpu[1], sec_bus[1], sec_siv[1];

static char *burn_text(const burn_status *st)
{
    char *buf = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    srs_out o;
    if (!f) return NULL;
    so_text_init(&o, f);
    burn_render(&o, st);
    fclose(f);
    return buf;
}

/* the lines of a report: the Status row (line 1) apart, a report with a live session is the report without one plus the note's paragraph */
static int same_but_status_and_note(const char *plain, const char *live)
{
    const char *p = strchr(plain, '\n'), *l = strchr(live, '\n'), *n = strstr(live, STUB_NOTE);
    size_t pl;
    if (!p || !l || !n || n < l) return 0;
    pl = strlen(p);
    return (size_t)(n - 1 - l) == pl && !strncmp(p, l, pl) && !strcmp(n, STUB_NOTE "\n");
}

static void t_burn(void)
{
    static burn_status st;
    char *plain, *live, *row;
    int s;
    puts("== t_burn (Stress & Burnin: the report draws the run's own note)");
    memset(&st, 0, sizeof st);
    st.nthreads = 1;
    st.th[0].cpu = 0;
    st.th[0].passes = 3;
    snprintf(st.status, sizeof st.status, "made-up run");
    for (s = BURN_PASS; s <= BURN_STOPPED; s += s == BURN_PASS ? 1 : 2) {   /* Pass, then Stopped */
        st.state = s;
        st.live_note[0] = 0;
        stub_live = 0;
        plain = burn_text(&st);
        stub_live = 1; stub_calls = 0;   /* an older stock result drawn while a session is live: its status has no note */
        live = burn_text(&st);
        CHECK(stub_calls == 0 && live && plain && !strcmp(live, plain) && !strstr(plain, "live CPU settings"),
              "a stock result drawn while a session is live: no note, no suffix, byte for byte as before; the service is not asked");
        free(live);
        stub_live = 0;                   /* a run made with a live session, drawn after it ended */
        snprintf(st.live_note, sizeof st.live_note, "%s", STUB_NOTE);
        live = burn_text(&st);
        CHECK(live && strstr(live, STUB_NOTE), s == BURN_PASS ? "Pass, a live session: the report keeps its note" : "Stopped, a live session: the report keeps its note");
        row = live ? strdup(live) : NULL;
        if (row) row[strcspn(row, "\n")] = 0;
        CHECK(row && !!strstr(row, "Pass with the live CPU settings") == (s == BURN_PASS), "only a green Pass says \"with the live CPU settings\" (on the Status row)");
        free(row);
        CHECK(plain && live && same_but_status_and_note(plain, live), "below its Status row the report is the one without a session, byte for byte, plus the note's paragraph");
        free(plain); free(live);
    }
    st.state = BURN_PASS;
    snprintf(st.live_note, sizeof st.live_note, "%s", STUB_UNKNOWN);
    live = burn_text(&st);
    row = live ? strdup(live) : NULL;
    if (row) row[strcspn(row, "\n")] = 0;
    CHECK(live && strstr(live, STUB_UNKNOWN) && row && !strstr(row, "live CPU settings"), "an \"unknown\" note: the line is shown, the Pass is not labelled live");
    free(row); free(live);
    st.state = BURN_FAIL;
    snprintf(st.live_note, sizeof st.live_note, "%s", STUB_NOTE);
    live = burn_text(&st);
    CHECK(live && strstr(live, STUB_NOTE) && !strstr(live, "with the live CPU settings"), "Fail: the note, and no \"with the live CPU settings\" (a fail is not a green verdict)");
    free(live);
    st.state = BURN_RUNNING;
    live = burn_text(&st);
    CHECK(live && !strstr(live, "live CPU settings"), "still running: no note drawn");
    free(live);
}

/* a real 1 s run on CPU 0: the note is asked on a helper thread (the stub counts the asks), at the start and again at the end */
static void t_burn_run(void)
{
    int m;
    puts("== t_burn_run (a 1 s run: the note is sampled during it, never at draw time)");
    for (m = 0; m < 3; m++) {   /* none / live throughout / live at the start only */
        burn_cfg c;
        burn_status st;
        double t0 = 0;
        int i, n = 0;
        burn_cfg_default(&c);
        for (i = 0; i < BURN_MAXCPU; i++) c.enabled[i] = i == 0;
        c.workload = BURN_WL_WHETSTONE;
        c.burn_s = 1; c.cool_s = 0; c.cycles = 1; c.gpu_follow = 0;
        stub_live = m; stub_calls = 0;
        CHECK(burn_start(&c) == 0, "starts (1 s, one CPU)");
        do { burn_tick(&st); usleep(100000); t0 += 0.1; } while ((st.state == BURN_RUNNING || st.state == BURN_COOLING) && t0 < 15);
        for (i = 0; i < 40; i++) { burn_tick(&st); usleep(50000); }   /* the end's sample comes back from its helper thread */
        n = stub_calls;
        stub_live = 0;
        CHECK(st.state == BURN_PASS && n >= 2, "ended Pass; the service was asked at the start and at the end");
        for (i = 0; i < 5; i++) burn_tick(&st);
        CHECK(stub_calls == n, "(and not again afterwards: a finished run's report never asks)");
        if (m == 0) CHECK(!st.live_note[0], "no session: no note");
        if (m == 1) CHECK(!strcmp(st.live_note, STUB_NOTE), "a live session throughout: its note");
        if (m == 2) CHECK(strstr(st.live_note, "changed during the run") && strstr(st.live_note, "at the end none"), "a session that ended during the run: the note says the settings changed");
        {
            char *rep = burn_text(&st);
            CHECK(rep && !!strstr(rep, "live CPU settings") == (m != 0), "the report carries exactly the run's note");
            free(rep);
        }
    }
}

static void bfn(srs_out *o, void *ctx)
{
    (void)ctx;
    so_t(o, C_BLACK, "made-up benchmark: 42 points");
    so_par(o);
}

static char *slurp(const char *p)
{
    FILE *f = fopen(p, "rb");
    char *b = calloc(1, 4096);
    if (f && b) { size_t n = fread(b, 1, 4095, f); b[n] = 0; }
    if (f) fclose(f);
    return b;
}

static char *bench_text(const char *name, char **file)
{
    char *buf = NULL, path[1200];
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    srs_out o;
    so_text_init(&o, f);
    bench_save_render(name, bfn, NULL, &o);
    fclose(f);
    snprintf(path, sizeof path, "%s/.cache/srs/bench-%s.txt", getenv("HOME"), name);
    *file = slurp(path);
    return buf;
}

static void t_bench(void)
{
    char *pf, *lf, *p, *l;
    puts("== t_bench (every benchmark and GPU test)");
    stub_live = 0;
    p = bench_text("live-note-unit", &pf);
    stub_live = 1;
    l = bench_text("live-note-unit", &lf);
    stub_live = 0;
    CHECK(p && pf && !strstr(p, "live CPU settings") && !strstr(pf, "live CPU settings"), "no session: no note, on the screen or in the saved file");
    CHECK(p && !strcmp(p, pf), "no session: the screen and the saved file hold the same text");
    CHECK(l && strstr(l, STUB_NOTE), "live session: the report on the screen carries the note");
    CHECK(lf && strstr(lf, STUB_NOTE), "live session: the saved report file carries it too");
    CHECK(l && p && !strncmp(l, p, strlen(p)) && !strcmp(l + strlen(p), STUB_NOTE "\n"), "the note is one line appended at the end; everything before it is the report without a session");
    CHECK(lf && pf && !strncmp(lf, pf, strlen(pf)) && !strcmp(lf + strlen(pf), STUB_NOTE "\n"), "(and the same in the saved file)");
    free(p); free(pf); free(l); free(lf);
}

int main(void)
{
    char tmpl[] = "/tmp/live-note-unit-XXXXXX";
    char *d = mkdtemp(tmpl), cmd[300];
    if (!d) return 2;
    setenv("HOME", d, 1);
    setenv("XDG_STATE_HOME", d, 1);
    setenv("XDG_RUNTIME_DIR", d, 1);
    setenv("SRS_TEST_BENCH_LOCK", "/tmp/live-note-unit-nolock", 1);
    unsetenv("XDG_CACHE_HOME");
    snprintf(cmd, sizeof cmd, "%s/.cache", d);
    mkdir(cmd, 0700);
    snprintf(cmd, sizeof cmd, "%s/.cache/srs", d);
    mkdir(cmd, 0700);
    t_burn();
    t_burn_run();
    t_bench();
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", d);
    if (system(cmd)) return 2;
    printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
