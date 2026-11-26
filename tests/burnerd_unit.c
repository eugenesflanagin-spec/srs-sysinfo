/* tests/burnerd_unit.c - srs-burnerd's request reader, the shared OverDrive table reader and the planner
 * (burner_plan.c: the checks and the write order), case by case (make test-burnerd). No socket, no files.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_card.h"
#include "burnerd_api.h"
#include "burnerd_req.h"
#include "burnerd_watch.h"
#include "burner_plan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;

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
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -100), 0, "vo -100|c", NULL);
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -111), 0, NULL, "below-floor");
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -121), 0, NULL, "below-floor");          /* LACT's own value: still below SRS's floor */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -201), 0, NULL, "out-of-range");         /* the range is checked first */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = 5), 0, NULL, "out-of-range");
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 501), 0, NULL, "needs-confirmation");
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 501, w.past_suggested_cap = 1), 0, NULL, "foreign-value");   /* LACT's -121 mV would go along */
    g.vo_mv = -50;
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 501, w.past_suggested_cap = 1), 0, "s 501|c", NULL);
    g.vo_mv = -121;
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 1001, w.past_suggested_cap = 1), 0, NULL, "out-of-range");
    plan(&g, &L, W(w.has_power = 1, w.power_w = 305), 0, NULL, "needs-confirmation");
    plan(&g, &L, W(w.has_power = 1, w.power_w = 305, w.above_factory_power = 1), 0, "305000000", NULL);
    plan(&g, &L, W(w.has_power = 1, w.power_w = 375, w.above_factory_power = 1), 0, NULL, "out-of-range");
    plan(&g, &L, W(w.has_power = 1, w.power_w = 374), 0, NULL, "needs-confirmation");   /* above factory: confirmed or refused, even unchanged */
    plan(&g, &L, W(w.has_power = 1, w.power_w = 374, w.above_factory_power = 1), 0, "", NULL);   /* the value it has: nothing written */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -50, w.has_sclk = 1, w.sclk_off_mhz = 200, w.has_mclk = 1, w.mclk_max_mhz = 1400, w.has_power = 1, w.power_w = 250), 0,
         "m 1 1400|s 200|vo -50|c|250000000", NULL);
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -50), 1, NULL, "lact-running");
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -50, w.override_lact = 1), 1, NULL, "lact-running");   /* not allowed by root */
    plan(&g, &L, W(w.reset = 1), 1, NULL, "lact-running");
    {
        bp_limits LA = L;
        LA.allow_lact_override = 1;
        plan(&g, &LA, W(w.has_vo = 1, w.vo_mv = -50, w.override_lact = 1), 1, "vo -50|c", NULL);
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
    plan(&g, &L, W(w.has_power = 1, w.power_w = 250), 0, "250000000", NULL);           /* no commit: still works */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -100, w.has_sclk = 1, w.sclk_off_mhz = 200), 0, "s 200|vo -100|c", NULL);   /* it sets the voltage itself */
    plan(&g, &L, W(w.reset = 1), 0, "r|c|304000000", NULL);                         /* r replaces the whole table */
    {
        const char *c = NULL;
        char m[900], t[300];
        checks++;
        if (!bp_make(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 200), 0, &p, &c, m, sizeof m) || !strstr(m, "voltage offset -121 mV") ||
            !strstr(m, "below SRS's undervolt floor of -110 mV") || !strstr(m, "does not commit") || !strstr(m, "power limit alone still works") || p.n) {
            printf("  FAIL  the foreign-value refusal names the value and the rule: %s\n", m); fails++;
        }
        g.vo_mv = -50;
        checks++;
        if (bp_make(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 200), 0, &p, &c, m, sizeof m) || p.nc != 3) { printf("  FAIL  carried: %d (%s)\n", p.nc, m); fails++; }
        bp_carry_text(p.carry, p.nc, t, sizeof t);
        checks++;
        if (strcmp(t, "voltage offset -50 mV, memory clock (highest) 1375 MHz, memory clock (lowest) 1375 MHz")) { printf("  FAIL  carry text: %s\n", t); fails++; }
        /* right before the commit: SRS's own value must show as staged */
        {
            bc_card t2 = g;
            int k;
            char why2[300];
            t2.sclk_off_mhz = 200;
            checks++;
            if (bp_carried(&t2, &L, &p, 1, &k, NULL, why2, sizeof why2) || k != 3) { printf("  FAIL  carried before the commit: %s\n", why2); fails++; }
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
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -60), 0, "vo -60|c", NULL);              /* +800 MHz: inside the default +1000 ceiling */
    {
        bp_limits LC = L;
        LC.ceiling_mhz = LC.suggested_cap_mhz = 300;
        plan(&g, &LC, W(w.has_vo = 1, w.vo_mv = -60), 0, NULL, "foreign-value");    /* above a stricter ceiling */
    }
    g.sclk_off_mhz = 300; g.mclk_min_mhz = 1450;
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -60), 0, NULL, "foreign-value");         /* lowest memory clock above the highest */
    plan(&g, &L, W(w.has_vo = 1, w.vo_mv = -60, w.has_mclk = 1, w.mclk_max_mhz = 1460), 0, "m 1 1460|vo -60|c", NULL);
    g.mclk_min_mhz = 1375; g.r_vo[0] = g.r_vo[1] = BC_NONE;
    plan(&g, &L, W(w.has_sclk = 1, w.sclk_off_mhz = 200), 0, NULL, "foreign-value");   /* a voltage offset without a reported range */
    /* re-check A: amdgpu assigns a highest memory clock before refusing one below the lowest: never sent */
    card9070(&g); g.vo_mv = -50;
    plan(&g, &L, W(w.has_mclk = 1, w.mclk_max_mhz = 1374), 0, NULL, "out-of-range");
    plan(&g, &L, W(w.has_mclk = 1, w.mclk_max_mhz = 1375), 0, "m 1 1375|c", NULL);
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
    plan(&r3, &L, W(w.has_vo = 1, w.vo_mv = -50), 0, "vo -50|c", NULL);             /* RDNA 3: its clocks inside their ranges go along */
    r3.sclk_max_mhz = 5100;
    plan(&r3, &L, W(w.has_vo = 1, w.vo_mv = -50), 0, NULL, "foreign-value");
    r3.sclk_max_mhz = 2900; r3.sclk_min_mhz = 3000;
    plan(&r3, &L, W(w.has_vo = 1, w.vo_mv = -50), 0, NULL, "foreign-value");
    nv = g; nv.vendor = "nvidia"; snprintf(nv.driver, sizeof nv.driver, "nvidia");
    plan(&nv, &L, W(w.has_power = 1, w.power_w = 250), 0, NULL, "not-supported");
    /* the limits file */
    checks++;
    if (bp_limits_parse("# c\n\nvoltage_floor_mv = -130\nsclk_ceiling_mhz=300\n", &L2, why, sizeof why) || L2.floor_mv != -130 || L2.ceiling_mhz != 300 ||
        L2.suggested_cap_mhz != 300 || strcmp(L2.floor_source, "file") || L2.allow_lact_override) { printf("  FAIL  limits file: %s\n", why); fails++; }
    checks++;
    {
        bp_limits L3;
        if (bp_limits_parse("allow_lact_override = 1\n", &L3, why, sizeof why) || !L3.allow_lact_override) { printf("  FAIL  allow_lact_override = 1: %s\n", why); fails++; }
    }
    plan(&g, &L2, W(w.has_vo = 1, w.vo_mv = -125), 0, "vo -125|c", NULL);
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
        if (bp_restore(&now, &g, &L, &p, &back, sk, sizeof sk) || back.n != 1 || strcmp(back.w[0].text, "374000000") || !strstr(sk, "voltage offset")) {
            printf("  FAIL  restore with -121 mV before (below the floor): %d writes, skipped '%s'\n", back.n, sk); fails++;
        }
        g.vo_mv = -50;
        checks++;
        if (bp_restore(&now, &g, &L, &p, &back, sk, sizeof sk) || back.n != 3 || strcmp(back.w[0].text, "vo -50") || strcmp(back.w[1].text, "c") || sk[0]) {
            printf("  FAIL  restore with -50 mV before: %d writes, skipped '%s'\n", back.n, sk); fails++;
        }
        checks++;   /* the power limit reads as before (the write did not change it): not written again */
        now.cap_w = 374;
        if (bp_restore(&now, &g, &L, &p, &back, sk, sizeof sk) || back.n != 2) { printf("  FAIL  restore with an untouched power limit: %d writes\n", back.n); fails++; }
    }
    {   /* an earlier memory clock below the card's lowest memory clock now is not written back (the driver would keep it staged) */
        bc_card was, now;
        card9070(&was); was.vo_mv = -50; was.mclk_max_mhz = 1300; was.mclk_min_mhz = 97;
        now = was; now.mclk_max_mhz = 1400; now.mclk_min_mhz = 1375;
        bp_make(&was, &L, W(w.has_mclk = 1, w.mclk_max_mhz = 1400), 0, &p, &(const char *){ NULL }, why, sizeof why);
        checks++;
        if (bp_restore(&now, &was, &L, &p, &back, sk, sizeof sk) || back.n || !strstr(sk, "below the card's lowest memory clock")) {
            printf("  FAIL  restore of a memory clock below the lowest: %d writes, skipped '%s'\n", back.n, sk); fails++;
        }
    }
#undef W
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
            "gpu_apply_vf_offsets", "gpu_apply_locked_core_clock", "set_amd_vddgfx_floor", "set_amd_sclk_ceiling", "apply_runtime_spec",
            "gpu_vf_snapshot", "client_identity", NULL };
        int i;
        for (i = 0; writes[i]; i++) {
            char line[160];
            snprintf(line, sizeof line, "{\"method\":\"%s\",\"gpu_index\":0,\"voltage_offset_mv\":-100}", writes[i]);
            req(line, "unknown method", 0, NULL, 0);
        }
    }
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

    printf("%s: %d checks, %d failed\n", fails ? "SOME FAILED" : "ALL OK", checks, fails);
    return fails ? 1 : 0;
}
