/* tests/burnerd_unit.c - srs-burnerd's request reader, the shared OverDrive table reader and the planner
 * (burner_plan.c: the checks and the write order), case by case (make test-burnerd). No socket, no files.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_card.h"
#include "burnerd_api.h"
#include "burnerd_req.h"
#include "burnerd_watch.h"
#include "burner_plan.h"
#include "burner_nvplan.h"
#include "burnerd_nvidia.h"
#include "burnerd_cpu.h"
#include "burnerd_nvme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
static void nvplan_tests(const bc_card *base, const bp_limits *L);   /* (3.0, NVIDIA: below) */

static void req(const char *line, const char *want_err, int method, const char *pci, int wake)
{
    bd_request rq;
    char err[200];
    int rc = bd_parse(line, strlen(line), &rq, err, sizeof err);
    checks++;
    if (want_err) {
        if (!rc || !strstr(err, want_err)) { printf("  FAIL  %s -> %s (wanted a refusal with '%s')\n", line, rc ? err : "accepted", want_err); fails++; }
        return;
    }
    if (rc || rq.method != method || rq.has_pci != (pci != NULL) || (pci && strcmp(rq.pci, pci)) || rq.wake != wake) {
        printf("  FAIL  %s -> %s (method %d pci %s wake %d)\n", line, rc ? err : "accepted", rq.method, rq.pci, rq.wake);
        fails++;
    }
}

static void od(const char *text, int want_od, int vo, int sclk_off, int mclk, int sclk_max)
{
    bc_card c;
    memset(&c, 0, sizeof c);
    c.vo_mv = c.sclk_off_mhz = c.mclk_max_mhz = c.mclk_min_mhz = c.sclk_max_mhz = c.sclk_min_mhz = BC_NONE;
    c.r_vo[0] = c.r_vo[1] = c.r_sclk[0] = c.r_sclk[1] = c.r_mclk[0] = c.r_mclk[1] = c.r_sclk_abs[0] = c.r_sclk_abs[1] = BC_NONE;
    bc_od_parse(&c, text);
    checks++;
    if (c.od != want_od || c.vo_mv != vo || c.sclk_off_mhz != sclk_off || c.mclk_max_mhz != mclk || c.sclk_max_mhz != sclk_max) {
        printf("  FAIL  OverDrive table %.30s...: od %d vo %d sclk_off %d mclk %d sclk_max %d\n", text, c.od, c.vo_mv, c.sclk_off_mhz, c.mclk_max_mhz, c.sclk_max_mhz);
        fails++;
    }
}

#define ID "\"pci\":\"0000:03:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\""

static void wreq(const char *line, const char *want_err, int method)
{
    bd_request rq;
    char err[300];
    int rc = bd_parse(line, strlen(line), &rq, err, sizeof err);
    checks++;
    if (want_err) {
        if (!rc || !strstr(err, want_err)) { printf("  FAIL  %s -> %s (wanted '%s')\n", line, rc ? err : "accepted", want_err); fails++; }
    } else if (rc || rq.method != method || !rq.has_pci || rq.wake) {
        printf("  FAIL  %s -> %s\n", line, rc ? err : "wrong method"); fails++;
    }
}

/* the owner's card, as read from the driver: offsets 300 MHz / -121 mV, memory 1375 .. 1375, power 374 of 212 .. 374 (304) */
static void card9070(bc_card *g)
{
    memset(g, 0, sizeof *g);
    snprintf(g->card, sizeof g->card, "card0"); snprintf(g->pci, sizeof g->pci, "0000:03:00.0"); snprintf(g->driver, sizeof g->driver, "amdgpu");
    snprintf(g->hwmon, sizeof g->hwmon, "hwmon4");
    g->vendor = "amd"; g->vendor_id = 0x1002; g->device_id = 0x7550; g->od = BC_OD_OFFSETS;
    g->vo_mv = -121; g->sclk_off_mhz = 300; g->mclk_max_mhz = 1375; g->mclk_min_mhz = 1375; g->sclk_max_mhz = g->sclk_min_mhz = BC_NONE;
    g->r_vo[0] = -200; g->r_vo[1] = 0; g->r_sclk[0] = -500; g->r_sclk[1] = 1000; g->r_mclk[0] = 97; g->r_mclk[1] = 1500;
    g->r_sclk_abs[0] = g->r_sclk_abs[1] = BC_NONE;
    g->cap_w = 374; g->cap_min_w = 212; g->cap_max_w = 374; g->cap_default_w = 304; g->cap_uw = 374000000;
}

/* plan(card, want, lact, "m 1 1400|s 200|c" or NULL, refusal code or NULL) */
static void plan(const bc_card *g, const bp_limits *L, const bp_want *w, int lact, const char *writes, const char *code)
{
    bp_plan p;
    const char *c = NULL;
    char msg[600], got[400] = "";
    size_t o = 0;
    int i, rc = bp_make(g, L, w, lact, &p, &c, msg, sizeof msg);
    checks++;
    for (i = 0; i < (rc ? 0 : p.n); i++) o += (size_t)snprintf(got + o, sizeof got - o, "%s%s", i ? "|" : "", p.w[i].text);
    if (code ? (!rc || !c || strcmp(c, code) || !msg[0]) : (rc || strcmp(got, writes))) {
        printf("  FAIL  plan: wanted %s, got %s%s %s\n", code ? code : writes, rc ? "refused " : "", rc ? (c ? c : "?") : got, rc ? msg : "");
        fails++;
    }
}

static void plan_tests(void)
{
    bc_card g, r3, nv;
    bp_limits L, L2;
    bp_want w;
    bp_plan p, back;
    char why[300], sk[300];
    card9070(&g);
    bp_limits_default(&L);
    checks++;
    if (L.floor_mv != -110 || L.ceiling_mhz != 1000 || L.suggested_cap_mhz != 500 || L.suggested_floor_mv != -110) { printf("  FAIL  default limits\n"); fails++; }
#define W(...) (memset(&w, 0, sizeof w), (void)(__VA_ARGS__), &w)
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -100), 0, "vo -100|s 300|m 1 1375|c", NULL);   /* (Fable review finding 1: every commit
                                                                                         stages the other lines again) */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -111), 0, NULL, "below-floor");
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -121), 0, NULL, "below-floor");          /* LACT's own value: still below SRS's floor */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -201), 0, NULL, "out-of-range");         /* the range is checked first */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = 5), 0, NULL, "out-of-range");
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 501), 0, NULL, "needs-confirmation");
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 501, w.past_suggested_cap = 1), 0, NULL, "foreign-value");   /* LACT's -121 mV would go along */
    g.vo_mv = -50;
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 501, w.past_suggested_cap = 1), 0, "s 501|vo -50|m 1 1375|c", NULL);
    g.vo_mv = -121;
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 1001, w.past_suggested_cap = 1), 0, NULL, "out-of-range");
    plan(&g, &L, W(w.has_power = 1, w.power_w = 305), 0, NULL, "needs-confirmation");
    plan(&g, &L, W(w.has_power = 1, w.power_w = 305, w.above_factory_power = 1), 0, NULL, "foreign-value");   /* RTM M30: -121 mV in the table */
    g.vo_mv = -50;   /* 4.2.1 (drm/amd 5935): a power limit alone with an undervolt - the table staged again, the power limit, the commit */
    plan(&g, &L, W(w.has_power = 1, w.power_w = 305, w.above_factory_power = 1), 0, "vo -50|s 300|m 1 1375|305000000|c", NULL);
    plan(&g, &L, W(w.has_power = 1, w.power_w = 305, w.above_factory_power = 1, w.no_recommit = 1), 0, "305000000", NULL);   /* (power_back, a fan staged) */
    { bc_card z = g; z.vo_mv = 0; z.sclk_off_mhz = 0;   /* no offsets, but a memory clock line: staged again too (Fable finding 1:
                                                           the power-limit upload of older kernels resets the memory clock) */
      plan(&z, &L, W(w.has_power = 1, w.power_w = 250), 0, "vo 0|s 0|m 1 1375|250000000|c", NULL);
      z.mclk_max_mhz = z.mclk_min_mhz = BC_NONE;          /* no offsets and no memory clock line: the power limit alone, one write */
      plan(&z, &L, W(w.has_power = 1, w.power_w = 250), 0, "250000000", NULL); }
    { bp_want x; memset(&x, 0, sizeof x); x.has_power = 1; x.power_w = 305; x.rewrite = x.above_factory_power = 1; g.vo_mv = -121;   /* the service's own write-back: exempt */
      plan(&g, &L, &x, 0, "305000000", NULL); }
    g.vo_mv = -121;
    plan(&g, &L, W(w.has_power = 1, w.power_w = 375, w.above_factory_power = 1), 0, NULL, "out-of-range");
    plan(&g, &L, W(w.has_power = 1, w.power_w = 374), 0, NULL, "needs-confirmation");   /* above factory: confirmed or refused, even unchanged */
    plan(&g, &L, W(w.has_power = 1, w.power_w = 374, w.above_factory_power = 1), 0, "", NULL);   /* the value it has: nothing written */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -50, w.has_sclk = 1, w.sclk_off_mhz = 200, w.has_mclk = 1, w.mclk_max_mhz = 1400, w.has_power = 1, w.power_w = 250), 0,
         "m 1 1400|s 200|vo -50|250000000|c", NULL);   /* 4.2.1: the power limit before the commit */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -50), 1, NULL, "lact-running");
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -50, w.override_lact = 1), 1, NULL, "lact-running");   /* not allowed by root */
    plan(&g, &L, W(w.reset = 1), 1, NULL, "lact-running");
    {
        bp_limits LA = L;
        LA.allow_lact_override = 1;
        plan(&g, &LA, W(w.has_vo = 1, w.vo_mv = -50, w.override_lact = 1), 1, "vo -50|s 300|m 1 1375|c", NULL);
        plan(&g, &LA, W(w.reset = 1, w.override_lact = 1), 1, "r|c|304000000", NULL);
        plan(&g, &LA, W(w.has_vo = 1, w.vo_mv = -50), 1, NULL, "lact-running");
    }
    /* the file shows the STAGED table: a value it shows is staged and committed again, never skipped */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -100, w.has_sclk = 1, w.sclk_off_mhz = 300, w.has_mclk = 1, w.mclk_max_mhz = 1375), 0, "m 1 1375|s 300|vo -100|c", NULL);
    /* the power limit above factory: whole percent of the firmware's message limit (SMU 14), at most one step (<= got / 100
       + a watt) low, never above the request or the card's maximum */
    checks++;
    if (!bp_power_ok(330, 328, 304, 374) || !bp_power_ok(374, 373, 304, 374) || bp_power_ok(330, 331, 304, 374) || bp_power_ok(330, 320, 304, 374) ||
        !bp_power_ok(250, 250, 304, 374) || bp_power_ok(250, 249, 304, 374) || bp_power_ok(305, 303, 304, 374) || !bp_power_ok(340, 337, 304, 374) ||
        bp_power_ok(340, 335, 304, 374) || bp_power_ok(380, 376, 304, 374) || !bp_power_ok(330, 327, 304, 374)) {
        printf("  FAIL  bp_power_ok\n"); fails++;
    }
    /* 3.0 phase 3 re-check B: a commit sends the driver's WHOLE staged table, so every value the request does not set is
       checked too. The owner's card holds LACT's -121 mV (below the -110 mV floor): no clock change may commit it */
    card9070(&g);
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 200), 0, NULL, "foreign-value");
    plan(&g, &L, W(w.has_mclk = 1, w.mclk_max_mhz = 1400), 0, NULL, "foreign-value");
    plan(&g, &L, W(w.has_power = 1, w.power_w = 250), 0, NULL, "foreign-value");       /* RTM M30 (owner, 2026-11-28): refused too */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -100, w.has_sclk = 1, w.sclk_off_mhz = 200), 0, "s 200|vo -100|m 1 1375|c", NULL);   /* it sets the voltage itself */
    plan(&g, &L, W(w.reset = 1), 0, "r|c|304000000", NULL);                         /* r replaces the whole table */
    {
        const char *c = NULL;
        char m[900], t[300];
        checks++;
        if (!bp_make(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 200), 0, &p, &c, m, sizeof m) || !strstr(m, "voltage offset -121 mV") ||
            !strstr(m, "below SRS's undervolt floor of -110 mV") || !strstr(m, "does not commit") || !strstr(m, "a power-limit change is refused too") || p.n) {
            printf("  FAIL  the foreign-value refusal names the value and the rule: %s\n", m); fails++;
        }
        g.vo_mv = -50;
        checks++;
        if (bp_make(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 200), 0, &p, &c, m, sizeof m) || p.nc != 1 || p.restaged != 2) { printf("  FAIL  carried: %d (%s)\n", p.nc, m); fails++; }
        bp_carry_text(p.carry, p.nc, t, sizeof t);
        checks++;
        if (strcmp(t, "memory clock (lowest) 1375 MHz")) {   /* (the voltage offset and the highest memory clock are staged again: plan values) */ printf("  FAIL  carry text: %s\n", t); fails++; }
        /* right before the commit: SRS's own value must show as staged */
        {
            bc_card t2 = g;
            int k;
            char why2[300];
            t2.sclk_off_mhz = 200;
            checks++;
            if (bp_carried(&t2, &L, &p, 1, &k, NULL, why2, sizeof why2) || k != 1) { printf("  FAIL  carried before the commit: %s\n", why2); fails++; }
            t2.sclk_off_mhz = 250;
            checks++;
            if (!bp_carried(&t2, &L, &p, 1, &k, NULL, why2, sizeof why2) || !strstr(why2, "another program")) { printf("  FAIL  a changed staged value: %s\n", why2); fails++; }
            t2.sclk_off_mhz = 200; t2.vo_mv = -150;
            checks++;
            if (!bp_carried(&t2, &L, &p, 1, &k, NULL, why2, sizeof why2) || !strstr(why2, "-150 mV")) { printf("  FAIL  a foreign value before the commit: %s\n", why2); fails++; }
        }
    }
    g.vo_mv = 5;  plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 200), 0, NULL, "foreign-value");   /* overvolt (the range is 0 at most: outside it) */
    g.r_vo[1] = 50; plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 200), 0, NULL, "foreign-value"); g.r_vo[1] = 0;   /* inside a +50 range: still an overvolt */
    g.vo_mv = -50; g.sclk_off_mhz = 800;
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -60), 0, "vo -60|s 800|m 1 1375|c", NULL);   /* +800 MHz: inside the default +1000 ceiling */
    {
        bp_limits LC = L;
        LC.ceiling_mhz = LC.suggested_cap_mhz = 300;
        plan(&g, &LC, W(w.has_vo = 1, w.vo_mv = -60), 0, NULL, "foreign-value");    /* above a stricter ceiling */
    }
    g.sclk_off_mhz = 300; g.mclk_min_mhz = 1450;
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -60), 0, NULL, "foreign-value");         /* lowest memory clock above the highest */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -60, w.has_mclk = 1, w.mclk_max_mhz = 1460), 0, "m 1 1460|vo -60|s 300|c", NULL);
    g.mclk_min_mhz = 1375; g.r_vo[0] = g.r_vo[1] = BC_NONE;
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 200), 0, NULL, "foreign-value");   /* a voltage offset without a reported range */
    /* re-check A: amdgpu assigns a highest memory clock before refusing one below the lowest: never sent */
    card9070(&g); g.vo_mv = -50;
    plan(&g, &L, W(w.has_mclk = 1, w.mclk_max_mhz = 1374), 0, NULL, "out-of-range");
    plan(&g, &L, W(w.has_mclk = 1, w.mclk_max_mhz = 1375), 0, "m 1 1375|vo -50|s 300|c", NULL);
    g.mclk_min_mhz = BC_NONE;
    plan(&g, &L, W(w.has_mclk = 1, w.mclk_max_mhz = 1400), 0, NULL, "no-range");
    {
        const char *c = NULL;
        char m[900];
        g.mclk_min_mhz = 1375;
        checks++;
        if (!bp_make(&g, &L, W(w.has_mclk = 1, w.mclk_max_mhz = 1300), 0, &p, &c, m, sizeof m) || !strstr(m, "lowest memory clock (1375 MHz")) {
            printf("  FAIL  mclk below the lowest: %s\n", m); fails++;
        }
    }
    card9070(&g);
    plan(&g, &L, W(w.reset = 1, w.has_vo = 1), 0, NULL, "bad-request");
    plan(&g, &L, W(w.override_lact = 1), 0, NULL, "bad-request");
    g.cap_default_w = BC_NONE;
    plan(&g, &L, W(w.has_power = 1, w.power_w = 250), 0, NULL, "no-range");
    plan(&g, &L, W(w.reset = 1), 0, "r|c", NULL);                                   /* no factory power: left as it is */
    g.cap_default_w = 304; g.cap_max_w = BC_NONE;
    plan(&g, &L, W(w.has_power = 1, w.power_w = 250), 0, NULL, "no-range");          /* Tux Burner skipped the check */
    card9070(&g);
    g.asleep = 1; plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -50), 0, NULL, "asleep"); g.asleep = 0;
    g.od = BC_OD_OLDER; plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -50), 0, NULL, "not-supported"); g.od = BC_OD_OFFSETS;
    r3 = g; r3.sclk_off_mhz = BC_NONE; r3.r_sclk[0] = r3.r_sclk[1] = BC_NONE; r3.sclk_max_mhz = 2900; r3.r_sclk_abs[0] = 500; r3.r_sclk_abs[1] = 5000;
    plan(&r3, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 100), 0, NULL, "not-supported");
    r3.sclk_min_mhz = 500; r3.mclk_min_mhz = 97; r3.mclk_max_mhz = 1249; r3.vo_mv = 0;
    plan(&r3, &L, W(w.has_vo = 1, w.vo_mv = -50), 0, "vo -50|m 1 1249|c", NULL);    /* RDNA 3: its clocks inside their ranges go along */
    r3.sclk_max_mhz = 5100;
    plan(&r3, &L, W(w.has_vo = 1, w.vo_mv = -50), 0, NULL, "foreign-value");
    r3.sclk_max_mhz = 2900; r3.sclk_min_mhz = 3000;
    plan(&r3, &L, W(w.has_vo = 1, w.vo_mv = -50), 0, NULL, "foreign-value");
    nv = g; nv.vendor = "nvidia"; snprintf(nv.driver, sizeof nv.driver, "nvidia");
    plan(&nv, &L, W(w.has_power = 1, w.power_w = 250), 0, NULL, "not-supported");
    plan(&g, &L, W(w.has_nvmem = 1, w.nvmem_off_mhz = 100), 0, NULL, "not-supported");   /* (3.0) NVIDIA values on the AMD card */
    plan(&g, &L, W(w.has_lock = 1, w.lock_min_mhz = 1000, w.lock_max_mhz = 2000), 0, NULL, "not-supported");
    plan(&g, &L, W(w.unlock = 1), 0, NULL, "not-supported");
    nvplan_tests(&nv, &L);
    /* the limits file */
    checks++;
    if (bp_limits_parse("# c\n\nvoltage_floor_mv = -130\nsclk_ceiling_mhz=300\n", &L2, why, sizeof why) || L2.floor_mv != -130 || L2.ceiling_mhz != 300 ||
        L2.suggested_cap_mhz != 300 || strcmp(L2.floor_source, "file") || L2.allow_lact_override) { printf("  FAIL  limits file: %s\n", why); fails++; }
    /* 3.0, "follow the moved floor": the suggested floor follows a floor moved deeper (-130 / -150), never a stricter one (-90) */
    checks++;
    if (L2.suggested_floor_mv != -130) { printf("  FAIL  the suggested floor follows the moved floor -130: %d\n", L2.suggested_floor_mv); fails++; }
    checks++;
    {
        bp_limits L4;
        if (bp_limits_parse("voltage_floor_mv = -150\n", &L4, why, sizeof why) || L4.suggested_floor_mv != -150) { printf("  FAIL  floor -150: suggested %d\n", L4.suggested_floor_mv); fails++; }
        if (bp_limits_parse("voltage_floor_mv = -90\n", &L4, why, sizeof why) || L4.suggested_floor_mv != -110) { printf("  FAIL  floor -90: suggested %d (stays -110)\n", L4.suggested_floor_mv); fails++; }
        if (bp_limits_parse("sclk_ceiling_mhz = 900\n", &L4, why, sizeof why) || L4.suggested_floor_mv != -110) { printf("  FAIL  default floor: suggested %d\n", L4.suggested_floor_mv); fails++; }
    }
    checks++;
    {
        bp_limits L3;
        if (bp_limits_parse("allow_lact_override = 1\n", &L3, why, sizeof why) || !L3.allow_lact_override) { printf("  FAIL  allow_lact_override = 1: %s\n", why); fails++; }
    }
    plan(&g, &L2, W(w.has_vo = 1, w.vo_mv = -125), 0, "vo -125|s 300|m 1 1375|c", NULL);
    plan(&g, &L2, W(w.has_sclk = 1, w.sclk_off_mhz = 301, w.past_suggested_cap = 1), 0, NULL, "above-ceiling");
    {
        static const char *const badf[] = { "voltage_floor_mv = -501\n", "voltage_floor_mv = 1\n", "voltage_floor_mv = -130mV\n", "voltage_floor_mv = \n",
            "sclk_ceiling_mhz = 5001\n", "sclk_ceiling_mhz = -1\n", "power_limit_w = 400\n", "voltage_floor_mv -130\n",
            "voltage_floor_mv = -130\nvoltage_floor_mv = -120\n", "voltage_floor_mv = 0x10\n", "allow_lact_override = 2\n",
            "allow_lact_override = yes\n", "allow_lact_override = 1\nallow_lact_override = 1\n", NULL };
        int i;
        for (i = 0; badf[i]; i++) {
            checks++;
            if (!bp_limits_parse(badf[i], &L2, why, sizeof why) || !why[0]) { printf("  FAIL  limits file accepted: %s", badf[i]); fails++; }
        }
    }
    /* putting earlier values back: never outside the limits */
    card9070(&g);
    bp_make(&g, &L, W(w.has_vo = 1, w.vo_mv = -100, w.has_power = 1, w.power_w = 250), 0, &p, &(const char *){ NULL }, why, sizeof why);
    {
        bc_card now = g;
        now.vo_mv = -100; now.cap_w = 250; now.cap_uw = 250000000;   /* as the plan left it */
        checks++;
        if (bp_restore(&now, &g, &L, &p, &back, sk, sizeof sk) || back.n != 5 || strcmp(back.w[0].text, "m 1 1375") || strcmp(back.w[2].text, "vo -100") || strcmp(back.w[3].text, "374000000") ||
            strcmp(back.w[4].text, "c") || !strstr(sk, "voltage offset") || strstr(sk, "clock")) {   /* 4.2.1: the lines staged again put back at
                                                                                                         their value, the -100 mV the card has now, the power limit, the commit */
            printf("  FAIL  restore with -121 mV before (below the floor): %d writes, skipped '%s'\n", back.n, sk); fails++;
        }
        g.vo_mv = -50;
        checks++;
        if (bp_restore(&now, &g, &L, &p, &back, sk, sizeof sk) || back.n != 5 || strcmp(back.w[2].text, "vo -50") || strcmp(back.w[3].text, "374000000") || strcmp(back.w[4].text, "c") || sk[0]) {
            printf("  FAIL  restore with -50 mV before: %d writes, skipped '%s'\n", back.n, sk); fails++;
        }
        checks++;   /* the power limit reads as before (the write did not change it): not written again */
        now.cap_w = 374;
        if (bp_restore(&now, &g, &L, &p, &back, sk, sizeof sk) || back.n != 4 || strcmp(back.w[3].text, "c")) { printf("  FAIL  restore with an untouched power limit: %d writes\n", back.n); fails++; }
    }
    {   /* an earlier memory clock below the card's lowest memory clock now is not written back (the driver would keep it staged) */
        bc_card was, now;
        card9070(&was); was.vo_mv = -50; was.mclk_max_mhz = 1300; was.mclk_min_mhz = 97;
        now = was; now.mclk_max_mhz = 1400; now.mclk_min_mhz = 1375;
        bp_make(&was, &L, W(w.has_mclk = 1, w.mclk_max_mhz = 1400), 0, &p, &(const char *){ NULL }, why, sizeof why);
        checks++;
        /* (Fable finding 1: the plan staged -50 mV and +300 MHz again, so the put-back commits them at those values, with the
           memory clock the card shows now staged again too - it cannot go back, and an upload without it would reset it) */
        if (bp_restore(&now, &was, &L, &p, &back, sk, sizeof sk) || back.n != 4 || strcmp(back.w[2].text, "m 1 1400") || strcmp(back.w[3].text, "c") ||
            !strstr(sk, "below the card's lowest memory clock")) {
            printf("  FAIL  restore of a memory clock below the lowest: %d writes, skipped '%s'\n", back.n, sk); fails++;
        }
    }
#undef W
}

/* 3.0, NVIDIA: the pure planner (burner_nvplan.c). want_ops: the steps as "M500|C100|L210-2520|U|UM|P400" ("" = none); NULL =
   refused with code */
static void nvplan(const bc_card *g, const bp_limits *L, const bp_want *w, int lact, const char *want_ops, const char *code)
{
    bn_plan p;
    const char *c = NULL;
    char m[600], ops[200] = "";
    size_t l = 0;
    int rc = bn_make(g, L, w, lact, &p, &c, m, sizeof m), k;
    checks++;
    for (k = 0; !rc && k < p.n; k++) {
        const bn_op *o = &p.op[k];
        l += (size_t)snprintf(ops + l, sizeof ops - l, "%s", l ? "|" : "");
        if (o->op == BN_OP_MEM) l += (size_t)snprintf(ops + l, sizeof ops - l, "M%d", o->a);
        else if (o->op == BN_OP_CORE) l += (size_t)snprintf(ops + l, sizeof ops - l, "C%d", o->a);
        else if (o->op == BN_OP_LOCK) l += (size_t)snprintf(ops + l, sizeof ops - l, "L%d-%d", o->a, o->b);
        else if (o->op == BN_OP_UNLOCK) l += (size_t)snprintf(ops + l, sizeof ops - l, "U");
        else if (o->op == BN_OP_UNLOCK_MEM) l += (size_t)snprintf(ops + l, sizeof ops - l, "UM");
        else l += (size_t)snprintf(ops + l, sizeof ops - l, "P%d", o->a);
    }
    if (code ? (!rc || strcmp(c, code)) : (rc || strcmp(ops, want_ops))) {
        printf("  FAIL  NVIDIA plan: %s %s (wanted %s)\n", rc ? c : "allowed", rc ? m : ops, code ? code : want_ops);
        fails++;
    }
}

static void nvplan_tests(const bc_card *base, const bp_limits *L)
{
    bc_card g = *base, h;
    bp_limits L2 = *L, L3 = *L;
    bp_want w;
    bn_plan r;
    char sk[300];
    bn_limits N;
#define NW(...) (memset(&w, 0, sizeof w), __VA_ARGS__, &w)
    bc_nv_clear(&g);
    g.vo_mv = g.sclk_off_mhz = g.mclk_max_mhz = BC_NONE;
    g.nv = 1; g.nv_core_off = 0; g.nv_r_core[0] = -1000; g.nv_r_core[1] = 1000; g.nv_mem_off = 0; g.nv_r_mem[0] = -2000; g.nv_r_mem[1] = 3000;
    g.nv_clk_min = 210; g.nv_clk_max = 3105;
    g.cap_w = 450; g.cap_min_w = 150; g.cap_max_w = 600; g.cap_default_w = 450;
    nvplan(&g, L, NW(w.has_sclk = 1, w.sclk_off_mhz = 100, w.has_nvmem = 1, w.nvmem_off_mhz = 500, w.has_power = 1, w.power_w = 400), 0, "M500|C100|P400", NULL);
    nvplan(&g, L, NW(w.has_sclk = 1, w.sclk_off_mhz = 150), 0, "C150", NULL);
    nvplan(&g, L, NW(w.has_sclk = 1, w.sclk_off_mhz = 151), 0, NULL, "needs-confirmation");
    nvplan(&g, L, NW(w.has_sclk = 1, w.sclk_off_mhz = 300, w.past_suggested_cap = 1), 0, "C300", NULL);
    nvplan(&g, L, NW(w.has_sclk = 1, w.sclk_off_mhz = 301, w.past_suggested_cap = 1), 0, NULL, "above-ceiling");
    nvplan(&g, L, NW(w.has_sclk = 1, w.sclk_off_mhz = -1000), 0, "C-1000", NULL);
    nvplan(&g, L, NW(w.has_sclk = 1, w.sclk_off_mhz = -1001), 0, NULL, "out-of-range");
    nvplan(&g, L, NW(w.has_nvmem = 1, w.nvmem_off_mhz = 1000), 0, "M1000", NULL);
    nvplan(&g, L, NW(w.has_nvmem = 1, w.nvmem_off_mhz = 1001), 0, NULL, "above-ceiling");
    nvplan(&g, L, NW(w.has_nvmem = 1, w.nvmem_off_mhz = -2001), 0, NULL, "out-of-range");
    nvplan(&g, L, NW(w.has_power = 1, w.power_w = 451, w.above_factory_power = 1), 0, NULL, "above-factory");
    nvplan(&g, L, NW(w.has_power = 1, w.power_w = 150), 0, "P150", NULL);
    nvplan(&g, L, NW(w.has_power = 1, w.power_w = 450), 0, "", NULL);                   /* equal: not written */
    nvplan(&g, L, NW(w.has_power = 1, w.power_w = 149), 0, NULL, "out-of-range");
    nvplan(&g, L, NW(w.has_lock = 1, w.lock_min_mhz = 210, w.lock_max_mhz = 3105), 0, "L210-3105", NULL);
    nvplan(&g, L, NW(w.has_lock = 1, w.lock_min_mhz = 209, w.lock_max_mhz = 1000), 0, NULL, "out-of-range");
    nvplan(&g, L, NW(w.has_lock = 1, w.lock_min_mhz = 2000, w.lock_max_mhz = 3106), 0, NULL, "out-of-range");
    nvplan(&g, L, NW(w.has_lock = 1, w.lock_min_mhz = 2000, w.lock_max_mhz = 1000), 0, NULL, "bad-request");
    nvplan(&g, L, NW(w.has_lock = 1, w.lock_min_mhz = 1000, w.lock_max_mhz = 2000, w.unlock = 1), 0, NULL, "bad-request");
    nvplan(&g, L, NW(w.unlock = 1), 0, "U", NULL);
    nvplan(&g, L, NW(w.reset = 1), 0, "U|UM|M0|C0|P450", NULL);
    nvplan(&g, L, NW(w.reset = 1, w.has_sclk = 1), 0, NULL, "bad-request");
    nvplan(&g, L, NW(w.has_vo = 1, w.vo_mv = -50), 0, NULL, "not-supported");
    nvplan(&g, L, NW(w.has_mclk = 1, w.mclk_max_mhz = 1500), 0, NULL, "not-supported");
    nvplan(&g, L, NW(w.has_sclk = 1, w.sclk_off_mhz = 50), 1, NULL, "lact-running");     /* LACT runs: refused */
    nvplan(&g, L, NW(w.has_sclk = 1, w.sclk_off_mhz = 50, w.override_lact = 1), 1, NULL, "lact-running");   /* root has not allowed it */
    L3.allow_lact_override = 1;
    nvplan(&g, &L3, NW(w.has_sclk = 1, w.sclk_off_mhz = 50, w.override_lact = 1), 1, "C50", NULL);
    nvplan(&g, L, NW(w.reset = 1), 1, NULL, "lact-running");                             /* the reset too, as for AMD */
    h = g; h.nv = -1; snprintf(h.nv_why, sizeof h.nv_why, "no NVML");
    nvplan(&h, L, NW(w.has_power = 1, w.power_w = 300), 0, NULL, "nvml-unavailable");
    h = g; h.asleep = 1;
    nvplan(&h, L, NW(w.has_power = 1, w.power_w = 300), 0, NULL, "asleep");
    h = g; h.nv_core_off = BC_NONE;
    nvplan(&h, L, NW(w.has_sclk = 1, w.sclk_off_mhz = 50), 0, NULL, "no-range");
    h = g; h.cap_default_w = BC_NONE;
    nvplan(&h, L, NW(w.has_power = 1, w.power_w = 300), 0, NULL, "no-range");
    h = g; h.nv_clk_min = BC_NONE;
    nvplan(&h, L, NW(w.has_lock = 1, w.lock_min_mhz = 1000, w.lock_max_mhz = 2000), 0, NULL, "no-range");
    h = g; snprintf(h.driver, sizeof h.driver, "nouveau");
    nvplan(&h, L, NW(w.has_power = 1, w.power_w = 300), 0, NULL, "not-supported");
    /* a lower clock ceiling in the limits file makes the NVIDIA ceiling stricter, never looser */
    L2.ceiling_mhz = 120;
    bn_limits_of(&L2, &N);
    checks++;
    if (N.core_ceiling != 120 || N.core_cap != 120 || N.mem_ceiling != 1000) { printf("  FAIL  NVIDIA limits with a 120 MHz ceiling: %d %d %d\n", N.core_ceiling, N.core_cap, N.mem_ceiling); fails++; }
    nvplan(&g, &L2, NW(w.has_sclk = 1, w.sclk_off_mhz = 121, w.past_suggested_cap = 1), 0, NULL, "above-ceiling");
    L2.ceiling_mhz = 5000;
    bn_limits_of(&L2, &N);
    checks++;
    if (N.core_ceiling != BN_CORE_CEILING_MHZ || N.core_cap != BN_CORE_SUGGESTED_MHZ) { printf("  FAIL  a higher clock ceiling loosened the NVIDIA one\n"); fails++; }
    /* the follow-up after a failure: the earlier values inside the limits, a value outside them skipped */
    {
        bc_card before = g, now = g;
        bn_plan p;
        const char *c;
        char m[300];
        before.cap_w = 500;                                   /* another program's power above factory: never written back */
        before.nv_core_off = 40;
        now.nv_core_off = 120; now.cap_w = 300;
        bn_make(&g, L, NW(w.has_sclk = 1, w.sclk_off_mhz = 120, w.has_power = 1, w.power_w = 300, w.past_suggested_cap = 0), 0, &p, &c, m, sizeof m);
        bn_restore(&now, &before, L, &p, &r, sk, sizeof sk);
        checks++;
        if (r.n != 1 || r.op[0].op != BN_OP_CORE || r.op[0].a != 40 || !strstr(sk, "power limit +500 (above-factory)")) {
            printf("  FAIL  NVIDIA restore: %d steps, skipped %s\n", r.n, sk); fails++;
        }
        before.nv_lock_min = BC_NONE;
        bn_make(&g, L, NW(w.has_lock = 1, w.lock_min_mhz = 1000, w.lock_max_mhz = 2000), 0, &p, &c, m, sizeof m);
        bn_restore(&now, &before, L, &p, &r, sk, sizeof sk);
        checks++;
        if (r.n != 1 || r.op[0].op != BN_OP_UNLOCK) { printf("  FAIL  NVIDIA restore of a lock with none before: %d steps\n", r.n); fails++; }
        before.nv_lock_min = 500; before.nv_lock_max = 2500;
        bn_restore(&now, &before, L, &p, &r, sk, sizeof sk);
        checks++;
        if (r.n != 1 || r.op[0].op != BN_OP_LOCK || r.op[0].a != 500 || r.op[0].b != 2500) { printf("  FAIL  NVIDIA restore of SRS's earlier lock\n"); fails++; }
    }
    checks++;
    if (!bn_power_ok(400, 399) || !bn_power_ok(400, 401) || bn_power_ok(400, 398) || bn_power_ok(400, BC_NONE)) { printf("  FAIL  bn_power_ok\n"); fails++; }
    /* 3.0 phase 11 triple check: "never above factory" against NVML's exact default in milliwatts; back to factory writes it */
    h = g; h.cap_default_w = 320; h.nv_default_mw = 320600; h.cap_w = 300;
    nvplan(&h, L, NW(w.has_power = 1, w.power_w = 321), 0, NULL, "above-factory");
    nvplan(&h, L, NW(w.has_power = 1, w.power_w = 320), 0, "P320", NULL);
    {
        bn_plan p;
        const char *c;
        char m[300];
        int k, okp = 0;
        bn_make(&h, L, NW(w.reset = 1), 0, &p, &c, m, sizeof m);
        for (k = 0; k < p.n; k++) if (p.op[k].op == BN_OP_POWER && p.op[k].a == 320 && p.op[k].b == 320600) okp = 1;
        checks++;
        if (!okp) { printf("  FAIL  NVIDIA back to factory does not write NVML's exact default (320600 mW)\n"); fails++; }
    }
    {   /* RTM fix p1-F21 / p2-F12: the service's own exact milliwatts (power_mw) - written as they are, also when the whole
           watts read the same; never above NVML's exact default; a power_mw that is not the same watts is not used */
        bn_plan p;
        const char *c;
        char m[300];
        int rc;
        h.cap_w = 250; h.cap_uw = 250000000LL;   /* the card: 250.000 W */
        rc = bn_make(&h, L, NW(w.has_power = 1, w.power_w = 250, w.power_mw = 250500), 0, &p, &c, m, sizeof m);
        checks++;
        if (rc || p.n != 1 || p.op[0].op != BN_OP_POWER || p.op[0].a != 250 || p.op[0].b != 250500) { printf("  FAIL  p1-F21: 250.5 W (250 W shown) is not written as 250500 mW\n"); fails++; }
        rc = bn_make(&h, L, NW(w.has_power = 1, w.power_w = 320, w.power_mw = 320900), 0, &p, &c, m, sizeof m);
        checks++;
        if (!rc || strcmp(c, "above-factory")) { printf("  FAIL  p1-F21: 320.9 W (above the exact default 320.6 W) is not refused\n"); fails++; }
        rc = bn_make(&h, L, NW(w.has_power = 1, w.power_w = 260, w.power_mw = 250500), 0, &p, &c, m, sizeof m);
        checks++;
        if (rc || p.n != 1 || p.op[0].b != 0) { printf("  FAIL  p1-F21: a power_mw of other watts is used\n"); fails++; }
        {   /* bn_restore puts the earlier milliwatts back */
            bc_card before = h, now = h;
            before.cap_w = 250; before.cap_uw = 250500000LL;
            now.cap_w = 240; now.cap_uw = 240000000LL;
            bn_make(&h, L, NW(w.has_power = 1, w.power_w = 240), 0, &p, &c, m, sizeof m);
            bn_restore(&now, &before, L, &p, &r, sk, sizeof sk);
            checks++;
            if (r.n != 1 || r.op[0].op != BN_OP_POWER || r.op[0].b != 250500) { printf("  FAIL  p1-F21: the put-back writes %d mW, not 250500\n", r.n ? r.op[0].b : -1); fails++; }
        }
    }
    /* the read-back tolerance: within 15 MHz, never rounded up past the ceiling */
    checks++;
    if (!bn_offset_ok(100, 105, 300) || !bn_offset_ok(100, 85, 300) || bn_offset_ok(100, 116, 300) || bn_offset_ok(300, 305, 300) || !bn_offset_ok(300, 295, 300) ||
        bn_offset_ok(100, BC_NONE, 300) || !bn_offset_ok(-50, -40, 300)) { printf("  FAIL  bn_offset_ok\n"); fails++; }
    /* the lock record is of this boot only, and inside 1 .. 99999 MHz */
    {
        char b1[] = "boot = 11111111-2222-3333-4444-555555555555\nmin = 1000\nmax = 2000\n", b2[sizeof b1], b3[] = "boot = x\nmin = 1000\nmax = 2000\nmin = 1\n";
        int mn, mx;
        memcpy(b2, b1, sizeof b1);
        checks++;
        if (bd_nv_lock_parse(b1, "11111111-2222-3333-4444-555555555555", &mn, &mx) || mn != 1000 || mx != 2000) { printf("  FAIL  a lock record of this boot\n"); fails++; }
        checks++;
        if (!bd_nv_lock_parse(b2, "aaaaaaaa-2222-3333-4444-555555555555", &mn, &mx)) { printf("  FAIL  a lock record of ANOTHER boot was believed\n"); fails++; }
        checks++;
        if (!bd_nv_lock_parse(b3, "x", &mn, &mx)) { printf("  FAIL  a lock record with two min lines was believed\n"); fails++; }
    }
#undef NW
}


/* ------------------------------------------------------------------ Task 6 (3.3): cpu.conf, the CPU agreement and the CPU floor */
#define CV BD_CPU_AGREEMENT_VERSION
static int cpu_parse(const char *text, int *agr, int *fl, int *fset, char *why, size_t n)
{
    char b[1024];
    snprintf(b, sizeof b, "%s", text);
    why[0] = 0;
    return bd_parse_cpu_conf(b, agr, fl, fset, "cpu.conf", why, n);
}

static void t_cpu_conf_ok(void)
{
    char t[200], why[300];
    int agr = -1, fl = 7, fs = -1;
    snprintf(t, sizeof t, "cpu_agreement = %d\ncpu_co_floor = -40\n", CV);
    checks++;
    if (cpu_parse(t, &agr, &fl, &fs, why, sizeof why) || agr != CV || fl != -40 || fs != 1) { printf("  FAIL  t_cpu_conf_ok: %d %d %d (%s)\n", agr, fl, fs, why); fails++; }
    /* nothing in it: no agreement, the default floor, not set */
    checks++;
    if (cpu_parse("# a comment\n\n", &agr, &fl, &fs, why, sizeof why) || agr != 0 || fl != BP_CPU_FLOOR_DEFAULT || fs != 0) { printf("  FAIL  t_cpu_conf_ok: an empty file (%d %d %d)\n", agr, fl, fs); fails++; }
    /* the limits are -50 .. 0 */
    checks++;
    if (cpu_parse("cpu_co_floor = -50\n", &agr, &fl, &fs, why, sizeof why) || fl != -50 || !fs ||
        cpu_parse("cpu_co_floor = 0\n", &agr, &fl, &fs, why, sizeof why) || fl != 0 || !fs) { printf("  FAIL  t_cpu_conf_ok: the floor's ends\n"); fails++; }
}

static void t_cpu_conf_reserved(void)
{
    static const char *const keys[] = { "cpu_ppt_max", "cpu_tdc_max", "cpu_edc_max", "cpu_tctl_max" };
    static const char *const vals[] = { "150", "100", "150", "85" };
    char t[400], why[300];
    int agr, fl, fs, i;
    t[0] = 0;
    for (i = 0; i < 4; i++) snprintf(t + strlen(t), sizeof t - strlen(t), "%s = %s\n", keys[i], vals[i]);
    checks++;
    if (cpu_parse(t, &agr, &fl, &fs, why, sizeof why) || agr != 0 || fs != 0) { printf("  FAIL  t_cpu_conf_reserved: chain D's four lines are not trusted (%s)\n", why); fails++; }
    for (i = 0; i < 4; i++) {
        char one[100];
        snprintf(one, sizeof one, "%s = %s\n%s = %s\n", keys[i], vals[i], keys[i], vals[i]);
        checks++;
        if (!cpu_parse(one, &agr, &fl, &fs, why, sizeof why) || !why[0]) { printf("  FAIL  t_cpu_conf_reserved: a second %s is accepted\n", keys[i]); fails++; }
        snprintf(one, sizeof one, "%s = 1x\n", keys[i]);
        checks++;
        if (!cpu_parse(one, &agr, &fl, &fs, why, sizeof why)) { printf("  FAIL  t_cpu_conf_reserved: %s = 1x is accepted\n", keys[i]); fails++; }
    }
    /* A and D's lines together, as D writes them */
    snprintf(t, sizeof t, "cpu_agreement = %d\ncpu_co_floor = -35\ncpu_ppt_max = 150\ncpu_tctl_max = 85\n", CV);
    checks++;
    if (cpu_parse(t, &agr, &fl, &fs, why, sizeof why) || agr != CV || fl != -35) { printf("  FAIL  t_cpu_conf_reserved: A's lines with D's (%s)\n", why); fails++; }
}

static void t_cpu_conf_version_param(void)
{
    char t[100], why[300];
    int agr, fl, fs;
    /* the file's version is compared with the build's, never with a literal */
    checks++;
    if (!bd_cpu_agreement_ok(CV, CV, why, sizeof why) || why[0]) { printf("  FAIL  t_cpu_conf_version_param: the build's own version is not accepted\n"); fails++; }
    checks++;
    if (bd_cpu_agreement_ok(0, CV, why, sizeof why) || !strstr(why, "not accepted")) { printf("  FAIL  t_cpu_conf_version_param: none is accepted (%s)\n", why); fails++; }
    checks++;
    snprintf(t, sizeof t, "cpu_agreement = %d\n", CV + 1);
    if (cpu_parse(t, &agr, &fl, &fs, why, sizeof why) || agr != CV + 1 || bd_cpu_agreement_ok(agr, CV, why, sizeof why) || !strstr(why, "not accepted (version")) {
        printf("  FAIL  t_cpu_conf_version_param: a newer version is accepted (%s)\n", why); fails++;
    }
#if BD_CPU_AGREEMENT_VERSION == 2
    /* the test build with the macro at 2: "cpu_agreement = 1" reads as not accepted, naming both numbers */
    checks++;
    if (cpu_parse("cpu_agreement = 1\n", &agr, &fl, &fs, why, sizeof why) || agr != 1 || bd_cpu_agreement_ok(agr, CV, why, sizeof why) ||
        strcmp(why, "not accepted (version 1; this build needs 2)")) { printf("  FAIL  t_cpu_conf_version_param: version 1 at 2: '%s'\n", why); fails++; }
#else
    checks++;
    snprintf(t, sizeof t, "cpu_agreement = %d\n", CV);
    if (cpu_parse(t, &agr, &fl, &fs, why, sizeof why) || !bd_cpu_agreement_ok(agr, CV, why, sizeof why)) { printf("  FAIL  t_cpu_conf_version_param: the file's version at the build's\n"); fails++; }
    checks++;
    bd_cpu_agreement_ok(CV + 1, CV, why, sizeof why);
    snprintf(t, sizeof t, "not accepted (version %d; this build needs %d)", CV + 1, CV);
    if (strcmp(why, t)) { printf("  FAIL  t_cpu_conf_version_param: the sentence '%s'\n", why); fails++; }
#endif
}

static void t_cpu_conf_bad(void)
{
    static const struct { const char *text, *why; } B[] = {
        { "cpu_co_floor = -30\ncpu_co_floor = -30\n", "once" },
        { "cpu_agreement = 1\ncpu_agreement = 1\n", "once" },
        { "cpu_co_floor = -51\n", "-50" },
        { "cpu_co_floor = 1\n", "-50" },
        { "cpu_foo = 1\n", "does not know" },
        { "cpu_agreement = 0\n", "version" },
        { "cpu_agreement = 1 x\n", "version" },
        { "cpu_co_floor = -30 x\n", "-50" },
        { "cpu_co_floor =\n", "-50" },
        { "cpu_co_floor\n", "name = value" },
        { "agreement = 1\n", "does not know" },           /* the GPU's keys are not this file's */
        { "voltage_floor_mv = -100\n", "does not know" },
        { "allowed_uids = 1000\n", "does not know" },
    };
    size_t i;
    char why[300];
    int agr, fl, fs;
    for (i = 0; i < sizeof B / sizeof B[0]; i++) {
        checks++;
        if (!cpu_parse(B[i].text, &agr, &fl, &fs, why, sizeof why) || !strstr(why, B[i].why) || !strstr(why, "cpu.conf")) {
            printf("  FAIL  t_cpu_conf_bad %zu: '%s' -> '%s' (wanted '%s')\n", i, B[i].text, why, B[i].why); fails++;
        }
    }
}

/* 3.2 compatibility: no new key in the two old files. A 3.2 settings file and a 3.2 limits file read exactly as before,
   and the new key of the CPU file is refused in both */
static void t_settings_unchanged(void)
{
    char s32[] = "# srs-burnerd settings (SRS Burner, the GPU service of SRS). Written by \"srs-burnerd --setup\";\nallowed_uids = 1000, 1001\nagreement = 1\n";
    char l32[] = "# srs-burnerd limits (SRS Burner).\nvoltage_floor_mv = -130\nsclk_ceiling_mhz = 1200\nallow_lact_override = 1\n";
    char l32b[] = "voltage_floor_mv = -130\ncpu_co_floor = -40\n", s32b[] = "allowed_uids = 1000\ncpu_agreement = 1\n";
    unsigned u[8];
    int ag = -1, k;
    char why[300];
    bp_limits L;
    checks++;
    k = bd_parse_settings(s32, u, 8, &ag, "x", why, sizeof why);
    if (k != 2 || u[0] != 1000 || u[1] != 1001 || ag != 1) { printf("  FAIL  t_settings_unchanged: a 3.2 settings file (%d, %d)\n", k, ag); fails++; }
    checks++;
    if (bp_limits_parse(l32, &L, why, sizeof why) || L.floor_mv != -130 || L.ceiling_mhz != 1200 || !L.allow_lact_override || strcmp(L.floor_source, "file")) {
        printf("  FAIL  t_settings_unchanged: a 3.2 limits file (%s)\n", why); fails++;
    }
    /* the CPU keys are in neither */
    checks++;
    if (!bp_limits_parse(l32b, &L, why, sizeof why)) { printf("  FAIL  t_limits_rejects_cpu_key: cpu_co_floor in limits.conf is accepted\n"); fails++; }
    checks++;
    ag = 0;
    if (bd_parse_settings(s32b, u, 8, &ag, "x", why, sizeof why) != -1) { printf("  FAIL  t_limits_rejects_cpu_key: cpu_agreement in srs-burnerd.conf is accepted\n"); fails++; }
    {   /* the three limits the window's dialog loops over are the same three as in 3.2, and the CPU floor is not among them */
        int i, bad = BP_LIM_N != 3;
        for (i = 0; i < BP_LIM_N; i++) if (strstr(bp_limit_names[i], "cpu")) bad = 1;
        checks++;
        if (bad) { printf("  FAIL  t_settings_unchanged: bp_limit_names changed\n"); fails++; }
    }
}

/* the one writer's text editing (bd_cpu_conf_put reads the file, calls this, writes): other lines stay byte for byte */
static void t_conf_put(void)
{
    char out[1024], in[400], want[400];
    int n;
    snprintf(in, sizeof in, "# my note\ncpu_agreement = %d\ncpu_ppt_max = 150\n  cpu_tctl_max   =   85  \n", CV);
    n = bd_cpu_conf_edit(in, strlen(in), "cpu_co_floor", "-40", out, sizeof out);
    snprintf(want, sizeof want, "%scpu_co_floor = -40\n", in);
    checks++;
    if (n != (int)strlen(want) || memcmp(out, want, (size_t)n)) { printf("  FAIL  t_conf_put: a new line goes last, the others stay: '%.*s'\n", n, out); fails++; }
    /* change it in place */
    snprintf(in, sizeof in, "cpu_co_floor = -40\ncpu_ppt_max = 150\n");
    n = bd_cpu_conf_edit(in, strlen(in), "cpu_co_floor", "-35", out, sizeof out);
    checks++;
    if (n != (int)strlen("cpu_co_floor = -35\ncpu_ppt_max = 150\n") || memcmp(out, "cpu_co_floor = -35\ncpu_ppt_max = 150\n", (size_t)n)) { printf("  FAIL  t_conf_put: change in place: '%.*s'\n", n, out); fails++; }
    /* remove it; the other lines are untouched, also a D line with odd blanks */
    snprintf(in, sizeof in, "a = 1\ncpu_co_floor = -40\n  cpu_tctl_max   =   85  \n");
    n = bd_cpu_conf_edit(in, strlen(in), "cpu_co_floor", NULL, out, sizeof out);
    checks++;
    if (n != (int)strlen("a = 1\n  cpu_tctl_max   =   85  \n") || memcmp(out, "a = 1\n  cpu_tctl_max   =   85  \n", (size_t)n)) { printf("  FAIL  t_conf_put: remove: '%.*s'\n", n, out); fails++; }
    /* a missing line removed: unchanged; a file with no final newline gets one before the new line */
    n = bd_cpu_conf_edit("x = 1", 5, "cpu_co_floor", NULL, out, sizeof out);
    checks++;
    if (n != 5 || memcmp(out, "x = 1", 5)) { printf("  FAIL  t_conf_put: removing a missing line changed the text\n"); fails++; }
    n = bd_cpu_conf_edit("x = 1", 5, "cpu_co_floor", "-40", out, sizeof out);
    checks++;
    if (n != (int)strlen("x = 1\ncpu_co_floor = -40\n") || memcmp(out, "x = 1\ncpu_co_floor = -40\n", (size_t)n)) { printf("  FAIL  t_conf_put: no final newline\n"); fails++; }
    /* key names that only start like it are other keys */
    n = bd_cpu_conf_edit("cpu_co_floor_x = 1\n", 19, "cpu_co_floor", NULL, out, sizeof out);
    checks++;
    if (n != 19) { printf("  FAIL  t_conf_put: a longer key name was removed\n"); fails++; }
    /* too small an output buffer: refused, not cut */
    checks++;
    if (bd_cpu_conf_edit("x = 1\n", 6, "cpu_co_floor", "-40", out, 8) != -1) { printf("  FAIL  t_conf_put: a small buffer\n"); fails++; }
}


/* the one floor formatter: the GPU floor's words are 3.0's (the window's dialog shows them), the CPU's are its own, both end in
   the way back with THEIR limit name; the CPU floor loosens only below -30 */
static void t_floor_warning(void)
{
    char a[1600], b[1600], c[1600];
    bp_limit_warning(a, sizeof a, BP_LIM_FLOOR, -130, "/usr/lib/srs/srs-burnerd");
    bp_floor_warning(b, sizeof b, BP_FLOOR_GPU, -130, "voltage-floor", "/usr/lib/srs/srs-burnerd");
    bp_floor_warning(c, sizeof c, BP_FLOOR_CPU, -40, "cpu-co-floor", "/usr/lib/srs/srs-burnerd");
    checks++;
    if (strcmp(a, b) || !strstr(a, "MOVE THE UNDERVOLT FLOOR TO -130 mV?  (default -110 mV)") || !strstr(a, "--set-limit voltage-floor=default") ||
        !strstr(a, "outside its factory\nsettings may not be covered")) { printf("  FAIL  t_floor_warning: the GPU floor's words changed:\n%s", a); fails++; }
    checks++;
    if (!strstr(c, "MOVE THE CPU CURVE OPTIMIZER FLOOR TO -40?  (default -30)") || !strstr(c, "--set-limit cpu-co-floor=default") || !strstr(c, "the CPU outside its factory")) {
        printf("  FAIL  t_floor_warning: the CPU floor's words:\n%s", c); fails++;
    }
    checks++;
    if (!bp_floor_loosens(BP_FLOOR_CPU, -31) || bp_floor_loosens(BP_FLOOR_CPU, -30) || bp_floor_loosens(BP_FLOOR_CPU, -25) || !bp_floor_loosens(BP_FLOOR_GPU, -111) ||
        bp_floor_loosens(BP_FLOOR_GPU, -110)) { printf("  FAIL  t_floor_warning: bp_floor_loosens\n"); fails++; }
}

/* ------------------------------------------------------------------ (3.3, Task 7) the CPU CO session's requests and record */
/* one CPU request: accepted (want_err NULL; method and the fields checked) or refused with a sentence holding want_err */
static void creq(const char *line, const char *want_err, int method, int core, int co, int has_floor, int floor, int ign)
{
    bd_request rq;
    char err[800];
    int rc = bd_parse(line, strlen(line), &rq, err, sizeof err);
    checks++;
    if (want_err) {
        if (!rc || !strstr(err, want_err)) { printf("  FAIL  %s -> %s (wanted a refusal with '%s')\n", line, rc ? err : "accepted", want_err); fails++; }
        return;
    }
    if (rc || rq.method != method || (core >= 0 && (rq.co_core != core || rq.co_value != co)) || rq.has_co_floor != has_floor ||
        (has_floor && rq.co_floor != floor) || rq.ignore_smu_tool != ign) {
        printf("  FAIL  %s -> %s (method %d core %d co %d floor %d/%d ignore %d)\n", line, rc ? err : "accepted", rq.method, rq.co_core, rq.co_value,
               rq.has_co_floor, rq.co_floor, rq.ignore_smu_tool);
        fails++;
    }
}
#define TOK "\"session\":\"0123456789abcdef0123456789abcdef\""
static void t_parse_cpu_methods(void)
{
    bd_request rq;
    char err[800];
    static const char *const names[] = { "cpu_co_read", "cpu_co_session_begin", "cpu_co_set", "cpu_co_heartbeat", "cpu_co_session_end", NULL };
    int i;
    creq("{\"method\":\"cpu_co_session_begin\"}", NULL, BDM_CPU_SESSION_BEGIN, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_begin\",\"co_floor\":-20,\"ignore_smu_tool\":true}", NULL, BDM_CPU_SESSION_BEGIN, -1, 0, 1, -20, 1);
    creq("{\"method\":\"cpu_co_session_begin\",\"co_floor\":0}", NULL, BDM_CPU_SESSION_BEGIN, -1, 0, 1, 0, 0);
    creq("{\"method\":\"cpu_co_session_begin\",\"co_floor\":-50,\"ignore_smu_tool\":false}", NULL, BDM_CPU_SESSION_BEGIN, -1, 0, 1, -50, 0);
    creq("{\"method\":\"cpu_co_session_begin\",\"co_floor\":1}", "the field co_floor", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_begin\",\"co_floor\":-51}", "the field co_floor", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_begin\",\"co_floor\":-20.5}", "the field co_floor", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_begin\",\"co_floor\":\"-20\"}", "the field co_floor", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_begin\",\"ignore_smu_tool\":1}", "the field ignore_smu_tool", 0, -1, 0, 0, 0, 0);
    /* (Task 8 fix round 1, I1) accept_current: begin only, true / false */
    creq("{\"method\":\"cpu_co_session_begin\",\"accept_current\":1}", "the field accept_current", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_begin\",\"accept_current\":\"yes\"}", "the field accept_current", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":3,\"co\":-28,\"accept_current\":true}", "unknown request field: accept_current", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_heartbeat\"," TOK ",\"accept_current\":true}", "unknown request field: accept_current", 0, -1, 0, 0, 0, 0);
    {
        const char *const ok_lines[] = { "{\"method\":\"cpu_co_session_begin\",\"accept_current\":true}", "{\"method\":\"cpu_co_session_begin\",\"accept_current\":false}",
                                         "{\"method\":\"cpu_co_session_begin\"}" };
        int want[3] = { 1, 0, 0 }, j;
        for (j = 0; j < 3; j++) {
            int rc2 = bd_parse(ok_lines[j], strlen(ok_lines[j]), &rq, err, sizeof err);
            checks++;
            if (rc2 || rq.method != BDM_CPU_SESSION_BEGIN || rq.accept_current != want[j]) { printf("  FAIL  %s -> %s (accept_current %d)\n", ok_lines[j], rc2 ? err : "accepted", rq.accept_current); fails++; }
        }
    }
    creq("{\"method\":\"cpu_co_session_begin\"," TOK "}", "unknown request field: session", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_begin\",\"mask\":0}", "unknown request field: mask", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_begin\",\"msg\":6}", "unknown request field: msg", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":3,\"co\":-28}", NULL, BDM_CPU_SET, 3, -28, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":0,\"co\":50,\"ignore_smu_tool\":true}", NULL, BDM_CPU_SET, 0, 50, 0, 0, 1);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":255,\"co\":-50}", NULL, BDM_CPU_SET, 255, -50, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\",\"core\":3,\"co\":-28}", "the field session is required", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"co\":-28}", "the field core is required", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":3}", "the field co is required", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":3,\"co\":51}", "the field co must", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":3,\"co\":-51}", "the field co must", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":-1,\"co\":-28}", "the field core must", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":256,\"co\":-28}", "the field core must", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":3.0,\"co\":-28}", "the field core must", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":\"3\",\"co\":-28}", "the field core must", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":3,\"co\":-2e1}", "the field co must", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":3,\"co\":-28,\"mask\":0}", "unknown request field: mask", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\"," TOK ",\"core\":3,\"co\":-28,\"co_floor\":-20}", "unknown request field: co_floor", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_set\",\"session\":\"0123\",\"core\":3,\"co\":-28}", "the field session must", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_heartbeat\"," TOK "}", NULL, BDM_CPU_HEARTBEAT, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_heartbeat\"}", "the field session is required", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_heartbeat\"," TOK ",\"core\":1}", "unknown request field: core", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_end\"," TOK "}", NULL, BDM_CPU_SESSION_END, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_end\"}", "the field session is required", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_session_end\"," TOK ",\"restore\":\"keep\"}", "unknown request field: restore", 0, -1, 0, 0, 0, 0);
    creq("{\"method\":\"cpu_co_read\",\"core\":2,\"co\":-30}", "unknown request field", 0, -1, 0, 0, 0, 0);
    checks++;
    if (!(BDM_IS_CPU(BDM_CPU_SESSION_BEGIN) && BDM_IS_CPU(BDM_CPU_SET) && BDM_IS_CPU(BDM_CPU_HEARTBEAT) && BDM_IS_CPU(BDM_CPU_SESSION_END)) ||
        BDM_IS_CPU(BDM_CPU_CO_READ) || BDM_CPU_SESSION_BEGIN != BDM_CPU_CO_READ + 1 || BDM_IS_WRITE(BDM_CPU_SET) || BDM_IS_SESSION(BDM_CPU_SET)) {
        printf("  FAIL  t_parse_cpu_methods: the BDM_* values / BDM_IS_CPU range\n"); fails++;
    }
    /* F23: the unknown-method sentence names every method, the four CPU ones included - also after a long unknown name, in a
       buffer of bd_answer's size (BD_ERR_MAX) */
    {
        char e2[BD_ERR_MAX];
        const char *lng = "{\"method\":\"cpu_co_this_is_a_very_long_method_xyz\"}";   /* (a 41-letter name: shown cut at 40 + "...") */
        checks++;
        if (!bd_parse(lng, strlen(lng), &rq, e2, sizeof e2) || !strstr(e2, "unknown method: cpu_co_this_is_a_very_long_method_xy")) { printf("  FAIL  unknown method: %s\n", e2); fails++; }
        for (i = 0; names[i]; i++) {
            checks++;
            if (!strstr(e2, names[i])) { printf("  FAIL  the unknown-method sentence does not name %s: %s\n", names[i], e2); fails++; }
        }
        checks++;
        if (strlen(e2) + 1 >= sizeof e2 || !strstr(e2, "cpu_co_session_end)")) { printf("  FAIL  the unknown-method sentence is cut (%zu bytes)\n", strlen(e2)); fails++; }
    }
    (void)err;
}

/* the record cpu-co-session (key = value lines): every field once, each well formed */
static const char *const rec_lines[] = {
    "boot = 0123abcd-4567-89ab-cdef-0123456789ab\n", "uid = 1000\n", "token = 0123456789abcdef0123456789abcdef\n", "pub = 0123456789abcdef\n",
    "floor = -30\n", "cap = 0\n", "start = 0:-10,1:-10,2:-10,3:-10,4:-10,5:-35,6:3,7:-10\n",
    "cur = 0:-10,1:-10,2:-10,3:-28,4:-10,5:-35,6:3,7:-10\n", "phase = applied\n", "write_core = 3\n", "write_co = -28\n",
    "hb_boot_ms = 123456\n", "tools = ZenTune, RyzenAdj\n", NULL };
static void rec_build(char *b, size_t n, int skip, int dup, const char *swap_key, const char *swap_line, const char *extra)
{
    size_t l = (size_t)snprintf(b, n, "# srs-burnerd CPU CO session\n");
    int i;
    for (i = 0; rec_lines[i]; i++) {
        const char *ln = rec_lines[i];
        if (i == skip) continue;
        if (swap_key && !strncmp(ln, swap_key, strlen(swap_key)) && ln[strlen(swap_key)] == ' ') ln = swap_line;
        l += (size_t)snprintf(b + l, n - l, "%s", ln);
        if (i == dup) l += (size_t)snprintf(b + l, n - l, "%s", ln);
    }
    if (extra) snprintf(b + l, n - l, "%s", extra);
}
static void rec_want(const char *what, int want, int skip, int dup, const char *key, const char *line, const char *extra)
{
    char b[4096], why[300] = "";
    int r;
    rec_build(b, sizeof b, skip, dup, key, line, extra);
    r = bcp_record_ok(b, why, sizeof why);
    checks++;
    if (r != want || (r && !why[0])) { printf("  FAIL  t_bcp_record_ok %s: %d (%s), wanted %d\n", what, r, why, want); fails++; }
}
static void t_bcp_record_ok(void)
{
    static const struct { const char *key, *line; } bad[] = {
        { "boot", "boot = ../etc\n" }, { "boot", "boot = \n" }, { "uid", "uid = x\n" }, { "uid", "uid = 4294967295\n" }, { "uid", "uid = -1\n" },
        { "token", "token = 0123\n" }, { "token", "token = 0123456789ABCDEF0123456789ABCDEF\n" }, { "pub", "pub = 0123456789abcdeg\n" },
        { "floor", "floor = 1\n" }, { "floor", "floor = -51\n" }, { "floor", "floor = x\n" }, { "cap", "cap = 1\n" }, { "cap", "cap = -31\n" },
        { "start", "start = 0:-10,0:-10\n" }, { "start", "start = 0:-60,1:-10,2:-10,3:-10,4:-10,5:-35,6:3,7:-10\n" }, { "start", "start = \n" },
        { "start", "start = 0:-10,1:-10,2:-10,3:-10,4:-10,5:-35,6:3,7:-10,\n" }, { "start", "start = 1:-10,0:-10,2:-10,3:-10,4:-10,5:-35,6:3,7:-10\n" },
        { "cur", "cur = 0:-10,1:-10,2:-10,3:-28,4:-10,5:-35,6:3\n" }, { "cur", "cur = 0:-10,1:-10,2:-10,3:-31,4:-10,5:-35,6:3,7:-10\n" },
        { "cur", "cur = 0:-10,1:-10,2:-10,3:-28,4:-10,5:-35,6:-5,7:-10\n" }, { "cur", "cur = 0:-10,1:-10,2:-10,3:2,4:-10,5:-35,6:3,7:-10\n" },
        { "cur", "cur = 0:-10,1:-10,2:-10,3:-28,4:-10,5:-35,8:3,7:-10\n" }, { "phase", "phase = done\n" }, { "write_core", "write_core = 9\n" },
        { "write_core", "write_core = -1\n" }, { "write_co", "write_co = 5\n" }, { "write_co", "write_co = -51\n" }, { "hb_boot_ms", "hb_boot_ms = -1\n" },
        { "hb_boot_ms", "hb_boot_ms = 12x\n" }, { "tools", "tools = a;b\n" },
        { "start", "start = ,0:-10,1:-10,2:-10,3:-10,4:-10,5:-35,6:3,7:-10\n" },   /* (fix round 1, M3: a leading comma) */ { "tools", "tools = \n" }, { "uid", "uid=1000\n" },
    };
    char b[4096], why[300];
    size_t k;
    int i;
    rec_want("good", 0, -1, -1, NULL, NULL, NULL);
    rec_want("no tools (-)", 0, -1, -1, "tools", "tools = -\n", NULL);
    rec_want("phase writing", 0, -1, -1, "phase", "phase = writing\n", NULL);
    rec_want("(Task 8) phase returning, the return's own write named (the kept evidence of a failed return)", 0, -1, -1, "phase", "phase = returning\n", NULL);
    {   /* phase open, no write yet: write_core -1, write_co 0, cur = start */
        static const char open_rec[] = "boot = 0123abcd-4567-89ab-cdef-0123456789ab\nuid = 1000\ntoken = 0123456789abcdef0123456789abcdef\n"
            "pub = 0123456789abcdef\nfloor = -30\ncap = 0\nstart = 0:-10,1:-10\ncur = 0:-10,1:-10\nphase = open\nwrite_core = -1\n"
            "write_co = 0\nhb_boot_ms = 0\ntools = -\n";
        checks++;
        if (bcp_record_ok(open_rec, why, sizeof why)) { printf("  FAIL  t_bcp_record_ok: phase open: %s\n", why); fails++; }
    }
    for (i = 0; rec_lines[i]; i++) {
        char what[64];
        snprintf(what, sizeof what, "without line %d", i);
        rec_want(what, -1, i, -1, NULL, NULL, NULL);
        snprintf(what, sizeof what, "line %d twice", i);
        rec_want(what, -1, -1, i, NULL, NULL, NULL);
    }
    for (k = 0; k < sizeof bad / sizeof bad[0]; k++) rec_want(bad[k].line, -1, -1, -1, bad[k].key, bad[k].line, NULL);
    rec_want("an unknown key", -1, -1, -1, NULL, NULL, "colour = red\n");
    rec_want("a line that is not name = value", -1, -1, -1, NULL, NULL, "just words\n");
    /* phase open with a write named, or writing without a core: not one this service writes */
    rec_build(b, sizeof b, -1, -1, "phase", "phase = open\n", NULL);
    checks++;
    if (bcp_record_ok(b, why, sizeof why) != -1) { printf("  FAIL  t_bcp_record_ok: phase open with write_core 3 accepted\n"); fails++; }
    checks++;
    if (bcp_record_ok("", why, sizeof why) != -1 || bcp_record_ok("# only a comment\n", why, sizeof why) != -1) { printf("  FAIL  t_bcp_record_ok: an empty record\n"); fails++; }
    /* (IR-2 c) the stub ext's key: unknown without the ext; with it, accepted, refused, and rec_final's all-or-none */
    rec_want("the stub's key, no ext registered", -1, -1, -1, NULL, NULL, "stub_key = 1\n");
    bcp_register_ext(bcp_test_stub_ext());
    rec_want("the stub's key, ext registered", 0, -1, -1, NULL, NULL, "stub_key = 1\n");
    rec_want("the stub's key refused by it", -1, -1, -1, NULL, NULL, "stub_key = 2\n");
    rec_want("the stub's rec_final (no stub_key)", -1, -1, -1, NULL, NULL, NULL);
    {   /* (fix round 1, M2) a record refused early, after the stub saw its key, must not leave that key counted for the next one */
        char b2[4096];
        rec_build(b2, sizeof b2, -1, -1, "boot", "boot = ../etc\n", NULL);
        memmove(b2 + 13, b2, strlen(b2) + 1);
        memcpy(b2, "stub_key = 1\n", 13);
        checks++;
        if (bcp_record_ok(b2, why, sizeof why) != -1) { printf("  FAIL  t_bcp_record_ok: the early-refused record was trusted\n"); fails++; }
        rec_want("the good record WITHOUT stub_key, right after", -1, -1, -1, NULL, NULL, NULL);
    }
    bcp_register_ext(NULL);
    rec_want("good again after the ext is gone", 0, -1, -1, NULL, NULL, NULL);
}

/* (Task 8 fix round 1, M1) no watchdog thread running: begin is refused (busy) before anything touches the SMU - a session nothing
   could time out is never opened */
static void unit_cpu_gates(bd_cpu_gates *g) { g->conf_ok = 1; g->floor = BP_CPU_FLOOR_DEFAULT; snprintf(g->floor_source, sizeof g->floor_source, "default"); g->agreement = BD_CPU_AGREEMENT_VERSION; }
static void t_begin_no_thread(void)
{
    bcp_conf cc;
    bd_ctx ctx;
    bd_request rq;
    bd_buf o = { 0 };
    char err[200];
    const char *line = "{\"method\":\"cpu_co_session_begin\"}";
    memset(&cc, 0, sizeof cc);
    cc.root = "/nonexistent/srs-unit-root";
    cc.gates = unit_cpu_gates;
    cc.test_build = 1;
    bcp_configure(&cc);
    bcp_forget_all();
    memset(&ctx, 0, sizeof ctx);
    ctx.uid = 1000;
    checks++;
    if (bd_parse(line, strlen(line), &rq, err, sizeof err)) { printf("  FAIL  t_begin_no_thread: parse %s\n", err); fails++; return; }
    bcp_answer(&ctx, &rq, &o);
    if (!o.b || !strstr(o.b, "\"code\":\"busy\"") || !strstr(o.b, "watchdog")) { printf("  FAIL  t_begin_no_thread: %s\n", o.b ? o.b : "(nothing)"); fails++; }
    bd_buf_free(&o);
    bcp_configure(NULL);
}

/* (IR-2 b) bcp_dispatch_ext: A's session check first; a wrong token never reaches the ext */
static void t_dispatch_ext(void)
{
    bd_ctx ctx;
    bd_request rq;
    bd_buf o = { 0 };
    char err[300];
    const char *line = "{\"method\":\"cpu_co_heartbeat\"," TOK "}";
    memset(&ctx, 0, sizeof ctx);
    ctx.uid = 1000;
    bcp_forget_all();
    bcp_register_ext(bcp_test_stub_ext());
    if (bd_parse(line, strlen(line), &rq, err, sizeof err)) { printf("  FAIL  t_dispatch_ext: %s\n", err); fails++; return; }
    bcp_dispatch_ext(&ctx, &rq, &o);
    checks++;
    if (!o.b || !strstr(o.b, "\"ok\":false") || !strstr(o.b, "\"code\":\"no-session\"") || bcp_test_stub_dispatched() != 0) {
        printf("  FAIL  t_dispatch_ext: a wrong token: %s (stub called %d times)\n", o.b ? o.b : "(nothing)", bcp_test_stub_dispatched()); fails++;
    }
    checks++;
    if (bcp_co_touched() != 0) { printf("  FAIL  t_dispatch_ext: bcp_co_touched without a session\n"); fails++; }
    bcp_register_ext(NULL);
    bd_buf_free(&o);
}
#undef TOK

/* ------------------------------------------------------------------ chain D Task 5 (4.0): the PBO limit keys of cpu.conf, read by D's own parser */
static int cpu_lim_parse(const char *text, bd_cpu_lim *l, char *why, size_t n)
{
    char b[1024];
    snprintf(b, sizeof b, "%s", text);
    why[0] = 0;
    return bd_parse_cpu_conf_lim(b, l, "cpu.conf", why, n);
}

static void t_cpu_conf_limits_ok(void)
{
    char why[300], b[1024];
    bd_cpu_lim l;
    int agr = -1, fl = 0, fs = 0;
    const char *t = "cpu_agreement = 2\ncpu_ppt_max = 150\ncpu_tctl_max = 85\n";
    /* through A's parser first (it edits the buffer in place), then D's: D's gets the buffer put back (bd_cpu_conf_unsplit) */
    snprintf(b, sizeof b, "%s", t);
    checks++;
    if (bd_parse_cpu_conf(b, &agr, &fl, &fs, "cpu.conf", why, sizeof why) || agr != 2) { printf("  FAIL  t_cpu_conf_limits_ok: A's parse (%s)\n", why); fails++; }
    bd_cpu_conf_unsplit(b, strlen(t));
    checks++;
    if (strcmp(b, t)) { printf("  FAIL  t_cpu_conf_limits_ok: the buffer is not put back after A's parse\n"); fails++; }
    checks++;
    if (bd_parse_cpu_conf_lim(b, &l, "cpu.conf", why, sizeof why) || l.lim_set[CS_LIM_PPT] != 1 || l.lim_max[CS_LIM_PPT] != 150 || l.lim_set[CS_LIM_TCTL] != 1 ||
        l.lim_max[CS_LIM_TCTL] != 85 || l.lim_set[CS_LIM_TDC] || l.lim_set[CS_LIM_EDC] || l.lim_max[CS_LIM_TDC] != BD_LIM_DEFAULT_TDC ||
        l.lim_max[CS_LIM_EDC] != BD_LIM_DEFAULT_EDC) { printf("  FAIL  t_cpu_conf_limits_ok: D's parse (%s)\n", why); fails++; }
    /* the ends: the floors and the top of each range, and a CRLF file */
    checks++;
    if (cpu_lim_parse("cpu_ppt_max = 40\ncpu_tdc_max = 30\ncpu_edc_max = 40\ncpu_tctl_max = 60\n", &l, why, sizeof why) || l.lim_max[0] != 40 || l.lim_max[1] != 30 || l.lim_max[2] != 40 || l.lim_max[3] != 60 ||
        cpu_lim_parse("cpu_ppt_max = 1000\r\ncpu_tdc_max = 500\r\ncpu_edc_max = 500\r\ncpu_tctl_max = 115\r\n", &l, why, sizeof why) || l.lim_max[0] != 1000 || l.lim_max[3] != 115)
        { printf("  FAIL  t_cpu_conf_limits_ok: the ends (%s)\n", why); fails++; }
    /* nothing set: every limit at its default */
    checks++;
    if (cpu_lim_parse("cpu_agreement = 2\n", &l, why, sizeof why) || l.lim_set[0] || l.lim_set[1] || l.lim_set[2] || l.lim_set[3] || l.lim_max[0] != BD_LIM_DEFAULT_PPT) { printf("  FAIL  t_cpu_conf_limits_ok: none set\n"); fails++; }
}

static void t_cpu_conf_limits_bad(void)
{
    static const struct { const char *t, *why; } B[] = {
        { "cpu_ppt_max = 0\n", "cpu_ppt_max" },
        { "cpu_ppt_max = 30\n", "lowest 40" },               /* below the floor (L13) */
        { "cpu_ppt_max = 1001\n", "cpu_ppt_max" },
        { "cpu_tdc_max = 29\n", "lowest 30" },
        { "cpu_edc_max = 39\n", "lowest 40" },
        { "cpu_edc_max = 501x\n", "cpu_edc_max" },
        { "cpu_tctl_max = 200\n", "cpu_tctl_max" },
        { "cpu_tctl_max = 116\n", "cpu_tctl_max" },
        { "cpu_tctl_max = 59\n", "lowest 60" },
        { "cpu_tctl_max = 55\n", "lowest 60" },
        { "cpu_ppt_max = 150 junk\n", "cpu_ppt_max" },       /* trailing garbage */
        { "cpu_ppt_max = -5\n", "cpu_ppt_max" },
        { "cpu_ppt_max =\n", "cpu_ppt_max" },
        { "cpu_ppt_max = 4294967446\n", "cpu_ppt_max" },       /* 2^32 + 150: no wrap into range */
        { "cpu_ppt_max = -4294967146\n", "cpu_ppt_max" },
        { "cpu_ppt_max = 99999999999999999999\n", "cpu_ppt_max" },
        { "cpu_ppt_max = 0x96\n", "cpu_ppt_max" },
        { "cpu_ppt_max = 1e2\n", "cpu_ppt_max" },
        { "cpu_ppt_max = 150.0\n", "cpu_ppt_max" },
        { "cpu_ppt_max = 0000000000000000000000000000000000000000000000000000000000000150\n", "cpu_ppt_max" },   /* 64+ bytes */
        { "cpu_ppt_max = +150\n", "no sign" },
        { "cpu_tdc_max = 0150\n", "no leading 0" },
        { "cpu_edc_max = 150\ncpu_edc_max = 150\n", "once" },    /* a duplicate D key */
    };
    size_t i;
    char why[300];
    bd_cpu_lim l;
    for (i = 0; i < sizeof B / sizeof B[0]; i++) {
        checks++;
        if (!cpu_lim_parse(B[i].t, &l, why, sizeof why) || !strstr(why, B[i].why)) { printf("  FAIL  t_cpu_conf_limits_bad %zu: '%s' -> '%s' (wanted a refusal with '%s')\n", i, B[i].t, why, B[i].why); fails++; }
    }
    checks++;
    if (BP_LIM_N != 3) { printf("  FAIL  t_cpu_conf_limits_bad: the GPU limits are not three (%d)\n", BP_LIM_N); fails++; }
    /* A's parser still refuses a duplicate and an unknown key, as before */
    {
        char b[200];
        int agr, fl, fs;
        snprintf(b, sizeof b, "cpu_ppt_max = 150\ncpu_ppt_max = 150\n");
        checks++;
        if (!bd_parse_cpu_conf(b, &agr, &fl, &fs, "cpu.conf", why, sizeof why)) { printf("  FAIL  t_cpu_conf_limits_bad: A's parser accepts a duplicate\n"); fails++; }
        snprintf(b, sizeof b, "cpu_fan_min = 30\n");
        checks++;
        if (!bd_parse_cpu_conf(b, &agr, &fl, &fs, "cpu.conf", why, sizeof why)) { printf("  FAIL  t_cpu_conf_limits_bad: A's parser accepts cpu_fan_min\n"); fails++; }
    }
}

static void t_cpu_conf_a_file(void)
{
    char b[200], why[300];
    bd_cpu_lim l;
    int agr = -1, fl = 0, fs = -1, i;
    snprintf(b, sizeof b, "cpu_agreement = 1\ncpu_co_floor = -40\n");
    checks++;
    if (bd_parse_cpu_conf(b, &agr, &fl, &fs, "cpu.conf", why, sizeof why) || agr != 1 || fl != -40 || fs != 1) { printf("  FAIL  t_cpu_conf_a_file: A's parse changed (%d %d %d)\n", agr, fl, fs); fails++; }
    bd_cpu_conf_unsplit(b, strlen("cpu_agreement = 1\ncpu_co_floor = -40\n"));
    checks++;
    if (bd_parse_cpu_conf_lim(b, &l, "cpu.conf", why, sizeof why)) { printf("  FAIL  t_cpu_conf_a_file: D's parse of A's file (%s)\n", why); fails++; }
    for (i = 0; i < CS_LIM_N; i++) {
        checks++;
        if (l.lim_set[i]) { printf("  FAIL  t_cpu_conf_a_file: limit %d reads as set\n", i); fails++; }
    }
}

static void t_cpu_conf_a_fixtures(void)
{
    /* D's own fixture with the in-range values A's fixtures use (150 / 100 / 150 / 85); A's fixtures are not read */
    char why[300];
    bd_cpu_lim l;
    checks++;
    if (cpu_lim_parse("cpu_agreement = 2\ncpu_co_floor = -35\ncpu_ppt_max = 150\ncpu_tdc_max = 100\ncpu_edc_max = 150\ncpu_tctl_max = 85\n", &l, why, sizeof why) ||
        l.lim_max[CS_LIM_PPT] != 150 || l.lim_max[CS_LIM_TDC] != 100 || l.lim_max[CS_LIM_EDC] != 150 || l.lim_max[CS_LIM_TCTL] != 85 ||
        !l.lim_set[0] || !l.lim_set[1] || !l.lim_set[2] || !l.lim_set[3]) { printf("  FAIL  t_cpu_conf_a_fixtures: %s\n", why); fails++; }
    /* the agreement of this build is 2 (a v1 acceptance never unlocks a write: bd_cpu_agreement_ok compares it with the constant) */
    checks++;
    if (BD_CPU_AGREEMENT_VERSION != 2 || bd_cpu_agreement_ok(1, BD_CPU_AGREEMENT_VERSION, why, sizeof why) || !strstr(why, "version 1")) { printf("  FAIL  t_cpu_conf_a_fixtures: version 1 unlocks (%s)\n", why); fails++; }
}

/* ==== chain D (4.0 CPU writes) Task 6: cpu_boost_set / cpu_limits_set requests and the record's boost tier ==== */
#define DTOK "\"session\":\"0123456789abcdef0123456789abcdef\""
static void breq(const char *line, const char *want_err, int method, int has_boost, int boost, const char *epp, int has_max, int max_mhz, int has_core, int core, int ign)
{
    bd_request rq;
    char err[BD_ERR_MAX];
    int rc = bd_parse(line, strlen(line), &rq, err, sizeof err);
    checks++;
    if (want_err) {
        if (!rc || !strstr(err, want_err)) { printf("  FAIL  %s -> %s (wanted a refusal with '%s')\n", line, rc ? err : "accepted", want_err); fails++; }
        return;
    }
    if (rc || rq.method != method || rq.has_boost != has_boost || (has_boost && rq.boost != boost) || strcmp(rq.epp, epp) || rq.has_max != has_max ||
        (has_max && rq.max_mhz != max_mhz) || rq.has_core != has_core || (has_core && rq.co_core != core) || rq.ignore_pstate_tool != ign) {
        printf("  FAIL  %s -> %s (method %d boost %d/%d epp '%s' max %d/%d core %d/%d ignore %d)\n", line, rc ? err : "accepted", rq.method, rq.has_boost,
               rq.boost, rq.epp, rq.has_max, rq.max_mhz, rq.has_core, rq.co_core, rq.ignore_pstate_tool);
        fails++;
    }
}
static void t_parse_cpu_boost(void)
{
    bd_request rq;
    char err[BD_ERR_MAX];
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"boost\":false}", NULL, BDM_CPU_BOOST_SET, 1, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"boost\":true,\"ignore_pstate_tool\":true}", NULL, BDM_CPU_BOOST_SET, 1, 1, "", 0, 0, 0, 0, 1);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"epp\":\"balance_power\"}", NULL, BDM_CPU_BOOST_SET, 0, 0, "balance_power", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"max_mhz\":4000,\"core\":2}", NULL, BDM_CPU_BOOST_SET, 0, 0, "", 1, 4000, 1, 2, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"max_mhz\":4000}", NULL, BDM_CPU_BOOST_SET, 0, 0, "", 1, 4000, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"max_mhz\":100,\"core\":0,\"boost\":false,\"epp\":\"power\",\"ignore_pstate_tool\":false}", NULL, BDM_CPU_BOOST_SET, 1, 0, "power", 1, 100, 1, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"max_mhz\":10000,\"core\":255}", NULL, BDM_CPU_BOOST_SET, 0, 0, "", 1, 10000, 1, 255, 0);
    /* each field refused by name */
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"epp\":\"Pow er\"}", "the field epp", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"epp\":\"\"}", "the field epp", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"epp\":\"power2\"}", "the field epp", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"epp\":\"abcdefghijklmnopqrstuvwxyzabcdef\"}", "the field epp", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"epp\":3}", "the field epp", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"max_mhz\":50}", "the field max_mhz", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"max_mhz\":10001}", "the field max_mhz", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"max_mhz\":4000.5}", "the field max_mhz", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"max_mhz\":4000,\"core\":-1}", "the field core", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"max_mhz\":4000,\"core\":256}", "the field core", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"boost\":1}", "the field boost", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"boost\":\"off\"}", "the field boost", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"boost\":true,\"ignore_pstate_tool\":1}", "the field ignore_pstate_tool", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\",\"boost\":false}", "the field session is required", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK "}", "needs at least one of boost, epp and max_mhz", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"core\":2}", "the field core goes with max_mhz", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"boost\":false,\"co\":-20}", "unknown request field: co", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"boost\":false,\"ignore_smu_tool\":true}", "unknown request field: ignore_smu_tool", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_boost_set\"," DTOK ",\"boost\":false,\"governor\":\"performance\"}", "unknown request field: governor", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_co_set\"," DTOK ",\"core\":3,\"co\":-28,\"boost\":false}", "unknown request field: boost", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_co_session_begin\",\"max_mhz\":4000}", "unknown request field: max_mhz", 0, 0, 0, "", 0, 0, 0, 0, 0);
    /* cpu_limits_set (the method exists; the service answers not-yet until Task 11) */
    {
        const char *ok = "{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":120,\"tdc_a\":80,\"edc_a\":120,\"tctl_c\":90,\"ignore_smu_tool\":true}";
        int rc = bd_parse(ok, strlen(ok), &rq, err, sizeof err);
        checks++;
        if (rc || rq.method != BDM_CPU_LIMITS_SET || !rq.has_lim[CS_LIM_PPT] || rq.lim[CS_LIM_PPT] != 120 || rq.lim[CS_LIM_TDC] != 80 || rq.lim[CS_LIM_EDC] != 120 ||
            rq.lim[CS_LIM_TCTL] != 90 || !rq.ignore_smu_tool) { printf("  FAIL  %s -> %s\n", ok, rc ? err : "wrong values"); fails++; }
    }
    breq("{\"method\":\"cpu_limits_set\"," DTOK ",\"tctl_c\":29}", "the field tctl_c must be a whole number from 30 to 115", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_limits_set\"," DTOK ",\"tctl_c\":116}", "the field tctl_c", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":5001}", "the field ppt_w must be a whole number from 1 to 5000", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":0}", "the field ppt_w", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_limits_set\"," DTOK ",\"tdc_a\":2001}", "the field tdc_a must be a whole number from 1 to 2000", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_limits_set\"," DTOK ",\"edc_a\":-1}", "the field edc_a", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_limits_set\",\"ppt_w\":120}", "the field session is required", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_limits_set\"," DTOK "}", "needs at least one of ppt_w", 0, 0, 0, "", 0, 0, 0, 0, 0);
    breq("{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":120,\"boost\":false}", "unknown request field: boost", 0, 0, 0, "", 0, 0, 0, 0, 0);
    checks++;
    if (!BDM_IS_CPU_TUNE(BDM_CPU_LIMITS_SET) || !BDM_IS_CPU_TUNE(BDM_CPU_BOOST_SET) || BDM_IS_CPU(BDM_CPU_BOOST_SET) || BDM_IS_CPU(BDM_CPU_LIMITS_SET) ||
        BDM_IS_CPU_TUNE(BDM_CPU_SESSION_END) || BDM_IS_WRITE(BDM_CPU_BOOST_SET) || BDM_IS_SESSION(BDM_CPU_BOOST_SET) ||
        strcmp(bd_method_name(BDM_CPU_BOOST_SET), "cpu_boost_set") || strcmp(bd_method_name(BDM_CPU_LIMITS_SET), "cpu_limits_set")) {
        printf("  FAIL  t_parse_cpu_boost: the BDM_* values / BDM_IS_CPU_TUNE range / method names\n"); fails++;
    }
}

/* the boost tier lines (D's part of cpu-co-session), appended to A's good record (rec_lines) */
static const char *const d_lines[] = {
    "boost_start = 1\n", "boost_cur = 0\n", "epp_start = 0:balance_performance,1:balance_performance\n", "epp_cur = 0:power,1:power\n",
    "max_start = 0:5053000\n", "max_cur = 0:4201000\n", "touched = co,boost,epp,max\n", "write_kind = max\n", "write_what = max:0:4000000\n",
    "pstools = power-profiles-daemon\n", NULL };
/* A's good record + the tier, without line skip, with line dup twice, with key's line swapped for line */
static int d_rec(int skip, int dup, const char *key, const char *line, char *why, size_t wn, unsigned *kinds)
{
    char b[4096];
    size_t l;
    int i;
    rec_build(b, sizeof b, -1, -1, NULL, NULL, NULL);
    l = strlen(b);
    for (i = 0; d_lines[i]; i++) {
        const char *ln = d_lines[i];
        if (i == skip) continue;
        if (key && !strncmp(ln, key, strlen(key)) && ln[strlen(key)] == ' ') ln = line;
        l += (size_t)snprintf(b + l, sizeof b - l, "%s", ln);
        if (i == dup) l += (size_t)snprintf(b + l, sizeof b - l, "%s", ln);
    }
    return kinds ? cpw_record_touched(b, kinds, why, wn) : bcp_record_ok(b, why, wn);
}
static void t_bcp_record_d_keys(void)
{
    static const struct { const char *key, *line; } bad[] = {
        { "boost_start", "boost_start = 2\n" }, { "boost_start", "boost_start = \n" }, { "boost_cur", "boost_cur = x\n" }, { "boost_cur", "boost_cur = -1\n" },
        { "epp_start", "epp_start = 0:Power,1:power\n" }, { "epp_start", "epp_start = 0:default,1:power\n" }, { "epp_start", "epp_start = 1:power,0:power\n" },
        { "epp_start", "epp_start = 0:power,16:power\n" }, { "epp_start", "epp_start = 0:power,,1:power\n" }, { "epp_cur", "epp_cur = 0:power,2:power\n" },
        { "epp_cur", "epp_cur = 0:power\n" }, { "max_start", "max_start = 0:50\n" }, { "max_start", "max_start = 0:20000000\n" },
        { "max_start", "max_start = 0:05053000\n" }, { "max_cur", "max_cur = 1:4201000\n" }, { "max_cur", "max_cur = 0:-4201000\n" },
        { "touched", "touched = co,turbo\n" }, { "touched", "touched = co,co\n" }, { "touched", "touched = \n" }, { "touched", "touched = lim\n" },
        { "write_kind", "write_kind = fan\n" }, { "write_what", "write_what = max:0:x\n" }, { "write_what", "write_what = boost:2\n" },
        { "write_what", "write_what = epp:Power\n" }, { "write_what", "write_what = max:300:4000000\n" }, { "write_what", "write_what = rm -rf\n" },
        { "write_kind", "write_kind = boost\n" },   /* (a boost kind with a max what: the two do not agree) */
        { "touched", "touched = co,boost,epp\n" },   /* (fix round 1, M-6: write_kind max is not among the touched kinds) */
        { "pstools", "pstools = a;b\n" }, { "pstools", "pstools = \n" },
    };
    char why[300];
    size_t k;
    int i, r;
    bcp_register_ext(&cpw_bcp_ext);
    checks++;
    if ((r = d_rec(-1, -1, NULL, NULL, why, sizeof why, NULL))) { printf("  FAIL  t_bcp_record_d_keys: the whole tier: %s\n", why); fails++; }
    for (i = 0; d_lines[i]; i++) {
        checks++;
        if (d_rec(i, -1, NULL, NULL, why, sizeof why, NULL) != -1 || !why[0]) { printf("  FAIL  t_bcp_record_d_keys: without %s accepted\n", d_lines[i]); fails++; }
        checks++;
        if (d_rec(-1, i, NULL, NULL, why, sizeof why, NULL) != -1 || !why[0]) { printf("  FAIL  t_bcp_record_d_keys: %s twice accepted\n", d_lines[i]); fails++; }
    }
    for (k = 0; k < sizeof bad / sizeof bad[0]; k++) {
        checks++;
        if (d_rec(-1, -1, bad[k].key, bad[k].line, why, sizeof why, NULL) != -1 || !why[0]) { printf("  FAIL  t_bcp_record_d_keys: %s accepted\n", bad[k].line); fails++; }
    }
    {   /* a key D does not know, next to the whole tier */
        char b[4096];
        rec_build(b, sizeof b, -1, -1, NULL, NULL, "boost_start = 1\nturbo = 1\n");
        checks++;
        if (bcp_record_ok(b, why, sizeof why) != -1) { printf("  FAIL  t_bcp_record_d_keys: an unknown key next to D's accepted\n"); fails++; }
    }
    checks++;   /* the record after a refused one: nothing kept from it (rec_final resets) */
    if (d_rec(-1, -1, NULL, NULL, why, sizeof why, NULL)) { printf("  FAIL  t_bcp_record_d_keys: the whole tier after the refusals: %s\n", why); fails++; }
    bcp_register_ext(NULL);
}
static void t_bcp_record_a_format(void)
{
    char b[4096], why[300];
    unsigned kinds = 999;
    bcp_register_ext(&cpw_bcp_ext);
    rec_build(b, sizeof b, -1, -1, NULL, NULL, NULL);
    checks++;
    if (cpw_record_touched(b, &kinds, why, sizeof why) || kinds != CPW_K_CO) { printf("  FAIL  t_bcp_record_a_format: %s (touched %u)\n", why, kinds); fails++; }
    checks++;
    if (bcp_record_ok(b, why, sizeof why)) { printf("  FAIL  t_bcp_record_a_format: an A record refused with D's ext: %s\n", why); fails++; }
    bcp_register_ext(NULL);
}
static void t_bcp_record_tier_boost_only(void)
{
    char why[300];
    unsigned kinds = 0;
    bcp_register_ext(&cpw_bcp_ext);
    checks++;
    if (d_rec(-1, -1, NULL, NULL, why, sizeof why, &kinds) || kinds != (CPW_K_CO | CPW_K_BOOST | CPW_K_EPP | CPW_K_MAX) || (kinds & CPW_K_LIM)) {
        printf("  FAIL  t_bcp_record_tier_boost_only: %s (touched %u; limits must be 'not touched')\n", why, kinds); fails++;
    }
    checks++;
    if (d_rec(-1, -1, "touched", "touched = max,boost\n", why, sizeof why, &kinds) || kinds != (CPW_K_BOOST | CPW_K_MAX)) { printf("  FAIL  t_bcp_record_tier_boost_only: touched = max,boost: %u\n", kinds); fails++; }
    bcp_register_ext(NULL);
}
/* (chain D Task 11) cpu_limits_set's fields: each one alone, all four, ignore_smu_tool; out of range refused BY NAME */
static void t_parse_cpu_limits(void)
{
    static const struct { const char *line; int which, v, ign; } good[] = {
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":120}", CS_LIM_PPT, 120, 0 },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"tdc_a\":75}", CS_LIM_TDC, 75, 0 },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"edc_a\":150}", CS_LIM_EDC, 150, 0 },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"tctl_c\":80,\"ignore_smu_tool\":true}", CS_LIM_TCTL, 80, 1 },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":5000}", CS_LIM_PPT, 5000, 0 },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"tctl_c\":30}", CS_LIM_TCTL, 30, 0 },
    };
    static const struct { const char *line, *err; } bad[] = {
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":0}", "the field ppt_w must be a whole number from 1 to 5000" },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"tctl_c\":200}", "the field tctl_c must be a whole number from 30 to 115" },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"tdc_a\":0}", "the field tdc_a" },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"edc_a\":2001}", "the field edc_a" },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":120.5}", "the field ppt_w" },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":\"120\"}", "the field ppt_w" },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":120,\"core\":1}", "unknown request field: core" },
    };
    size_t i;
    for (i = 0; i < sizeof good / sizeof good[0]; i++) {
        bd_request rq;
        char err[BD_ERR_MAX];
        int k, others = 0;
        checks++;
        if (bd_parse(good[i].line, strlen(good[i].line), &rq, err, sizeof err)) { printf("  FAIL  t_parse_cpu_limits: %s -> %s\n", good[i].line, err); fails++; continue; }
        for (k = 0; k < CS_LIM_N; k++) if (k != good[i].which && rq.has_lim[k]) others = 1;
        if (rq.method != BDM_CPU_LIMITS_SET || !rq.has_lim[good[i].which] || rq.lim[good[i].which] != good[i].v || others || rq.ignore_smu_tool != good[i].ign) {
            printf("  FAIL  t_parse_cpu_limits: %s -> method %d lim %d/%d ignore %d\n", good[i].line, rq.method, rq.has_lim[good[i].which], rq.lim[good[i].which], rq.ignore_smu_tool); fails++;
        }
    }
    {   /* all four in one request */
        bd_request rq;
        char err[BD_ERR_MAX];
        const char *l = "{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":120,\"tdc_a\":80,\"edc_a\":140,\"tctl_c\":85}";
        checks++;
        if (bd_parse(l, strlen(l), &rq, err, sizeof err) || !rq.has_lim[CS_LIM_PPT] || !rq.has_lim[CS_LIM_TDC] || !rq.has_lim[CS_LIM_EDC] || !rq.has_lim[CS_LIM_TCTL] ||
            rq.lim[CS_LIM_PPT] != 120 || rq.lim[CS_LIM_TDC] != 80 || rq.lim[CS_LIM_EDC] != 140 || rq.lim[CS_LIM_TCTL] != 85) { printf("  FAIL  t_parse_cpu_limits: all four\n"); fails++; }
    }
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        bd_request rq;
        char err[BD_ERR_MAX];
        checks++;
        if (!bd_parse(bad[i].line, strlen(bad[i].line), &rq, err, sizeof err) || !strstr(err, bad[i].err)) { printf("  FAIL  t_parse_cpu_limits: %s -> %s (wanted '%s')\n", bad[i].line, err, bad[i].err); fails++; }
    }
}
/* (chain D Task 12 fix round 1, I-3) begin's accept_current_limits: begin only, true / false, independent of accept_current */
static void t_parse_accept_lim(void)
{
    static const struct { const char *line; int acc, accl; } good[] = {
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current_limits\":true}", 0, 1 },
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current_limits\":false}", 0, 0 },
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current\":true}", 1, 0 },
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current\":true,\"accept_current_limits\":true}", 1, 1 },
        { "{\"method\":\"cpu_co_session_begin\"}", 0, 0 },
    };
    static const struct { const char *line, *err; } bad[] = {
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current_limits\":1}", "the field accept_current_limits must be true or false" },
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current_limits\":\"yes\"}", "the field accept_current_limits" },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":80,\"accept_current_limits\":true}", "unknown request field: accept_current_limits" },
        { "{\"method\":\"cpu_co_set\"," DTOK ",\"core\":3,\"co\":-28,\"accept_current_limits\":true}", "unknown request field: accept_current_limits" },
    };
    size_t i;
    for (i = 0; i < sizeof good / sizeof good[0]; i++) {
        bd_request rq;
        char err[BD_ERR_MAX];
        checks++;
        if (bd_parse(good[i].line, strlen(good[i].line), &rq, err, sizeof err) || rq.method != BDM_CPU_SESSION_BEGIN || rq.accept_current != good[i].acc ||
            rq.accept_current_limits != good[i].accl) { printf("  FAIL  t_parse_accept_lim: %s\n", good[i].line); fails++; }
    }
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        bd_request rq;
        char err[BD_ERR_MAX];
        checks++;
        if (!bd_parse(bad[i].line, strlen(bad[i].line), &rq, err, sizeof err) || !strstr(err, bad[i].err)) { printf("  FAIL  t_parse_accept_lim: %s -> %s (wanted '%s')\n", bad[i].line, err, bad[i].err); fails++; }
    }
}
/* (chain D final review M-3) begin's accept_current_boost: begin only, true / false, independent of accept_current and accept_current_limits */
static void t_parse_accept_boost(void)
{
    static const struct { const char *line; int acc, accb; } good[] = {
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current_boost\":true}", 0, 1 },
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current_boost\":false}", 0, 0 },
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current\":true,\"accept_current_boost\":true,\"accept_current_limits\":true}", 1, 1 },
        { "{\"method\":\"cpu_co_session_begin\"}", 0, 0 },
    };
    static const struct { const char *line, *err; } bad[] = {
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current_boost\":1}", "the field accept_current_boost must be true or false" },
        { "{\"method\":\"cpu_co_session_begin\",\"accept_current_boost\":\"yes\"}", "the field accept_current_boost" },
        { "{\"method\":\"cpu_boost_set\"," DTOK ",\"boost\":false,\"accept_current_boost\":true}", "unknown request field: accept_current_boost" },
        { "{\"method\":\"cpu_limits_set\"," DTOK ",\"ppt_w\":80,\"accept_current_boost\":true}", "unknown request field: accept_current_boost" },
    };
    size_t i;
    for (i = 0; i < sizeof good / sizeof good[0]; i++) {
        bd_request rq;
        char err[BD_ERR_MAX];
        checks++;
        if (bd_parse(good[i].line, strlen(good[i].line), &rq, err, sizeof err) || rq.method != BDM_CPU_SESSION_BEGIN || rq.accept_current != good[i].acc ||
            rq.accept_current_boost != good[i].accb) { printf("  FAIL  t_parse_accept_boost: %s\n", good[i].line); fails++; }
    }
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        bd_request rq;
        char err[BD_ERR_MAX];
        checks++;
        if (!bd_parse(bad[i].line, strlen(bad[i].line), &rq, err, sizeof err) || !strstr(err, bad[i].err)) { printf("  FAIL  t_parse_accept_boost: %s -> %s (wanted '%s')\n", bad[i].line, err, bad[i].err); fails++; }
    }
}
/* (chain D Task 11) the record's limits tier (lim_start, lim_cur: PPT, TDC, EDC, Tctl), all or none, only beside the boost tier; touched names
   lim only with it; the last write may be a limit (write_kind lim, write_what ppt:120) */
static int l_rec(const char *touched, const char *wk, const char *ww, const char *lim_lines, char *why, size_t wn, unsigned *kinds)
{
    char b[4096], t[64], k[64], w[64];
    snprintf(t, sizeof t, "touched = %s\n", touched);
    snprintf(k, sizeof k, "write_kind = %s\n", wk);
    snprintf(w, sizeof w, "write_what = %s\n", ww);
    {
        size_t l;
        int i;
        rec_build(b, sizeof b, -1, -1, NULL, NULL, NULL);
        l = strlen(b);
        for (i = 0; d_lines[i]; i++) {
            const char *ln = d_lines[i];
            if (!strncmp(ln, "touched ", 8)) ln = t;
            else if (!strncmp(ln, "write_kind ", 11)) ln = k;
            else if (!strncmp(ln, "write_what ", 11)) ln = w;
            l += (size_t)snprintf(b + l, sizeof b - l, "%s", ln);
        }
        if (lim_lines) snprintf(b + l, sizeof b - l, "%s", lim_lines);
    }
    return kinds ? cpw_record_touched(b, kinds, why, wn) : bcp_record_ok(b, why, wn);
}
static void t_bcp_record_lim(void)
{
    static const char *const LT = "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\n";
    static const struct { const char *touched, *wk, *ww, *lim; } bad[] = {
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_cur = 120,75,150,89\n" },                                   /* lim_start missing */
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 88,75,150,89\n" },                                  /* lim_cur missing */
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 88,75,150,89\nlim_start = 88,75,150,89\nlim_cur = 120,75,150,89\n" },
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\nlim_cur = 120,75,150,89\n" },
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 88,75,150\nlim_cur = 120,75,150,89\n" },            /* three values */
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 88,75,150,89,1\nlim_cur = 120,75,150,89\n" },
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 0,75,150,89\nlim_cur = 120,75,150,89\n" },          /* 0 = no limit */
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 88,75,150,116\nlim_cur = 120,75,150,89\n" },        /* Tctl above 115 */
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 88,75,150,89\nlim_cur = 1001,75,150,89\n" },        /* PPT above 1000 */
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 088,75,150,89\nlim_cur = 120,75,150,89\n" },
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 88, 75,150,89\nlim_cur = 120,75,150,89\n" },
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 88,75,150,-89\nlim_cur = 120,75,150,89\n" },
        { "co,lim,boost,epp,max", "lim", "ppt:120", "lim_start = 88,75,,89\nlim_cur = 120,75,150,89\n" },
        { "co,lim,boost,epp,max", "lim", "ppt:120", NULL },                                                         /* touched lim, write lim: no tier */
        { "co,lim,boost,epp,max", "max", "max:0:4000000", NULL },                                                   /* touched lim, no tier */
        { "co,boost,epp,max", "lim", "ppt:120", LT },                                                               /* write_kind lim, not touched */
        { "co,lim,boost,epp,max", "lim", "boost:0", LT },                                                           /* kind and value disagree */
        { "co,lim,boost,epp,max", "boost", "ppt:120", LT },
        { "co,lim,boost,epp,max", "lim", "tctl:116", LT },
        { "co,lim,boost,epp,max", "lim", "ppt:0", LT },
        { "co,lim,boost,epp,max", "lim", "fan:50", LT },
        { "co,lim,boost,epp,max", "lim", "ppt:1001", LT },
    };
    char why[300];
    unsigned kinds = 0;
    size_t i;
    bcp_register_ext(&cpw_bcp_ext);
    checks++;   /* the whole tier, a limit write the last */
    if (l_rec("co,lim,boost,epp,max", "lim", "ppt:120", LT, why, sizeof why, &kinds) || kinds != (CPW_K_CO | CPW_K_LIM | CPW_K_BOOST | CPW_K_EPP | CPW_K_MAX)) {
        printf("  FAIL  t_bcp_record_lim: the whole tier: %s (touched %u)\n", why, kinds); fails++;
    }
    checks++;   /* each limit's name in write_what */
    if (l_rec("lim", "lim", "tdc:80", LT, why, sizeof why, NULL) || l_rec("lim", "lim", "edc:140", LT, why, sizeof why, NULL) ||
        l_rec("lim", "lim", "tctl:80", LT, why, sizeof why, NULL) || l_rec("lim", "lim", "ppt:1000", LT, why, sizeof why, NULL)) { printf("  FAIL  t_bcp_record_lim: tdc / edc / tctl / ppt:1000 write: %s\n", why); fails++; }
    checks++;   /* the tier present, limits not touched yet (begin wrote it) */
    if (l_rec("-", "-", "-", "lim_start = 88,75,150,89\nlim_cur = 88,75,150,89\n", why, sizeof why, &kinds) || kinds != 0) { printf("  FAIL  t_bcp_record_lim: the tier, nothing touched: %s (%u)\n", why, kinds); fails++; }
    checks++;   /* the tier absent: limits not touched (an older build's record) */
    if (l_rec("co,boost", "boost", "boost:0", NULL, why, sizeof why, &kinds) || (kinds & CPW_K_LIM)) { printf("  FAIL  t_bcp_record_lim: no tier: %s (%u)\n", why, kinds); fails++; }
    checks++;   /* the high legal values (C's ranges: PPT / TDC / EDC 1000, Tctl 115) */
    if (l_rec("lim", "lim", "ppt:990", "lim_start = 1000,1000,1000,115\nlim_cur = 990,1000,1000,115\n", why, sizeof why, NULL)) { printf("  FAIL  t_bcp_record_lim: 1000 / 115: %s\n", why); fails++; }
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        checks++;
        if (l_rec(bad[i].touched, bad[i].wk, bad[i].ww, bad[i].lim, why, sizeof why, NULL) != -1 || !why[0]) {
            printf("  FAIL  t_bcp_record_lim: accepted: touched %s, write %s %s, %s\n", bad[i].touched, bad[i].wk, bad[i].ww, bad[i].lim ? bad[i].lim : "(no tier)"); fails++;
        }
    }
    {   /* the limits tier without the boost tier: refused (touched / write_kind / write_what live there) */
        char b[4096];
        rec_build(b, sizeof b, -1, -1, NULL, NULL, LT);
        checks++;
        if (bcp_record_ok(b, why, sizeof why) != -1 || !why[0]) { printf("  FAIL  t_bcp_record_lim: the limits tier without the boost tier accepted\n"); fails++; }
    }
    checks++;   /* nothing of a refused check is kept for the next one */
    if (l_rec("co,lim,boost,epp,max", "lim", "ppt:120", LT, why, sizeof why, NULL)) { printf("  FAIL  t_bcp_record_lim: the whole tier after the refusals: %s\n", why); fails++; }
    bcp_register_ext(NULL);
}
/* (chain D Task 11 fix round 1, I-1) the limits tier on its own: lim_start, lim_cur, lim_touched, lim_write (all or none), with or without the boost
   tier; a record of the first Task 11 build (lim_start + lim_cur beside the boost lines, which speak for them) is still read */
static void t_bcp_record_lim_own(void)
{
    static const char *const L4 = "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\nlim_touched = 1\nlim_write = ppt:120\n";
    static const struct { const char *extra; } bad[] = {
        { "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\nlim_write = ppt:120\n" },                                   /* lim_touched missing */
        { "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\nlim_touched = 1\n" },                                       /* lim_write missing */
        { "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\nlim_touched = 1\nlim_touched = 1\nlim_write = ppt:120\n" },
        { "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\nlim_touched = 2\nlim_write = ppt:120\n" },
        { "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\nlim_touched = 1\nlim_write = tctl:116\n" },
        { "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\nlim_touched = 1\nlim_write = boost:0\n" },
        { "lim_start = 88,75,150,89\nlim_cur = 88,75,150,89\nlim_touched = 0\nlim_write = ppt:120\n" },                 /* a write, not touched */
        { "lim_start = 88,75,150,89\nlim_touched = 1\nlim_write = -\n" },
        { "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\n" },                                                       /* the first build's pair, no boost lines */
    };
    char b[4096], why[300];
    unsigned kinds = 0;
    size_t k;
    bcp_register_ext(&cpw_bcp_ext);
    rec_build(b, sizeof b, -1, -1, NULL, NULL, L4);
    checks++;   /* without the boost tier (a session whose boost part was null): trusted, touched co (A's) and lim */
    if (cpw_record_touched(b, &kinds, why, sizeof why) || kinds != (CPW_K_CO | CPW_K_LIM)) { printf("  FAIL  t_bcp_record_lim_own: no boost tier: %s (%u)\n", why, kinds); fails++; }
    rec_build(b, sizeof b, -1, -1, NULL, NULL, "lim_start = 88,75,150,89\nlim_cur = 88,75,150,89\nlim_touched = 0\nlim_write = -\n");
    checks++;
    if (cpw_record_touched(b, &kinds, why, sizeof why) || (kinds & CPW_K_LIM)) { printf("  FAIL  t_bcp_record_lim_own: not touched: %s (%u)\n", why, kinds); fails++; }
    checks++;   /* beside the boost tier (whose touched names no lim): both */
    if (l_rec("co,boost,epp,max", "max", "max:0:4000000", L4, why, sizeof why, &kinds) || kinds != (CPW_K_CO | CPW_K_LIM | CPW_K_BOOST | CPW_K_EPP | CPW_K_MAX)) {
        printf("  FAIL  t_bcp_record_lim_own: beside the boost tier: %s (%u)\n", why, kinds); fails++;
    }
    checks++;   /* the boost lines naming lim beside the new tier: refused (only the first build's pair lets them speak for the limits) */
    if (l_rec("co,lim,boost,epp,max", "max", "max:0:4000000", L4, why, sizeof why, NULL) != -1) { printf("  FAIL  t_bcp_record_lim_own: boost touched lim beside the new tier accepted\n"); fails++; }
    for (k = 0; k < sizeof bad / sizeof bad[0]; k++) {
        rec_build(b, sizeof b, -1, -1, NULL, NULL, bad[k].extra);
        checks++;
        if (bcp_record_ok(b, why, sizeof why) != -1 || !why[0]) { printf("  FAIL  t_bcp_record_lim_own: accepted: %s\n", bad[k].extra); fails++; }
    }
    checks++;   /* the first Task 11 build's record (boost touched lim + write lim + the pair): still read, lim touched */
    if (l_rec("co,lim,boost", "lim", "ppt:120", "lim_start = 88,75,150,89\nlim_cur = 120,75,150,89\n", why, sizeof why, &kinds) || !(kinds & CPW_K_LIM)) {
        printf("  FAIL  t_bcp_record_lim_own: the first build's format: %s (%u)\n", why, kinds); fails++;
    }
    bcp_register_ext(NULL);
}
#undef DTOK
/* (chain D Task 7) an unreadable value never reads as "the same": 0 against 0 (two clocks nobody could read) differs */
static void t_khz_differs(void)
{
    static const struct { long w, g; int d; } T[] = {
        { 0, 0, 1 }, { 5053000, 0, 1 }, { 0, 5053000, 1 }, { -1, -1, 1 }, { 5053000, 5053000, 0 }, { 5053000, 5053999, 0 }, { 5053000, 5054001, 1 }, { 4201000, 5053000, 1 },
    };
    size_t i;
    for (i = 0; i < sizeof T / sizeof T[0]; i++) {
        checks++;
        if (cpw_khz_differs(T[i].w, T[i].g) != T[i].d) { printf("  FAIL  t_khz_differs: want %ld got %ld: %d, expected %d\n", T[i].w, T[i].g, cpw_khz_differs(T[i].w, T[i].g), T[i].d); fails++; }
    }
}
/* (chain D Task 7, RQ-D8) the unknown-method sentence names D's two methods and stays inside BD_ERR_MAX; it still starts "unknown method" */
static void t_unknown_method_names_d(void)
{
    bd_request rq;
    char err[BD_ERR_MAX];
    checks++;
    if (bd_parse("{\"method\":\"nope\"}", 17, &rq, err, sizeof err) == 0 || strncmp(err, "unknown method", 14) || !strstr(err, "cpu_limits_set") || !strstr(err, "cpu_boost_set") ||
        !strstr(err, "cpu_co_session_end") || strlen(err) >= BD_ERR_MAX - 1) {
        printf("  FAIL  t_unknown_method_names_d: %s\n", err); fails++;
    }
}
static void t_touched_kinds(void)
{
    checks++;   /* (fix round 1, M-3) the release build (this unit has no SRS_BURNERD_TEST) always picks chain D's ext */
    if (cpw_bcp_ext_pick(0) != &cpw_bcp_ext || cpw_bcp_ext_pick(1) != &cpw_bcp_ext) { printf("  FAIL  cpw_bcp_ext_pick does not give D's ext in a release build\n"); fails++; }
    static const struct { const char *s; int rc; unsigned k; const char *back; } T[] = {
        { "co,boost,max", 0, CPW_K_CO | CPW_K_BOOST | CPW_K_MAX, "co,boost,max" }, { "-", 0, 0, "-" }, { "epp", 0, CPW_K_EPP, "epp" },
        { "max,boost,co", 0, CPW_K_CO | CPW_K_BOOST | CPW_K_MAX, "co,boost,max" }, { "co,boost,epp,max", 0, CPW_K_CO | CPW_K_BOOST | CPW_K_EPP | CPW_K_MAX, "co,boost,epp,max" },
        { "co,turbo", -1, 0, NULL }, { "co,co", -1, 0, NULL }, { "", -1, 0, NULL }, { "co,", -1, 0, NULL }, { ",co", -1, 0, NULL },
        { "lim", 0, CPW_K_LIM, "lim" }, { "boost,lim,co", 0, CPW_K_CO | CPW_K_LIM | CPW_K_BOOST, "co,lim,boost" }, { "lim,lim", -1, 0, NULL },   /* (Task 11) lim is known */
        { "co boost", -1, 0, NULL }, { "-,co", -1, 0, NULL }, { "CO", -1, 0, NULL },
    };
    size_t i;
    for (i = 0; i < sizeof T / sizeof T[0]; i++) {
        unsigned k = 12345;
        int rc = cpw_touched_parse(T[i].s, &k);
        char back[64] = "";
        checks++;
        if (rc != T[i].rc || (!rc && k != T[i].k)) { printf("  FAIL  t_touched_kinds '%s': %d / %u\n", T[i].s, rc, k); fails++; continue; }
        if (rc) continue;
        cpw_touched_text(k, back, sizeof back);
        checks++;
        if (strcmp(back, T[i].back)) { printf("  FAIL  t_touched_kinds '%s' back as '%s'\n", T[i].s, back); fails++; }
    }
}

/* ------------------------------------------------------------------ (4.2.2) nvme_ps_read: the request, the opcode gate, the power-state table */
static void t_nvme(void)
{
    static unsigned char id[4096];
    bd_request rq;
    char err[400];
    double w;
    int i, nonop, npss, rc, bad = 0;
    for (i = 0; i < 256; i++) if (bn_opcode_allowed((unsigned char)i) != (i == 0x06 || i == 0x0A)) bad++;
    checks++;
    if (bad) { printf("  FAIL  bn_opcode_allowed: %d opcodes wrong (only 0x06 and 0x0A may pass)\n", bad); fails++; }
    /* psd_parse_edges: entry n at byte 2048 + 32 n; MP = bytes 0-1; byte 3 bit 0 = MXPS, bit 1 = NOPS; NPSS = byte 263 */
    id[263] = 4;
    id[2048] = 0x20; id[2049] = 0x03; id[2051] = 0;               /* PS0: MP 800, 0.01 W units */
    id[2048 + 32] = 0xF4; id[2049 + 32] = 0x01; id[2051 + 32] = 1;   /* PS1: MP 500, 0.0001 W units */
    id[2048 + 64] = 0x64; id[2049 + 64] = 0x00; id[2051 + 64] = 2;   /* PS2: MP 100, non-operational */
    id[2048 + 96] = 0; id[2049 + 96] = 0; id[2051 + 96] = 0;      /* PS3: MP 0 */
    id[2048 + 128] = 0x05; id[2049 + 128] = 0x00; id[2051 + 128] = 3;   /* PS4: MP 5, 0.0001 W, non-operational */
    checks++;
    rc = bn_psd_parse(id, 0, &w, &nonop, &npss);
    if (rc || w < 7.999 || w > 8.001 || nonop || npss != 4) { printf("  FAIL  psd_parse_edges: PS0 -> %d, %g W, nonop %d, npss %d\n", rc, w, nonop, npss); fails++; }
    checks++;
    rc = bn_psd_parse(id, 1, &w, &nonop, &npss);
    if (rc || w < 0.04999 || w > 0.05001 || nonop) { printf("  FAIL  psd_parse_edges: MXPS PS1 -> %d, %g W, nonop %d\n", rc, w, nonop); fails++; }
    checks++;
    rc = bn_psd_parse(id, 2, &w, &nonop, &npss);
    if (rc || w < 0.99 || w > 1.01 || !nonop) { printf("  FAIL  psd_parse_edges: NOPS PS2 -> %d, %g W, nonop %d\n", rc, w, nonop); fails++; }
    checks++;
    rc = bn_psd_parse(id, 3, &w, &nonop, &npss);
    if (rc || w >= 0 || nonop) { printf("  FAIL  psd_parse_edges: MP 0 -> %d, %g W (wanted max_w -1, never an invented number)\n", rc, w); fails++; }
    checks++;
    rc = bn_psd_parse(id, 4, &w, &nonop, &npss);
    if (rc || w < 0.00049 || w > 0.00051 || !nonop) { printf("  FAIL  psd_parse_edges: PS4 -> %d, %g W, nonop %d\n", rc, w, nonop); fails++; }
    id[263] = 4;
    checks++;
    rc = bn_psd_parse(id, 5, &w, &nonop, &npss);
    if (rc != -1 || npss != 4) { printf("  FAIL  psd_parse_edges: PS5 with NPSS 4 -> %d (wanted -1)\n", rc); fails++; }
    checks++;
    if (bn_psd_parse(id, 31, &w, &nonop, &npss) != -1 || bn_psd_parse(id, -1, &w, &nonop, &npss) != -1 || bn_psd_parse(id, 32, &w, &nonop, &npss) != -1)
        { printf("  FAIL  psd_parse_edges: PS 31 / -1 / 32 beyond NPSS must be -1\n"); fails++; }
    id[263] = 31;   /* NPSS 31 = all 32 entries, the last one's bytes still inside the 4096 */
    checks++;
    if (bn_psd_parse(id, 31, &w, &nonop, &npss) != 0 || npss != 31) { printf("  FAIL  psd_parse_edges: PS31 with NPSS 31\n"); fails++; }
    id[263] = 255;   /* a broken table cannot make the parser read past the 32 entries */
    checks++;
    if (bn_psd_parse(id, 32, &w, &nonop, &npss) != -1) { printf("  FAIL  psd_parse_edges: NPSS 255 must not allow PS 32\n"); fails++; }
    /* the request */
    checks++;
    rc = bd_parse("{\"method\":\"nvme_ps_read\"}", 25, &rq, err, sizeof err);
    if (rc || rq.method != BDM_NVME_PS_READ) { printf("  FAIL  nvme_ps_read: %s\n", rc ? err : "wrong method"); fails++; }
    req("{\"method\":\"nvme_ps_read\",\"pci\":\"x\"}", "unknown request field: pci", 0, NULL, 0);
    req("{\"method\":\"nvme_ps_read\",\"ctrl\":\"nvme0\"}", "unknown request field: ctrl", 0, NULL, 0);
    req("{\"method\":\"nvme_ps_read\",\"wake\":true}", "unknown request field: wake", 0, NULL, 0);
    checks++;
    if (!(BDM_IS_HWREAD(BDM_NVME_PS_READ) && BDM_NVME_PS_READ == BDM_EC_READ + 1) || BDM_IS_WRITE(BDM_NVME_PS_READ) || BDM_IS_SESSION(BDM_NVME_PS_READ) ||
        BDM_IS_BOOT(BDM_NVME_PS_READ) || BDM_IS_FAN(BDM_NVME_PS_READ) || BDM_IS_CPU(BDM_NVME_PS_READ) || BDM_IS_CPU_TUNE(BDM_NVME_PS_READ) ||
        strcmp(bd_method_name(BDM_NVME_PS_READ), "nvme_ps_read"))
        { printf("  FAIL  nvme_ps_read: enum order / class / wire name\n"); fails++; }
    checks++;
    {
        char e2[BD_ERR_MAX];
        if (!bd_parse("{\"method\":\"nope\"}", 17, &rq, e2, sizeof e2) || !strstr(e2, "umc_read, ec_read, nvme_ps_read, cpu_co_session_begin"))
            { printf("  FAIL  the unknown-method sentence does not list nvme_ps_read: %s\n", e2); fails++; }
    }
}

int main(void)
{
    static char big[BD_MAX_LINE + 10];
    bd_request rq;
    char err[200];
    const int N = BC_NONE;
    /* what is accepted */
    req("{\"method\":\"status\"}", NULL, BDM_STATUS, NULL, 0);
    req("  { \"method\" : \"status\" }  ", NULL, BDM_STATUS, NULL, 0);
    req("{\"method\":\"gpu_capabilities\"}", NULL, BDM_GPU_CAPABILITIES, NULL, 0);
    req("{\"method\":\"gpu_capabilities\",\"pci\":\"0000:03:00.0\"}", NULL, BDM_GPU_CAPABILITIES, "0000:03:00.0", 0);
    req("{\"pci\":\"0000:0A:00.0\",\"method\":\"gpu_telemetry\",\"wake\":true}", NULL, BDM_GPU_TELEMETRY, "0000:0a:00.0", 1);
    req("{\"method\":\"gpu_telemetry\",\"wake\":false}", NULL, BDM_GPU_TELEMETRY, NULL, 0);
    req("{\"method\":\"st\\u0061tus\"}", NULL, BDM_STATUS, NULL, 0);
    /* what is refused */
    req("", "one JSON object", 0, NULL, 0);
    req("[\"status\"]", "one JSON object", 0, NULL, 0);
    req("\"status\"", "one JSON object", 0, NULL, 0);
    req("{}", "request method is required", 0, NULL, 0);
    req("{\"method\":\"\"}", "request method is required", 0, NULL, 0);
    req("{\"method\":5}", "request method is required", 0, NULL, 0);
    req("{\"method\":null}", "request method is required", 0, NULL, 0);
    req("{\"method\":\"status\",\"argv\":[\"--x\"]}", "holds a list or an object", 0, NULL, 0);
    req("{\"method\":\"status\",\"argv\":\"x\"}", "unknown request field: argv", 0, NULL, 0);
    req("{\"method\":\"status\",\"pci\":\"0000:03:00.0\"}", "unknown request field: pci", 0, NULL, 0);
    req("{\"method\":\"gpu_capabilities\",\"gpu_index\":0}", "unknown request field: gpu_index", 0, NULL, 0);
    req("{\"method\":\"gpu_capabilities\",\"Pci\":\"0000:03:00.0\"}", "unknown request field: Pci", 0, NULL, 0);
    req("{\"method\":\"status\",\"method\":\"status\"}", "appears twice", 0, NULL, 0);
    req("{\"method\":\"gpu_capabilities\",\"wake\":true,\"wake\":false}", "appears twice", 0, NULL, 0);
    req("{\"method\":\"status\"}{\"method\":\"status\"}", "more after the request", 0, NULL, 0);
    req("{\"method\":\"status\"} x", "more after the request", 0, NULL, 0);
    req("{\"method\":\"status\"", "not valid JSON", 0, NULL, 0);
    req("{\"method\":\"status\",}", "not valid JSON", 0, NULL, 0);
    req("{'method':'status'}", "not valid JSON", 0, NULL, 0);
    req("{\"method\":\"sta\ttus\"}", "not valid JSON", 0, NULL, 0);
    req("{\"method\":\"status\\u0000\"}", "U+0000", 0, NULL, 0);
    req("{\"method\":\"status\\ud800\"}", "not valid JSON", 0, NULL, 0);
    req("{\"method\":\"gpu_capabilities\",\"pci\":\"03:00.0\"}", "PCI address", 0, NULL, 0);
    req("{\"method\":\"gpu_capabilities\",\"pci\":\"0000:03:00.0/../../x\"}", "PCI address", 0, NULL, 0);
    req("{\"method\":\"gpu_capabilities\",\"pci\":1}", "PCI address", 0, NULL, 0);
    req("{\"method\":\"gpu_capabilities\",\"wake\":1}", "true or false", 0, NULL, 0);
    req("{\"method\":\"gpu_capabilities\",\"wake\":\"true\"}", "true or false", 0, NULL, 0);
    req("{\"method\":\"gpu_capabilities\",\"wake\":01}", "not valid JSON", 0, NULL, 0);
    /* every write method of design 2.10 that 3.0 does not build yet is unknown here (set_boot_profile and
       clear_boot_profile are built since the profiles: tested below) */
    {
        static const char *const writes[] = { "apply_profile", "stop_profile",
            "set_boot_profile_now", "replay_boot_profile", "tuning_session_start", "session_begin", "gpu_restore_start",
            "gpu_apply_vf_offsets", "set_amd_vddgfx_floor", "set_amd_sclk_ceiling", "apply_runtime_spec",
            "client_identity", "gpu_apply_curve", NULL };   /* (3.0: gpu_vf_snapshot and gpu_apply_locked_core_clock are built; the curve WRITE is not) */
        int i;
        for (i = 0; writes[i]; i++) {
            char line[160];
            snprintf(line, sizeof line, "{\"method\":\"%s\",\"gpu_index\":0,\"voltage_offset_mv\":-100}", writes[i]);
            req(line, "unknown method", 0, NULL, 0);
        }
    }
    /* 3.0, NVIDIA: the curve is only read; the clock lock and its removal; the memory clock offset */
    {
        bd_request q;
        char e[300];
        const char *lk = "{\"method\":\"gpu_apply_locked_core_clock\"," ID ",\"core_lock_min_mhz\":1000,\"core_lock_max_mhz\":2520}";
        checks++;
        if (bd_parse(lk, strlen(lk), &q, e, sizeof e) || q.method != BDM_APPLY_LOCK || !q.want.has_lock || q.want.lock_min_mhz != 1000 || q.want.lock_max_mhz != 2520 || q.want.unlock) {
            printf("  FAIL  the clock lock request: %s\n", e); fails++;
        }
        lk = "{\"method\":\"gpu_reset_locked_core_clock\"," ID "}";
        checks++;
        if (bd_parse(lk, strlen(lk), &q, e, sizeof e) || q.method != BDM_RESET_LOCK || !q.want.unlock || q.want.has_lock) { printf("  FAIL  the unlock request: %s\n", e); fails++; }
        lk = "{\"method\":\"gpu_apply_settings\"," ID ",\"memory_offset_mhz\":-400,\"sclk_offset_mhz\":50}";
        checks++;
        if (bd_parse(lk, strlen(lk), &q, e, sizeof e) || !q.want.has_nvmem || q.want.nvmem_off_mhz != -400 || !q.want.has_sclk) { printf("  FAIL  memory_offset_mhz: %s\n", e); fails++; }
    }
    wreq("{\"method\":\"gpu_apply_locked_core_clock\"," ID ",\"core_lock_min_mhz\":1000}", "core_lock_max_mhz is required", 0);
    wreq("{\"method\":\"gpu_apply_locked_core_clock\"," ID ",\"core_lock_max_mhz\":1000}", "core_lock_min_mhz is required", 0);
    wreq("{\"method\":\"gpu_apply_locked_core_clock\"," ID ",\"core_lock_min_mhz\":0,\"core_lock_max_mhz\":1000}", "1 .. 100000", 0);
    wreq("{\"method\":\"gpu_apply_locked_core_clock\"," ID ",\"core_lock_min_mhz\":1000,\"core_lock_max_mhz\":2000,\"past_suggested_cap\":true}", "unknown request field", 0);
    wreq("{\"method\":\"gpu_reset_locked_core_clock\"," ID ",\"core_lock_min_mhz\":1000}", "unknown request field", 0);
    wreq("{\"method\":\"gpu_reset_locked_core_clock\",\"pci\":\"0000:03:00.0\"}", "vendor_id is required", 0);
    wreq("{\"method\":\"gpu_apply_clock_offsets\"," ID "}", "needs sclk_offset_mhz", 0);
    wreq("{\"method\":\"gpu_apply_clock_offsets\"," ID ",\"memory_offset_mhz\":10001}", "-10000 .. 10000", 0);
    wreq("{\"method\":\"gpu_apply_clock_offsets\"," ID ",\"memory_offset_mhz\":1.5}", "whole number", 0);
    wreq("{\"method\":\"gpu_apply_memory_clock\"," ID ",\"memory_offset_mhz\":100}", "unknown request field", 0);
    wreq("{\"method\":\"set_boot_profile\"," ID ",\"name\":\"x\",\"memory_offset_mhz\":100}", "unknown request field", 0);
    req("{\"method\":\"gpu_vf_snapshot\",\"pci\":\"0000:01:00.0\"}", NULL, BDM_VF_SNAPSHOT, "0000:01:00.0", 0);
    req("{\"method\":\"gpu_vf_snapshot\"}", "pci is required", 0, NULL, 0);
    req("{\"method\":\"gpu_vf_snapshot\",\"pci\":\"0000:01:00.0\",\"wake\":true}", "unknown request field: wake", 0, NULL, 0);
    /* 3.2: every core's CO, read only - no fields at all: the client cannot name an SMU message, a core or a value, and a CO
       write (any name) is an unknown method */
    req("{\"method\":\"cpu_co_read\"}", NULL, BDM_CPU_CO_READ, NULL, 0);
    req("{\"method\":\"cpu_co_read\",\"msg\":213}", "unknown request field: msg", 0, NULL, 0);
    req("{\"method\":\"cpu_co_read\",\"message_id\":\"0xD5\"}", "unknown request field: message_id", 0, NULL, 0);
    req("{\"method\":\"cpu_co_read\",\"core\":2}", "unknown request field: core", 0, NULL, 0);
    req("{\"method\":\"cpu_co_read\",\"pci\":\"0000:01:00.0\"}", "unknown request field: pci", 0, NULL, 0);
    req("{\"method\":\"cpu-co-read\"}", "unknown method", 0, NULL, 0);
    req("{\"method\":\"cpu_co_write\",\"core\":2,\"co\":-30}", "unknown method", 0, NULL, 0);
    req("{\"method\":\"cpu_co_apply\"}", "unknown method", 0, NULL, 0);
    req("{\"method\":\"smu_command\",\"msg\":213}", "unknown method", 0, NULL, 0);
    checks++;
    if (strcmp(bd_method_name(BDM_CPU_CO_READ), "cpu_co_read")) { printf("  FAIL  bd_method_name(BDM_CPU_CO_READ)\n"); fails++; }
    else printf("  ok    cpu_co_read: no fields; msg / message_id / core / pci refused; cpu-co-read, CO writes and SMU commands are unknown methods\n");
    /* 3.0, the fan: the card, the curve with its typed temperature, zero RPM; never "test anyway" */
    wreq("{\"method\":\"gpu_apply_fan_curve\"," ID ",\"fan_curve\":\"35:30,47:34,60:58,72:81,85:100\",\"fan_full_c\":85}", NULL, BDM_APPLY_FAN_CURVE);
    req("{\"method\":\"gpu_apply_fan_curve\"," ID ",\"fan_curve\":\"35:30,47:34,60:58,72:81,85:100\"}", "fan_full_c is required", 0, NULL, 0);
    req("{\"method\":\"gpu_apply_fan_curve\"," ID ",\"fan_full_c\":85}", "the field fan_curve is required", 0, NULL, 0);
    req("{\"method\":\"gpu_apply_fan_curve\"," ID ",\"fan_curve\":\"35:30,47:34,60:58,72:81,85:100\",\"fan_full_c\":85,\"override_lact\":true}", "unknown request field: override_lact", 0, NULL, 0);
    req("{\"method\":\"gpu_apply_fan_curve\"," ID ",\"fan_curve\":\"35:30;47:34\",\"fan_full_c\":85}", "the field fan_curve", 0, NULL, 0);
    req("{\"method\":\"gpu_apply_fan_curve\"," ID ",\"fan_curve\":35,\"fan_full_c\":85}", "the field fan_curve", 0, NULL, 0);
    req("{\"method\":\"gpu_apply_fan_curve\"," ID ",\"fan_curve\":\"35:30\",\"fan_full_c\":-1}", "fan_full_c must be", 0, NULL, 0);
    req("{\"method\":\"gpu_apply_fan_curve\",\"fan_curve\":\"35:30\",\"fan_full_c\":35}", "the field pci is required", 0, NULL, 0);
    wreq("{\"method\":\"gpu_apply_zero_rpm\"," ID ",\"zero_rpm\":true,\"zero_rpm_stop_c\":45}", NULL, BDM_APPLY_ZERO_RPM);
    req("{\"method\":\"gpu_apply_zero_rpm\"," ID "}", "the field zero_rpm is required", 0, NULL, 0);
    req("{\"method\":\"gpu_apply_zero_rpm\"," ID ",\"zero_rpm\":1}", "zero_rpm must be true or false", 0, NULL, 0);
    req("{\"method\":\"gpu_apply_zero_rpm\"," ID ",\"zero_rpm\":true,\"override_lact\":true}", "unknown request field: override_lact", 0, NULL, 0);
    wreq("{\"method\":\"gpu_reset_fan\"," ID "}", NULL, BDM_RESET_FAN);
    req("{\"method\":\"gpu_reset_fan\"," ID ",\"override_lact\":true}", "unknown request field: override_lact", 0, NULL, 0);
    /* the start-up profile (3.0): the card and a name, no confirmation flag; clear and apply take no field */
    wreq("{\"method\":\"set_boot_profile\"," ID ",\"name\":\"uv 1124\",\"voltage_offset_mv\":-90}", NULL, BDM_BOOT_SET);
    req("{\"method\":\"set_boot_profile\"," ID ",\"voltage_offset_mv\":-90}", "the field name is required", 0, NULL, 0);
    req("{\"method\":\"set_boot_profile\"," ID ",\"name\":\"x\"}", "needs at least one of", 0, NULL, 0);
    req("{\"method\":\"set_boot_profile\"," ID ",\"name\":\"a/b\",\"voltage_offset_mv\":-90}", "the field name must be", 0, NULL, 0);
    req("{\"method\":\"set_boot_profile\"," ID ",\"name\":\" x\",\"voltage_offset_mv\":-90}", "the field name must be", 0, NULL, 0);
    req("{\"method\":\"set_boot_profile\"," ID ",\"name\":7,\"voltage_offset_mv\":-90}", "the field name must be", 0, NULL, 0);
    req("{\"method\":\"set_boot_profile\"," ID ",\"name\":\"x\",\"voltage_offset_mv\":-90,\"override_lact\":true}", "unknown request field", 0, NULL, 0);
    req("{\"method\":\"set_boot_profile\",\"name\":\"x\",\"voltage_offset_mv\":-90}", "the field pci is required", 0, NULL, 0);
    req("{\"method\":\"clear_boot_profile\"}", NULL, BDM_BOOT_CLEAR, NULL, 0);
    req("{\"method\":\"apply_boot_profile\"}", NULL, BDM_BOOT_APPLY, NULL, 0);
    req("{\"method\":\"apply_boot_profile\",\"pci\":\"0000:03:00.0\"}", "unknown request field", 0, NULL, 0);
    req("{\"method\":\"clear_boot_profile\",\"name\":\"x\"}", "unknown request field", 0, NULL, 0);
    /* the write requests (phase 3) */
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":-100}", NULL, BDM_APPLY_VOLTAGE);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":-0}", NULL, BDM_APPLY_VOLTAGE);
    wreq("{\"method\":\"gpu_apply_clock_offsets\"," ID ",\"sclk_offset_mhz\":650,\"past_suggested_cap\":true,\"override_lact\":false}", NULL, BDM_APPLY_CLOCK);
    wreq("{\"method\":\"gpu_apply_memory_clock\"," ID ",\"mclk_max_mhz\":1400}", NULL, BDM_APPLY_MEMORY);
    wreq("{\"method\":\"gpu_apply_power_limit\"," ID ",\"power_limit_w\":330,\"above_factory_power\":true}", NULL, BDM_APPLY_POWER);
    wreq("{\"method\":\"gpu_apply_settings\"," ID ",\"power_limit_w\":300}", NULL, BDM_APPLY_SETTINGS);
    wreq("{\"method\":\"gpu_reset_defaults\"," ID "}", NULL, BDM_RESET_DEFAULTS);
    /* phase 5: the tuning session, the reset watch's events, a change that names its session */
#define TOK "0123456789abcdef0123456789abcdef"
    wreq("{\"method\":\"tuning_session_begin\"," ID "}", NULL, BDM_SESSION_BEGIN);
    wreq("{\"method\":\"tuning_session_begin\",\"pci\":\"0000:03:00.0\"}", "is required", 0);
    wreq("{\"method\":\"tuning_session_begin\"," ID ",\"voltage_offset_mv\":-50}", "unknown request field", 0);
    wreq("{\"method\":\"tuning_session_begin\"," ID ",\"session\":\"" TOK "\"}", "unknown request field", 0);
    wreq("{\"method\":\"gpu_apply_settings\"," ID ",\"power_limit_w\":300,\"session\":\"" TOK "\"}", NULL, BDM_APPLY_SETTINGS);
    wreq("{\"method\":\"gpu_apply_settings\"," ID ",\"power_limit_w\":300,\"session\":\"0123456789ABCDEF0123456789abcdef\"}", "session's name", 0);
    wreq("{\"method\":\"gpu_apply_settings\"," ID ",\"power_limit_w\":300,\"session\":\"0123\"}", "session's name", 0);
    wreq("{\"method\":\"gpu_apply_settings\"," ID ",\"power_limit_w\":300,\"session\":null}", "session's name", 0);
    wreq("{\"method\":\"gpu_reset_defaults\"," ID ",\"session\":\"" TOK "\"}", NULL, BDM_RESET_DEFAULTS);
    {
        bd_request rq;
        char err[300];
        const char *l1 = "{\"method\":\"tuning_session_heartbeat\",\"session\":\"" TOK "\"}";
        const char *l2 = "{\"method\":\"tuning_session_end\",\"session\":\"" TOK "\",\"restore\":\"start\"}";
        const char *l3 = "{\"method\":\"tuning_session_end\",\"session\":\"" TOK "\",\"restore\":\"keep\"}";
        const char *l4 = "{\"method\":\"gpu_reset_events\",\"pci\":\"0000:03:00.0\",\"since_boot_s\":120}";
        checks += 4;
        if (bd_parse(l1, strlen(l1), &rq, err, sizeof err) || rq.method != BDM_SESSION_HEARTBEAT || !rq.has_session || strcmp(rq.session, TOK)) { printf("  FAIL  %s\n", l1); fails++; }
        if (bd_parse(l2, strlen(l2), &rq, err, sizeof err) || rq.method != BDM_SESSION_END || rq.restore != BD_RESTORE_START) { printf("  FAIL  %s\n", l2); fails++; }
        if (bd_parse(l3, strlen(l3), &rq, err, sizeof err) || rq.method != BDM_SESSION_END || rq.restore != BD_RESTORE_KEEP) { printf("  FAIL  %s\n", l3); fails++; }
        if (bd_parse(l4, strlen(l4), &rq, err, sizeof err) || rq.method != BDM_RESET_EVENTS || rq.since_boot_s != 120 || !rq.has_pci) { printf("  FAIL  %s\n", l4); fails++; }
    }
    req("{\"method\":\"tuning_session_heartbeat\"}", "session is required", 0, NULL, 0);
    req("{\"method\":\"tuning_session_end\",\"session\":\"" TOK "\"}", "restore is required", 0, NULL, 0);
    req("{\"method\":\"tuning_session_end\",\"session\":\"" TOK "\",\"restore\":\"stock\"}", "\"start\"", 0, NULL, 0);
    req("{\"method\":\"tuning_session_end\",\"session\":\"" TOK "\",\"restore\":true}", "\"start\"", 0, NULL, 0);
    req("{\"method\":\"tuning_session_heartbeat\",\"session\":\"" TOK "\"," ID "}", "unknown request field", 0, NULL, 0);
    req("{\"method\":\"gpu_reset_events\",\"since_boot_s\":-1}", "since_boot_s", 0, NULL, 0);
    req("{\"method\":\"gpu_reset_events\",\"since_boot_s\":1.5}", "since_boot_s", 0, NULL, 0);
    req("{\"method\":\"gpu_reset_events\",\"session\":\"" TOK "\"}", "unknown request field", 0, NULL, 0);
    req("{\"method\":\"gpu_reset_events\"}", NULL, BDM_RESET_EVENTS, NULL, 0);
#undef TOK
    /* phase 5: the kernel's device events (uevents) that the reset watch counts */
    {
        static const struct { const char *ev; int want; const char *kind, *pci, *detail, *task; int pid; } U[] = {
            { "change@/devices/pci0000:00/0000:00:01.1/0000:01:00.0/0000:02:00.0/0000:03:00.0/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:00:01.1/0000:01:00.0/0000:02:00.0/0000:03:00.0/drm/card0|SUBSYSTEM=drm|WEDGED=none|PID=1234|TASK=kwin_wayland|SEQNUM=4711",
              1, "gpu-reset", "0000:03:00.0", "none", "kwin_wayland", 1234 },
            { "change@/devices/pci0000:00/0000:0B:00.0/drm/card1|ACTION=change|DEVPATH=/devices/pci0000:00/0000:0B:00.0/drm/card1|SUBSYSTEM=drm|WEDGED=rebind,bus-reset",
              1, "gpu-wedged", "0000:0b:00.0", "rebind,bus-reset", "", -1 },
            { "remove@/devices/pci0000:00/0000:03:00.0/drm/card0|ACTION=remove|DEVPATH=/devices/pci0000:00/0000:03:00.0/drm/card0|SUBSYSTEM=drm",
              1, "card-removed", "0000:03:00.0", "", "", -1 },
            /* not counted: a hot-plug of a screen, a render node, a connector, another subsystem, udev's own copy, a card that is no PCI device */
            { "change@/devices/pci0000:00/0000:03:00.0/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:03:00.0/drm/card0|SUBSYSTEM=drm|HOTPLUG=1", 0, "", "", "", "", -1 },
            { "change@/devices/pci0000:00/0000:03:00.0/drm/renderD128|ACTION=change|DEVPATH=/devices/pci0000:00/0000:03:00.0/drm/renderD128|SUBSYSTEM=drm|WEDGED=none", 0, "", "", "", "", -1 },
            { "change@/devices/pci0000:00/0000:03:00.0/drm/card0/card0-DP-1|ACTION=change|DEVPATH=/devices/pci0000:00/0000:03:00.0/drm/card0/card0-DP-1|SUBSYSTEM=drm|WEDGED=none", 0, "", "", "", "", -1 },
            { "change@/devices/pci0000:00/0000:03:00.0/net/x|ACTION=change|DEVPATH=/devices/pci0000:00/0000:03:00.0/drm/card0|SUBSYSTEM=net|WEDGED=none", 0, "", "", "", "", -1 },
            { "libudev|ACTION=change|SUBSYSTEM=drm|WEDGED=none", -1, "", "", "", "", -1 },
            { "change@/devices/platform/simple-framebuffer.0/drm/card0|ACTION=change|DEVPATH=/devices/platform/simple-framebuffer.0/drm/card0|SUBSYSTEM=drm|WEDGED=none", 0, "", "", "", "", -1 },
            { "add@/devices/pci0000:00/0000:03:00.0/drm/card0|ACTION=add|DEVPATH=/devices/pci0000:00/0000:03:00.0/drm/card0|SUBSYSTEM=drm", 0, "", "", "", "", -1 },
            /* a value that is not plain is not repeated as it is */
            { "change@/devices/pci0000:00/0000:03:00.0/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:03:00.0/drm/card0|SUBSYSTEM=drm|WEDGED=none\"x|TASK=a\"b\\c|PID=12x",
              1, "gpu-wedged", "0000:03:00.0", "none?x", "a?b?c", -1 },
        };
        size_t i;
        for (i = 0; i < sizeof U / sizeof U[0]; i++) {
            char b[600];
            size_t l = strlen(U[i].ev), k;
            rw_event e;
            int r;
            memcpy(b, U[i].ev, l + 1);
            for (k = 0; k < l; k++) if (b[k] == '|') b[k] = 0;
            r = rw_parse(b, l + 1, &e);
            checks++;
            if (r != U[i].want || (r == 1 && (strcmp(e.kind, U[i].kind) || strcmp(e.pci, U[i].pci) || strcmp(e.detail, U[i].detail) ||
                                               strcmp(e.task, U[i].task) || e.pid != U[i].pid))) {
                printf("  FAIL  uevent %zu: %d (wanted %d) kind %s pci %s detail %s task %s pid %d\n", i, r, U[i].want, e.kind, e.pci, e.detail, e.task, e.pid);
                fails++;
            }
        }
        {
            rw_event z;
            checks++;
            if (rw_parse("x", 1, &z) != -1 || rw_parse("change@/a", 9, &z) != -1 || rw_parse("", 0, &z) != -1) { printf("  FAIL  uevent without NUL\n"); fails++; }
        }
    }
    wreq("{\"method\":\"gpu_apply_settings\"," ID "}", "needs at least one", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID "}", "voltage_offset_mv is required", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\",\"pci\":\"0000:03:00.0\",\"voltage_offset_mv\":-100}", "vendor_id is required", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":-100.0}", "whole number", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":-1e2}", "whole number", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":\"-100\"}", "whole number", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":-2001}", "whole number", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":99999999999999999999}", "whole number", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":null}", "whole number", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":-100,\"override_lact\":null}", "true or false", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":-100,\"past_suggested_cap\":true}", "unknown request field", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\"," ID ",\"voltage_offset_mv\":-100,\"floor_mv\":-200}", "unknown request field", 0);
    wreq("{\"method\":\"gpu_apply_power_limit\"," ID ",\"power_limit_w\":0}", "whole number", 0);
    wreq("{\"method\":\"gpu_reset_defaults\"," ID ",\"voltage_offset_mv\":0}", "unknown request field", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\",\"pci\":\"0000:03:00.0\",\"vendor_id\":\"1002\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\",\"voltage_offset_mv\":-100}", "PCI id", 0);
    wreq("{\"method\":\"gpu_apply_voltage_offset\",\"pci\":\"0000:03:00.0\",\"vendor_id\":\"0x10022\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\",\"voltage_offset_mv\":-100}", "PCI id", 0);
    {
        checks++;
        if (bd_parse("{\"method\":\"gpu_apply_settings\"," ID ",\"voltage_offset_mv\":-50,\"sclk_offset_mhz\":200,\"mclk_max_mhz\":1300,\"power_limit_w\":280}",
                     strlen("{\"method\":\"gpu_apply_settings\"," ID ",\"voltage_offset_mv\":-50,\"sclk_offset_mhz\":200,\"mclk_max_mhz\":1300,\"power_limit_w\":280}"), &rq, err, sizeof err) ||
            !rq.want.has_vo || rq.want.vo_mv != -50 || rq.want.sclk_off_mhz != 200 || rq.want.mclk_max_mhz != 1300 || rq.want.power_w != 280 ||
            rq.vendor_id != 0x1002 || rq.device_id != 0x7550 || rq.sub_vendor != 0x1eae || rq.sub_device != 0x8811 || rq.wake || rq.want.override_lact) {
            printf("  FAIL  gpu_apply_settings values: %s\n", err); fails++;
        }
    }
    plan_tests();

    /* sizes and odd bytes */
    memset(big, ' ', sizeof big);
    memcpy(big, "{\"method\":\"status\"}", 19);
    checks++;
    if (bd_parse(big, BD_MAX_LINE, &rq, err, sizeof err)) { printf("  FAIL  a 64 KB line with spaces after the object: %s\n", err); fails++; }
    checks++;
    if (!bd_parse(big, BD_MAX_LINE + 1, &rq, err, sizeof err) || !strstr(err, "longer than")) { printf("  FAIL  a line over 64 KB was accepted\n"); fails++; }
    checks++;
    if (!bd_parse("{\"method\":\"status\"}\0", 20, &rq, err, sizeof err) || !strstr(err, "NUL")) { printf("  FAIL  a NUL byte was accepted\n"); fails++; }
    checks++;
    {
        char line[600];
        memset(line, 'a', sizeof line);
        memcpy(line, "{\"method\":\"", 11);
        memcpy(line + 590, "\"}", 3);
        if (!bd_parse(line, 592, &rq, err, sizeof err) || !strstr(err, "too long")) { printf("  FAIL  a 579-letter method name: %s\n", err); fails++; }
    }
    checks++;
    {   /* 17 fields */
        char line[1024] = "{\"method\":\"status\"";
        int i;
        for (i = 0; i < 16; i++) snprintf(line + strlen(line), sizeof line - strlen(line), ",\"f%d\":1", i);
        strcat(line, "}");
        if (!bd_parse(line, strlen(line), &rq, err, sizeof err) || !strstr(err, "more than 16 fields")) { printf("  FAIL  17 fields: %s\n", err); fails++; }
    }
    /* an echoed field name is made safe to show */
    checks++;
    if (!bd_parse("{\"method\":\"status\",\"a\\\"b\\u001b[31m\":1}", 37, &rq, err, sizeof err) || strchr(err, '"') || strchr(err, 0x1b)) {
        printf("  FAIL  the echoed field name was not made safe: %s\n", err); fails++;
    }

    /* the OverDrive table */
    od("OD_SCLK_OFFSET:\n300Mhz\nOD_MCLK:\n0: 676Mhz\n1: 1375MHz\nOD_VDDGFX_OFFSET:\n-110mV\nOD_RANGE:\nSCLK_OFFSET: -500Mhz 1000Mhz\n", BC_OD_OFFSETS, -110, 300, 1375, N);
    od("OD_SCLK:\n0: 500Mhz\n1: 2900Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1249MHz\nOD_VDDGFX_OFFSET:\n0mV\n", BC_OD_OFFSETS, 0, N, 1249, 2900);
    od("OD_SCLK:\n0: 500Mhz\n1: 2575Mhz\nOD_VDDC_CURVE:\n0: 700Mhz 800mV\n", BC_OD_OLDER, N, N, N, N);
    {   /* the lowest clocks ("0:" lines): the memory clock's on RDNA 4, both on RDNA 3 */
        bc_card c;
        memset(&c, 0, sizeof c);
        c.mclk_min_mhz = c.sclk_min_mhz = c.sclk_max_mhz = BC_NONE;
        bc_od_parse(&c, "OD_SCLK_OFFSET:\n300Mhz\nOD_MCLK:\n0: 676Mhz\n1: 1375MHz\nOD_VDDGFX_OFFSET:\n-110mV\n");
        checks++;
        if (c.mclk_min_mhz != 676 || c.sclk_min_mhz != BC_NONE) { printf("  FAIL  lowest memory clock: %d\n", c.mclk_min_mhz); fails++; }
        memset(&c, 0, sizeof c);
        c.mclk_min_mhz = c.sclk_min_mhz = c.sclk_max_mhz = BC_NONE;
        bc_od_parse(&c, "OD_SCLK:\n0: 500Mhz\n1: 2900Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1249MHz\nOD_VDDGFX_OFFSET:\n0mV\n");
        checks++;
        if (c.mclk_min_mhz != 97 || c.sclk_min_mhz != 500 || c.sclk_max_mhz != 2900) { printf("  FAIL  RDNA 3 lowest clocks: %d %d\n", c.mclk_min_mhz, c.sclk_min_mhz); fails++; }
    }
    {   /* the OverDrive fan settings: any change between the start of a plan and its commit is named (fail closed) */
        static bc_fan a, b;
        char why[600];
        int k;
        memset(&a, 0, sizeof a);
        a.state[3] = 1;
        snprintf(a.text[3], sizeof a.text[3], "FAN_MINIMUM_PWM:\n25\nOD_RANGE:\nMINIMUM_PWM: 0 100\n");
        a.state[0] = 1;
        snprintf(a.text[0], sizeof a.text[0], "OD_FAN_CURVE:\n0: 40C 20%%\n1: 50C 35%%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 110C\n");
        b = a;
        checks++;
        if (bp_fan_changed(&a, &b, why, sizeof why) || why[0]) { printf("  FAIL  unchanged fan settings counted as changed: %s\n", why); fails++; }
        snprintf(b.text[3], sizeof b.text[3], "FAN_MINIMUM_PWM:\n40\nOD_RANGE:\nMINIMUM_PWM: 0 100\n");
        checks++;
        if (bp_fan_changed(&a, &b, why, sizeof why) != 1 || !strstr(why, "fan_minimum_pwm (was 25, now 40)")) { printf("  FAIL  a changed minimum PWM: %s\n", why); fails++; }
        b = a;
        snprintf(b.text[0], sizeof b.text[0], "OD_FAN_CURVE:\n0: 40C 20%%\n1: 55C 35%%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 110C\n");
        checks++;
        if (bp_fan_changed(&a, &b, why, sizeof why) != 1 || !strstr(why, "fan_curve (was 0: 40C 20%, 1: 50C 35%, now 0: 40C 20%, 1: 55C 35%)")) { printf("  FAIL  a changed fan curve: %s\n", why); fails++; }
        b = a;
        b.state[3] = -1; b.text[3][0] = 0;
        b.state[5] = 1; snprintf(b.text[5], sizeof b.text[5], "FAN_ZERO_RPM_ENABLE:\n1\n");
        b.state[0] = 0; b.text[0][0] = 0;
        checks++;
        if (bp_fan_changed(&a, &b, why, sizeof why) != 3 || !strstr(why, "fan_minimum_pwm (cannot be read") || !strstr(why, "fan_zero_rpm_enable (appeared")
            || !strstr(why, "fan_curve (gone")) { printf("  FAIL  unreadable / appeared / gone fan files: %s\n", why); fails++; }
        a.state[3] = b.state[3] = -1;
        a.text[3][0] = b.text[3][0] = 0;
        b.state[5] = 0; b.text[5][0] = 0; b.state[0] = 1; snprintf(b.text[0], sizeof b.text[0], "%s", a.text[0]);
        checks++;
        if (bp_fan_changed(&a, &b, why, sizeof why) != 1) { printf("  FAIL  a fan file unreadable at both reads must still refuse: %s\n", why); fails++; }
        memset(&a, 0, sizeof a);
        memset(&b, 0, sizeof b);
        checks++;
        if (bp_fan_changed(&a, &b, why, sizeof why)) { printf("  FAIL  a card without fan settings: %s\n", why); fails++; }
        for (k = 0; k < BC_FAN_FILES; k++) { a.state[k] = b.state[k] = 1; memset(a.text[k], 'x', BC_FAN_TEXT - 1); memset(b.text[k], 'x', BC_FAN_TEXT - 1); }
        b.text[6][BC_FAN_TEXT - 2] = 'y';
        checks++;
        if (bp_fan_changed(&a, &b, why, sizeof why) != 1 || strlen(why) >= sizeof why) { printf("  FAIL  long fan text: %s\n", why); fails++; }
    }
    od("", BC_OD_NONE, N, N, N, N);
    od("OD_VDDGFX_OFFSET:\n99999999999999999999mV\n", BC_OD_NONE, N, N, N, N);
    od("garbage\n\n\n:::\nOD_\n", BC_OD_NONE, N, N, N, N);

    {   /* RTM review L88: the settings file takes every user id --setup can write (up to 4294967294) */
        char b1[] = "allowed_uids = 1000, 2147483648, 4294967294\nagreement = 1\n", b2[] = "allowed_uids = 4294967295\n",
             b3[] = "allowed_uids = 18446744073709551616\n", b4[] = "allowed_uids = 0\n";
        unsigned u[8];
        int ag = 0, k;
        checks++;
        k = bd_parse_settings(b1, u, 8, &ag, "x", err, sizeof err);
        if (k != 3 || u[0] != 1000 || u[1] != 2147483648U || u[2] != 4294967294U || ag != 1) { printf("  FAIL  settings: user ids at and above 2^31 (%d: %s)\n", k, err); fails++; }
        checks++;
        ag = 0;
        if (bd_parse_settings(b2, u, 8, &ag, "x", err, sizeof err) != -1 || bd_parse_settings(b3, u, 8, &ag, "x", err, sizeof err) != -1) { printf("  FAIL  settings: 4294967295 and beyond refused\n"); fails++; }
        checks++;
        ag = 0;
        if (bd_parse_settings(b4, u, 8, &ag, "x", err, sizeof err) != 1 || u[0] != 0) { printf("  FAIL  settings: user 0\n"); fails++; }
    }
    {   /* 3.0 RTM (owner F6): CoolerControl's config.toml reader (bc_cc_parse) */
        static const struct { const char *t; int want; const char *names, *why; } C[] = {
            { "", -1, "", "no [devices] section" },   /* (Fable check 2, M2: an empty or cut-off file is unknown, not reads-only) */
            { "[legacy690]\n\n[device-settings]\n", -1, "", "no [devices] section" },
            { "# only a comment\n[devices]\n\"g1\" = \"amdgpu\"\n[[profiles]]\ntemp_source = { temp_name = \"temp2\", device_uid = \"g1\" }\n", 0, "", "" },
            { "[devices]\n\"g1\" = \"amdgpu\"\n[device-settings.\"g1\"]\nfan1 = { profile_uid = \"x\" }\n", 1, "amdgpu", "" },
            { "[device-settings.g1]\nfan1 = { speed_fixed = 40 }\n[devices]\ng1 = \"AMDGPU\"\n", 1, "AMDGPU", "" },   /* (the order does not matter; any case) */
            { "[devices]\n\"n1\" = \"NVIDIA GeForce RTX 4080\"\n[device-settings.n1]\nfan1 = { speed_fixed = 40 }\n", 1, "NVIDIA GeForce RTX 4080", "" },
            { "[devices]\n'c1' = \"nct6798\"\n[device-settings.'c1']\nfan1 = { speed_fixed = 40 }\nfan2 = { profile_uid = \"x\" }\n", 0, "", "" },
            { "[device-settings.u9]\nfan1 = { speed_fixed = 40 }\n", 1, "a device CoolerControl does not list", "" },   /* (not listed: counted) */
            { "[devices]\n\"g1\" = \"amdgpu\"\n[device-settings.g1]\n", 0, "", "" },   /* (a section with no key sets nothing) */
            { "[devices]\n\"g1\" = \"amdgpu\"\n[device-settings.g1.fan1]\nprofile_uid = \"x\"\n", 1, "amdgpu", "" },   /* (a channel as a sub-table) */
            { "[devices]\ng1 = \"amdgpu\"\n[x]\nlist = [\n  [1, 2],\n  \"a ] b\", # ]\n]\n[device-settings.g1]\nfan1 = { speed_fixed = 40 } # set\n", 1, "amdgpu", "" },
            { "[devices]\n\"g1\" = 3\n", -1, "", "line 2" },
            { "[devices\n", -1, "", "line 1" },
            { "a = \"\"\"\nx\n\"\"\"\n", -1, "", "line 1" },
            { "a = [1, 2\n", -1, "", "line 1" },
            { "just words\n", -1, "", "line 1" },
            { "[devices]\n\"g1\" = \"amdgpu\" trailing\n", -1, "", "line 2" },
            /* (Fable check 2, M1) the same setting written other valid TOML ways: unknown (the block stays), never reads-only */
            { "[devices]\nabc = \"amdgpu\"\n[device-settings]\nabc = { fan1 = { speed_fixed = 50 } }\n", -1, "", "line 4" },
            { "[devices]\nabc = \"amdgpu\"\n[device-settings]\nabc.fan1 = { speed_fixed = 50 }\n", -1, "", "line 4" },
            { "device-settings.abc.fan1 = { speed_fixed = 50 }\n[devices]\nabc = \"amdgpu\"\n", -1, "", "line 1" },
            { "device-settings = { abc = { fan1 = { speed_fixed = 50 } } }\n[devices]\nabc = \"amdgpu\"\n", -1, "", "line 1" },
            { "[devices]\nabc = \"amdgpu\"\n[device-settings]\n[device-settings.c1]\nfan1 = { speed_fixed = 40 }\n[devices2]\nx = 1\n", 1, "a device CoolerControl does not list", "" },
            { "[devices]\nabc = \"amdgpu\"\nn = \"nct6798\"\n\n[device-settings]\n\n[device-settings.n]\nfan1 = { speed_fixed = 40 }\n", 0, "", "" },   /* (the bare header alone, as in every real file) */
        };
        size_t i;
        for (i = 0; i < sizeof C / sizeof C[0]; i++) {
            char g[200], w[400];
            int r = bc_cc_parse(C[i].t, strlen(C[i].t), g, sizeof g, w, sizeof w);
            checks++;
            if (r != C[i].want || strcmp(g, C[i].names) || (C[i].why[0] && !strstr(w, C[i].why)))
                { printf("  FAIL  coolercontrol config %zu: %d '%s' (%s), wanted %d '%s'\n", i, r, g, w, C[i].want, C[i].names); fails++; }
        }
    }
    t_cpu_conf_ok(); t_cpu_conf_reserved(); t_cpu_conf_version_param(); t_cpu_conf_bad(); t_settings_unchanged(); t_conf_put(); t_floor_warning();
    t_parse_cpu_methods(); t_bcp_record_ok(); t_dispatch_ext(); t_begin_no_thread();
    t_cpu_conf_limits_ok(); t_cpu_conf_limits_bad(); t_cpu_conf_a_file(); t_cpu_conf_a_fixtures();   /* chain D Task 5 */
    t_parse_cpu_boost(); t_bcp_record_d_keys(); t_bcp_record_a_format(); t_bcp_record_tier_boost_only(); t_touched_kinds();   /* chain D Task 6 */
    t_parse_cpu_limits(); t_bcp_record_lim(); t_bcp_record_lim_own();   /* chain D Task 11 (+ fix round 1) */
    t_parse_accept_lim();   /* chain D Task 12 fix round 1 (I-3) */
    t_parse_accept_boost();   /* chain D final review (M-3) */
    t_khz_differs(); t_unknown_method_names_d();   /* chain D Task 7 */
    t_nvme();   /* 4.2.2 Task 1 */
    printf("%s: %d checks, %d failed\n", fails ? "SOME FAILED" : "ALL OK", checks, fails);
    return fails ? 1 : 0;
}
