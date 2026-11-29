/* burner_nvplan.c - the checks and the write order for an NVIDIA card (see burner_nvplan.h). Pure: no I/O.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_nvplan.h"

#include <stdio.h>
#include <string.h>

#define REFUSE(c, ...) do { *code = (c); snprintf(msg, n, __VA_ARGS__); return -1; } while (0)
#define HAVE(r) ((r)[0] != BC_NONE && (r)[1] != BC_NONE)

void bn_limits_of(const bp_limits *L, bn_limits *N)
{
    N->core_ceiling = BN_CORE_CEILING_MHZ;
    if (L && L->ceiling_mhz < N->core_ceiling) N->core_ceiling = L->ceiling_mhz < 0 ? 0 : L->ceiling_mhz;
    N->core_cap = BN_CORE_SUGGESTED_MHZ < N->core_ceiling ? BN_CORE_SUGGESTED_MHZ : N->core_ceiling;
    N->mem_ceiling = BN_MEM_CEILING_MHZ;
}

static void add(bn_plan *p, int op, int a, int b)
{
    if (p->n < BN_MAX_OPS) { p->op[p->n].op = op; p->op[p->n].a = a; p->op[p->n].b = b; p->n++; }
}

void bn_op_text(const bn_op *o, char *b, size_t n)
{
    switch (o->op) {
    case BN_OP_MEM: snprintf(b, n, "memory clock offset %+d MHz", o->a); break;
    case BN_OP_CORE: snprintf(b, n, "core clock offset %+d MHz", o->a); break;
    case BN_OP_LOCK: snprintf(b, n, "lock the core clock to %d .. %d MHz", o->a, o->b); break;
    case BN_OP_UNLOCK: snprintf(b, n, "remove the core clock lock"); break;
    case BN_OP_UNLOCK_MEM: snprintf(b, n, "remove a memory clock lock"); break;
    case BN_OP_POWER: snprintf(b, n, "power limit %d W", o->a); break;
    default: snprintf(b, n, "?"); break;
    }
}

int bn_power_ok(int want, int got) { return got != BC_NONE && got >= want - 1 && got <= want + 1; }

int bn_offset_ok(int want, int got, int ceiling)
{
    if (got == BC_NONE || want == BC_NONE) return 0;
    if (got - want > BN_READBACK_TOL_MHZ || want - got > BN_READBACK_TOL_MHZ) return 0;
    return got <= want || got <= ceiling;   /* rounded up past SRS's ceiling: not as written */
}

int bn_above_factory(const bc_card *g, int w)
{
    if (g->nv_default_mw > 0) return (long long)w * 1000LL > g->nv_default_mw;
    return g->cap_default_w == BC_NONE || w > g->cap_default_w;
}

int bn_make(const bc_card *g, const bp_limits *L, const bp_want *w, int lact_running, bn_plan *p, const char **code, char *msg, size_t n)
{
    bn_limits N;
    memset(p, 0, sizeof *p);
    p->want_core = p->want_mem = p->want_power_w = BC_NONE;
    *code = NULL;
    if (n) msg[0] = 0;
    bn_limits_of(L, &N);
    if (!w->reset && !w->has_sclk && !w->has_nvmem && !w->has_power && !w->has_lock && !w->unlock && !w->has_vo && !w->has_mclk)
        REFUSE("bad-request", "the request names no value to change");
    if (w->reset && (w->has_vo || w->has_sclk || w->has_mclk || w->has_power || w->has_nvmem || w->has_lock || w->unlock))
        REFUSE("bad-request", "back to factory settings takes no values");
    if (w->has_lock && w->unlock) REFUSE("bad-request", "a request either locks the core clock or removes the lock, not both");
    if (strcmp(g->vendor, "nvidia") || strcmp(g->driver, "nvidia"))
        REFUSE("not-supported", "this is the NVIDIA planner; the card is %s (driver %s)", g->vendor, g->driver[0] ? g->driver : "none");
    if (g->asleep)
        REFUSE("asleep", "the card is asleep (powered down by the kernel to save energy), or the kernel does not say it is awake. SRS does not "
               "wake a card to change it; use the card and try again");
    if (w->has_vo)
        REFUSE("not-supported", "NVIDIA cards have no single voltage offset: their voltage follows a voltage / clock curve, which SRS only "
               "shows in this version (it does not change it)");
    if (w->has_mclk)
        REFUSE("not-supported", "the highest memory clock is an AMD setting; on an NVIDIA card SRS changes the memory clock OFFSET "
               "(memory_offset_mhz)");
    if (g->nv != 1)
        REFUSE("nvml-unavailable", "SRS's GPU service cannot use NVIDIA's management library (NVML) for this card: %s",
               g->nv_why[0] ? g->nv_why : "it was not asked");
    /* the LACT gate, as for AMD (LACT manages NVIDIA cards too): before any value is looked at */
    if (lact_running && !w->override_lact)
        REFUSE("lact-running", "LACT is running and may control this card's clocks and power limit, so SRS leaves them alone. To try it "
               "anyway (a test only: LACT puts its own values back at its next apply), send the request again with \"override_lact\": true%s",
               L->allow_lact_override ? "" : "; that answer must first be allowed by the administrator: pkexec /usr/lib/srs/srs-burnerd "
                                             "--set-limit allow-lact-override=1 --i-accept-the-risk");
    if (lact_running && !L->allow_lact_override)
        REFUSE("lact-running", "LACT is running and may control this card's settings. \"override_lact\" (test anyway) is switched off for this "
               "service: the administrator allows it with pkexec /usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 --i-accept-the-risk");

    if (w->reset) {   /* every step on its own, in this order; none is undone */
        p->reset = 1;
        add(p, BN_OP_UNLOCK, 0, 0);
        add(p, BN_OP_UNLOCK_MEM, 0, 0);
        if (g->nv_mem_off != BC_NONE) { add(p, BN_OP_MEM, 0, 0); p->want_mem = 0; }
        if (g->nv_core_off != BC_NONE) { add(p, BN_OP_CORE, 0, 0); p->want_core = 0; }
        if (g->cap_default_w != BC_NONE && g->cap_min_w != BC_NONE && g->cap_max_w != BC_NONE && g->cap_default_w >= g->cap_min_w &&
            g->cap_default_w <= g->cap_max_w) {
            /* NVML's own default exactly (milliwatts), not the rounded watts (3.0 phase 11 triple check) */
            add(p, BN_OP_POWER, g->cap_default_w, g->nv_default_mw > 0 && g->nv_default_mw <= 99999000LL ? (int)g->nv_default_mw : 0);
            p->want_power_w = g->cap_default_w;
        } else snprintf(p->note, sizeof p->note, "NVML does not report this card's default power limit, so the power limit was left as it is");
        return 0;
    }
    if (w->has_nvmem) {
        if (g->nv_mem_off == BC_NONE || !HAVE(g->nv_r_mem))
            REFUSE("no-range", "NVML does not report a memory clock offset and its range for this card (the driver may be older than the "
                   "clock offset calls), so SRS does not change it");
        if (w->nvmem_off_mhz < g->nv_r_mem[0] || w->nvmem_off_mhz > g->nv_r_mem[1])
            REFUSE("out-of-range", "memory clock offset %+d MHz is outside NVML's range for this card (%+d .. %+d MHz)", w->nvmem_off_mhz,
                   g->nv_r_mem[0], g->nv_r_mem[1]);
        if (w->nvmem_off_mhz > N.mem_ceiling)
            REFUSE("above-ceiling", "memory clock offset %+d MHz is above SRS's limit for NVIDIA cards (%+d MHz). Memory clocked too fast "
                   "often shows no error at first: it gets slower, or shows artefacts", w->nvmem_off_mhz, N.mem_ceiling);
        if (w->nvmem_off_mhz != g->nv_mem_off) { add(p, BN_OP_MEM, w->nvmem_off_mhz, 0); }
        p->want_mem = w->nvmem_off_mhz;
    }
    if (w->has_sclk) {
        if (g->nv_core_off == BC_NONE || !HAVE(g->nv_r_core))
            REFUSE("no-range", "NVML does not report a core clock offset and its range for this card (the driver may be older than the "
                   "clock offset calls), so SRS does not change it");
        if (w->sclk_off_mhz < g->nv_r_core[0] || w->sclk_off_mhz > g->nv_r_core[1])
            REFUSE("out-of-range", "core clock offset %+d MHz is outside NVML's range for this card (%+d .. %+d MHz)", w->sclk_off_mhz,
                   g->nv_r_core[0], g->nv_r_core[1]);
        if (w->sclk_off_mhz > N.core_ceiling)
            REFUSE("above-ceiling", "core clock offset %+d MHz is above SRS's ceiling for NVIDIA cards (%+d MHz). Higher offsets freeze and "
                   "reset cards", w->sclk_off_mhz, N.core_ceiling);
        if (w->sclk_off_mhz > N.core_cap && !w->past_suggested_cap)
            REFUSE("needs-confirmation", "core clock offset %+d MHz is above the suggested limit for NVIDIA cards (%+d MHz); offsets this "
                   "high have frozen and reset cards. The request must say the user confirmed it (\"past_suggested_cap\": true; the window "
                   "and the command line ask you to type the number)", w->sclk_off_mhz, N.core_cap);
        if (w->sclk_off_mhz != g->nv_core_off) add(p, BN_OP_CORE, w->sclk_off_mhz, 0);
        p->want_core = w->sclk_off_mhz;
    }
    if (w->has_lock) {
        if (g->nv_clk_min == BC_NONE || g->nv_clk_max == BC_NONE)
            REFUSE("no-range", "NVML does not list the graphics clocks this card supports, so SRS does not lock its clock");
        if (w->lock_min_mhz > w->lock_max_mhz)
            REFUSE("bad-request", "the lowest clock of the lock (%d MHz) is above its highest (%d MHz)", w->lock_min_mhz, w->lock_max_mhz);
        if (w->lock_min_mhz < g->nv_clk_min || w->lock_max_mhz > g->nv_clk_max)
            REFUSE("out-of-range", "a clock lock of %d .. %d MHz is outside the graphics clocks NVML lists for this card (%d .. %d MHz); SRS "
                   "never locks above the card's own highest clock", w->lock_min_mhz, w->lock_max_mhz, g->nv_clk_min, g->nv_clk_max);
        add(p, BN_OP_LOCK, w->lock_min_mhz, w->lock_max_mhz);   /* always: NVML cannot read a lock back, so "the same" is not known */
    }
    if (w->unlock) add(p, BN_OP_UNLOCK, 0, 0);
    if (w->has_power) {
        if (g->cap_w == BC_NONE || g->cap_min_w == BC_NONE || g->cap_max_w == BC_NONE)
            REFUSE("no-range", "NVML does not report the power limit and its range for this card, so SRS does not change it");
        if (g->cap_default_w == BC_NONE)
            REFUSE("no-range", "NVML does not report this card's default (factory) power limit, so SRS cannot tell whether %d W is above it "
                   "and does not change it", w->power_w);
        if (w->power_w < g->cap_min_w || w->power_w > g->cap_max_w)
            REFUSE("out-of-range", "power limit %d W is outside the card's range (%d .. %d W)", w->power_w, g->cap_min_w, g->cap_max_w);
        int mw = w->power_mw > 0 && w->power_mw / 1000 == w->power_w ? w->power_mw : 0;   /* (RTM fix p1-F21: exact milliwatts) */
        if (bn_above_factory(g, w->power_w) || (mw && g->nv_default_mw > 0 && mw > g->nv_default_mw))   /* (3.0 phase 11 triple check: against NVML's exact default, in milliwatts) */
            REFUSE("above-factory", "power limit %d W is above this card's factory limit (%d W). On NVIDIA cards SRS never sets a power limit "
                   "above factory in this version (it is untested on real NVIDIA cards); it only lowers the limit or puts it back",
                   w->power_w, g->cap_default_w);
        if (w->power_w != g->cap_w || w->rewrite || (mw && g->cap_uw >= 0 && mw != g->cap_uw / 1000)) add(p, BN_OP_POWER, w->power_w, mw);
        p->want_power_w = w->power_w;
    }
    return 0;
}

int bn_restore(const bc_card *now, const bc_card *before, const bp_limits *L, const bn_plan *p, bn_plan *r, char *skipped, size_t n)
{
    bp_want w;
    const char *code;
    char m[400];
    size_t sl = 0;
    int k, mem = 0, core = 0, pw = 0, lock = 0;
    bp_limits L2 = *L;
    memset(r, 0, sizeof *r);
    r->want_core = r->want_mem = r->want_power_w = BC_NONE;
    if (n) skipped[0] = 0;
    for (k = 0; k < p->n; k++) {
        if (p->op[k].op == BN_OP_MEM) mem = 1;
        if (p->op[k].op == BN_OP_CORE) core = 1;
        if (p->op[k].op == BN_OP_POWER) pw = 1;
        if (p->op[k].op == BN_OP_LOCK || p->op[k].op == BN_OP_UNLOCK) lock = 1;
    }
#define SKIP(...) do { if (sl < n) sl += (size_t)snprintf(skipped + sl, n - sl, "%s", sl ? ", " : ""); \
                       if (sl < n) sl += (size_t)snprintf(skipped + sl, n - sl, __VA_ARGS__); } while (0)
    L2.allow_lact_override = 1;
    /* each value on its own, through the same checks (the confirmation implied: it is the card's own earlier value) */
#define ONE(cond, setw, what, val) do { if (cond) { bp_want x; bn_plan q; memset(&x, 0, sizeof x); setw; x.override_lact = 1; \
        x.past_suggested_cap = 1; x.rewrite = 1; \
        if (bn_make(now, &L2, &x, 0, &q, &code, m, sizeof m)) SKIP("%s %+d (%s)", what, val, code); \
        else { int j; for (j = 0; j < q.n; j++) if (r->n < BN_MAX_OPS) r->op[r->n++] = q.op[j]; } } } while (0)
    memset(&w, 0, sizeof w);
    ONE(mem && before->nv_mem_off != BC_NONE, (x.has_nvmem = 1, x.nvmem_off_mhz = before->nv_mem_off), "memory clock offset", before->nv_mem_off);
    if (mem && before->nv_mem_off != BC_NONE) r->want_mem = before->nv_mem_off;
    ONE(core && before->nv_core_off != BC_NONE, (x.has_sclk = 1, x.sclk_off_mhz = before->nv_core_off), "core clock offset", before->nv_core_off);
    if (core && before->nv_core_off != BC_NONE) r->want_core = before->nv_core_off;
    if (lock) {
        if (before->nv_lock_min != BC_NONE && before->nv_lock_max != BC_NONE) {
            ONE(1, (x.has_lock = 1, x.lock_min_mhz = before->nv_lock_min, x.lock_max_mhz = before->nv_lock_max), "core clock lock from", before->nv_lock_min);
        } else if (r->n < BN_MAX_OPS) { r->op[r->n].op = BN_OP_UNLOCK; r->op[r->n].a = r->op[r->n].b = 0; r->n++; }
    }
    ONE(pw && before->cap_w != BC_NONE, (x.has_power = 1, x.power_w = before->cap_w,
                                         x.power_mw = before->cap_uw >= 0 && before->cap_uw / 1000000 == before->cap_w ? (int)(before->cap_uw / 1000) : 0),
        "power limit", before->cap_w);   /* (RTM fix p1-F21: exactly as it was, in milliwatts) */
    if (pw && before->cap_w != BC_NONE && r->n && r->op[r->n - 1].op == BN_OP_POWER) r->want_power_w = before->cap_w;
#undef ONE
#undef SKIP
    (void)w;
    return 0;
}
