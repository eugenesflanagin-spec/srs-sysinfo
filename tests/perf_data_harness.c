/* perf_data_harness.c - prints what perf_data.c samples, for tests/perf-view-test.sh.
 *   perf_data_harness [--gpu] [--no-procs] [--live N] [ROOT_T0 ROOT_T1]
 *   perf_data_harness --total     (4.2.1) pd_power_total and pd_nvme_text on hand-made snapshots, one line each
 *   perf_data_harness --nvme-ps ROOT_T0 ROOT_T1   (4.2.2) pd_set_nvme_ps(on): the service's answer is $PDH_STUB_REPLY
 *   perf_data_harness --nvme-ps-two|--nvme-ps-reopen ROOT_T0 ROOT_T1   then a second ask ($PDH_STUB_REPLY2), the page reopened or not
 *   perf_data_harness --nvme-item CTRL...   (4.2.2 R1) the report's power-state row of each controller (cpu_hwread_client.c)
 * With two roots (SRS_TEST_PROC_ROOT trees) it samples ROOT_T0, then ROOT_T1 with dt = 1 s and
 * prints the second snapshot (rates and percentages come from the difference). --live N samples
 * the real system N times one second apart and prints the last one.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "../perf_data.h"
#include "../cpu_hwread.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* 4.2.2: perf_data.c asks srs-burnerd through cpu_hwread_client.c; tests/pd_bd_stub.c stands in for the service (counts the asks,
   answers $PDH_STUB_REPLY) */
extern int pd_stub_asks;
extern char pd_stub_req[];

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

/* 4.2.2: the service's answer for a drive (ps_have = 1): PSn, up to X W, (sleeping); nonop -1 = not known */
static void nvme_ps_case(const char *name, int ps, double max_w, int nonop, int root)
{
    pd_nvme d;
    char t[160];
    memset(&d, 0, sizeof d);
    snprintf(d.state, sizeof d.state, "live");
    snprintf(d.pci, sizeof d.pci, "D0");
    d.apst_us = 100000;
    d.ps_have = 1; d.ps = ps; d.ps_max_w = max_w; d.ps_nonop = nonop;
    pd_nvme_text_as(&d, root, t, sizeof t);
    printf("nvme-ps %s: %s\n", name, t);
}

/* the measured total must not move when NVMe rows carry a rated maximum (owner rule: measured parts only) */
static void nvme_total_case(void)
{
    static pd_snap a, b;
    char wa[160], wb[160];
    double ta, tb;
    memset(&a, 0, sizeof a);
    a.cpu_w = 45.5; a.cpu_w_state = PD_W_OK;
    snprintf(a.cpu_w_src, sizeof a.cpu_w_src, "measured (zenergy)");
    a.ngpu = 1; a.gpu[0].open = 1; a.gpu[0].have = 1; a.gpu[0].power = 120;
    a.gpu_w = 120; a.gpu_w_n = 1;
    memcpy(&b, &a, sizeof b);
    b.nnvme = 2;
    for (int i = 0; i < 2; i++) { snprintf(b.nvme[i].name, sizeof b.nvme[i].name, "nvme%d", i); b.nvme[i].ps_have = 1; b.nvme[i].ps_max_w = 8.0; }
    pd_power_total(&a, &ta, wa, sizeof wa);
    pd_power_total(&b, &tb, wb, sizeof wb);
    printf("nvme-total unchanged: %s (%.1f vs %.1f; %s)\n", ta == tb && !strcmp(wa, wb) ? "yes" : "NO", ta, tb, wb);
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
    nvme_ps_case("ps0", 0, 8.0, 0, 0);
    nvme_ps_case("ps3", 3, 0.05, 0, 0);
    nvme_ps_case("ps4-sleeping", 4, 0.005, 1, 0);
    nvme_ps_case("no-watts", 2, -1, 0, 0);
    nvme_ps_case("no-watts-sleeping", 4, -1, 1, 0);
    nvme_ps_case("nonop-unknown", 5, 0.35, -1, 0);
    nvme_ps_case("as-root", 0, 8.0, 0, 1);
    nvme_ps_case("tenths", 1, 3.5, 0, 0);
    nvme_ps_case("hundredths-over-1", 1, 1.25, 0, 0);
    nvme_ps_case("fine-over-1", 1, 1.2345, 0, 0);
    nvme_ps_case("fine-1.0049", 1, 1.0049, 0, 0);
    nvme_ps_case("fine-units", 3, 0.015, 1, 0);
    nvme_total_case();
    return 0;
}

int main(int argc, char **argv)
{
    int gpu = 0, live = 0, a = 1, noprocs = 0, nvmeps = 0;
    static char buf[1 << 22];
    const pd_snap *s = NULL;
    pd_sampler *ps;
    if (argc == 2 && !strcmp(argv[1], "--total")) return totals();
    if (argc >= 2 && !strcmp(argv[1], "--nvme-item")) {   /* 4.2.2 R1: the report's NVMe power-state row, per controller named */
        char tx[160];
        for (a = 2; a < argc; a++) {
            if (chr_nvme_ps_item(argv[a], CHR_NVME_ITEM_WAIT_MS, tx, sizeof tx) == 0) printf("item %s: %s\n", argv[a], tx);
            else printf("item %s: (no row)\n", argv[a]);
        }
        printf("stub asks: %d\n", pd_stub_asks);
        return 0;
    }
    for (; a < argc && argv[a][0] == '-'; a++) {
        if (!strcmp(argv[a], "--gpu")) gpu = 1;
        else if (!strcmp(argv[a], "--no-procs")) noprocs = 1;
        else if (!strcmp(argv[a], "--nvme-ps")) nvmeps = 1;   /* 4.2.2: pd_set_nvme_ps(on): ask the service (a test socket) */
        /* final review M2 / I2e: a second ask after the first (as if its wait had passed: pd_nvme_ps_due_now), answered with
           $PDH_STUB_REPLY2 (unset = no socket); --nvme-ps-reopen also closes and opens the page between the two */
        else if (!strcmp(argv[a], "--nvme-ps-two")) nvmeps = 2;
        else if (!strcmp(argv[a], "--nvme-ps-reopen")) nvmeps = 3;
        else if (!strcmp(argv[a], "--live") && a + 1 < argc) live = atoi(argv[++a]);
    }
    if (!live && argc - a == 2) pd_set_root(argv[a]);
    ps = pd_new(gpu);
    if (!ps) return 1;
    if (noprocs) pd_set_procs(ps, 0);
    if (nvmeps) pd_set_nvme_ps(ps, 1);
    if (live) {
        for (int i = 0; i < live; i++) { if (i) sleep(1); s = pd_sample(ps, 0); }
    } else if (argc - a == 2) {
        pd_sample(ps, 1.0);
        pd_set_root(argv[a + 1]);
        s = pd_sample(ps, 1.0);
        if (nvmeps >= 2) {   /* the second ask: another answer, as if 5 s (or the back-off) had passed */
            const char *r2 = getenv("PDH_STUB_REPLY2");
            if (r2) setenv("PDH_STUB_REPLY", r2, 1);
            else unsetenv("PDH_STUB_REPLY");
            if (nvmeps == 3) { pd_set_nvme_ps(ps, 0); pd_set_nvme_ps(ps, 1); }
            pd_nvme_ps_due_now(ps);
            s = pd_sample(ps, 1.0);
        }
    } else {
        fprintf(stderr, "usage: %s [--gpu] [--live N] [ROOT_T0 ROOT_T1]\n", argv[0]);
        return 2;
    }
    pd_dump(s, buf, sizeof buf);
    fputs(buf, stdout);
    if (nvmeps) { printf("stub asks: %d\n", pd_stub_asks); if (pd_stub_asks) printf("stub request: %s", pd_stub_req); }
    pd_free(ps);
    return 0;
}
