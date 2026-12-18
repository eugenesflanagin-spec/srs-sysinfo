/* perf_data_harness.c - prints what perf_data.c samples, for tests/perf-view-test.sh.
 *   perf_data_harness [--gpu] [--no-procs] [--live N] [ROOT_T0 ROOT_T1]
 *   perf_data_harness --total     (4.2.1) pd_power_total and pd_nvme_text on hand-made snapshots, one line each
 * With two roots (SRS_TEST_PROC_ROOT trees) it samples ROOT_T0, then ROOT_T1 with dt = 1 s and
 * prints the second snapshot (rates and percentages come from the difference). --live N samples
 * the real system N times one second apart and prints the last one.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../perf_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* 4.2.1 Power Usage: the measured total on hand-made snapshots (CPU watts are never read in test mode). Cards: "W" a
   discrete card's watts, "aW" an integrated GPU (APU), "-" a card not read (asleep or unreadable), "fW" a card whose read
   failed once (the last watts kept), "x" a card whose read failed twice in a row; wait = samples without a CPU reading */
static void total_case_w(const char *name, double cpu, int cpu_state, int wait, const char *cards)
{
    static pd_snap s;
    char what[160], row[128], rows[400] = "";
    const char *p = cards;
    double w;
    memset(&s, 0, sizeof s);
    s.cpu_w = cpu; s.cpu_w_state = cpu_state; s.cpu_w_wait = wait;
    snprintf(s.cpu_w_src, sizeof s.cpu_w_src, "measured (zenergy)");
    while (*p && s.ngpu < PD_MAX_GPU) {
        pd_gpu *g = &s.gpu[s.ngpu++];
        g->open = 1; g->power = -1;
        if (*p == '-') { g->open = 0; snprintf(g->why, sizeof g->why, "Suspended (not woken)"); p++; }
        else if (*p == 'x') { g->miss = 2; p++; }
        else {
            if (*p == 'a') { g->apu = 1; p++; }
            else if (*p == 'f') { g->miss = 1; p++; }
            g->power = strtod(p, (char **)&p);
        }
        while (*p == ' ') p++;
    }
    pd_power_total(&s, &w, what, sizeof what);
    for (int i = 0; i < s.ngpu; i++) {
        pd_gpu_power_text(&s, i, row, sizeof row);
        snprintf(rows + strlen(rows), sizeof rows - strlen(rows), " [%s]", row);
    }
    if (w != w) printf("total %s: n/a (%s)%s\n", name, what, rows);
    else printf("total %s: %.1f (%s)%s\n", name, w, what, rows);
}
static void total_case(const char *name, double cpu, int cpu_state, const char *cards) { total_case_w(name, cpu, cpu_state, 0, cards); }

/* R2 review N5: a card's reads that fail, through perf_data.c's own pd_gpu_read_failed. have = the card had a good read
   (with watts w; without one, w is what the card's power held before: -1 as gpu_scan opens a card, 0 as a zeroed card
   held it before R2); then nfail failed reads in a row; the total and the row after the last */
static void read_fail_case(const char *name, int have, double w, int nfail)
{
    static pd_snap s;
    char what[160], row[128];
    double t;
    memset(&s, 0, sizeof s);
    s.cpu_w = 45.5; s.cpu_w_state = PD_W_OK;
    snprintf(s.cpu_w_src, sizeof s.cpu_w_src, "measured (zenergy)");
    s.ngpu = 1;
    s.gpu[0].open = 1; s.gpu[0].have = have; s.gpu[0].power = w;
    for (int k = 0; k < nfail; k++) { s.gpu_w = -1; s.gpu_w_n = 0; pd_gpu_read_failed(&s, &s.gpu[0]); }
    pd_power_total(&s, &t, what, sizeof what);
    pd_gpu_power_text(&s, 0, row, sizeof row);
    if (t != t) printf("readfail %s: n/a (%s) [%s] gpu_w=%.1f n=%d\n", name, what, row, s.gpu_w, s.gpu_w_n);
    else printf("readfail %s: %.1f (%s) [%s] gpu_w=%.1f n=%d\n", name, t, what, row, s.gpu_w, s.gpu_w_n);
}

static void nvme_case(const char *name, const char *state, const char *pci, long apst, int root)
{
    pd_nvme d;
    char t[160];
    memset(&d, 0, sizeof d);
    snprintf(d.state, sizeof d.state, "%s", state);
    snprintf(d.pci, sizeof d.pci, "%s", pci);
    d.apst_us = apst;
    pd_nvme_text_as(&d, root, t, sizeof t);
    printf("nvme %s: %s\n", name, t);
}

static int totals(void)
{
    double nan = 0.0 / 0.0;
    total_case("cpu+1gpu", 45.5, PD_W_OK, "120.25");
    total_case("cpu+2gpus", 45.5, PD_W_OK, "150 150");
    total_case("cpu-nocard", 45.5, PD_W_OK, "");
    total_case("cpu-cardasleep", 45.5, PD_W_OK, "-");
    total_case("cpu+1of2", 45.5, PD_W_OK, "120 -");
    total_case("gpu-cpuroot", nan, PD_W_ROOT, "120");
    total_case("gpu-cpuna", nan, PD_W_NONE, "120");
    total_case("nothing", nan, PD_W_NONE, "-");
    total_case("cpu-waiting", nan, PD_W_OK, "120");
    /* Fable review finding 2: an APU's power is the socket's - inside the CPU package, never added on top of it */
    total_case("apu+dgpu", 80.0, PD_W_OK, "a60 200");
    total_case("apu-only", 80.0, PD_W_OK, "a60");
    total_case("apu-cpuna", nan, PD_W_NONE, "a60 200");
    /* finding 10: a card's failed read keeps its last watts for one sample (row and total agree), then n/a in both */
    total_case("gpu-failed-once", 45.5, PD_W_OK, "f120");
    total_case("gpu-failed-twice", 45.5, PD_W_OK, "x");
    read_fail_case("first", 0, -1, 1);
    read_fail_case("first-zeroed", 0, 0, 1);
    read_fail_case("first-twice", 0, -1, 2);
    read_fail_case("after-good", 1, 120, 1);
    read_fail_case("after-good-twice", 1, 120, 2);
    total_case("cpu-stalled", 0.0, PD_W_OK, "120");
    total_case_w("cpu-wait-9", nan, PD_W_OK, 9, "120");
    total_case_w("cpu-wait-10", nan, PD_W_OK, 10, "120");
    total_case_w("cpu-wait-nothing", nan, PD_W_OK, 12, "-");
    nvme_case("apst-off", "live", "D0", 0, 0);
    nvme_case("apst-on", "live", "D0", 100000, 0);
    nvme_case("apst-any", "live", "D3hot", -1, 0);
    nvme_case("no-apst", "live", "D0", -2, 0);
    nvme_case("resetting", "resetting", "", -2, 0);
    nvme_case("as-root", "live", "D0", 0, 1);
    return 0;
}

int main(int argc, char **argv)
{
    int gpu = 0, live = 0, a = 1, noprocs = 0;
    static char buf[1 << 22];
    const pd_snap *s = NULL;
    pd_sampler *ps;
    if (argc == 2 && !strcmp(argv[1], "--total")) return totals();
    for (; a < argc && argv[a][0] == '-'; a++) {
        if (!strcmp(argv[a], "--gpu")) gpu = 1;
        else if (!strcmp(argv[a], "--no-procs")) noprocs = 1;
        else if (!strcmp(argv[a], "--live") && a + 1 < argc) live = atoi(argv[++a]);
    }
    if (!live && argc - a == 2) pd_set_root(argv[a]);
    ps = pd_new(gpu);
    if (!ps) return 1;
    if (noprocs) pd_set_procs(ps, 0);
    if (live) {
        for (int i = 0; i < live; i++) { if (i) sleep(1); s = pd_sample(ps, 0); }
    } else if (argc - a == 2) {
        pd_sample(ps, 1.0);
        pd_set_root(argv[a + 1]);
        s = pd_sample(ps, 1.0);
    } else {
        fprintf(stderr, "usage: %s [--gpu] [--live N] [ROOT_T0 ROOT_T1]\n", argv[0]);
        return 2;
    }
    pd_dump(s, buf, sizeof buf);
    fputs(buf, stdout);
    pd_free(ps);
    return 0;
}
