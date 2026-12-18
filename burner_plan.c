/* burner_plan.c - SRS Burner: the checks and the write order for a change of an AMD card's settings (see
 * burner_plan.h). Pure: no I/O, no globals.
 *
 * Based on Tux Burner (Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek; both
 * GPL-3.0-or-later): tux-burnerd's check_range / floor / overvolt / clock ceiling and LACT gate, and the write order
 * of drivers/amdgpu/plan.py, ported to C; the changes are listed in burner_plan.h.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_plan.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SET_LIMIT_CMD "pkexec /usr/lib/srs/srs-burnerd --set-limit"

void bp_limits_default(bp_limits *L)
{
    memset(L, 0, sizeof *L);
    L->floor_mv = BP_DEFAULT_FLOOR_MV;
    L->ceiling_mhz = BP_DEFAULT_CEILING_MHZ;
    L->suggested_cap_mhz = BP_SUGGESTED_CAP_MHZ;
    L->suggested_floor_mv = BP_SUGGESTED_FLOOR_MV;
    snprintf(L->floor_source, sizeof L->floor_source, "default");
    snprintf(L->ceiling_source, sizeof L->ceiling_source, "default");
}

const char *const bp_limit_names[BP_LIM_N] = { "voltage-floor", "sclk-ceiling", "allow-lact-override" };

int bp_limit_loosens(int which, int value)
{
    return which == BP_LIM_FLOOR ? value < BP_DEFAULT_FLOOR_MV : which == BP_LIM_CEILING ? value > BP_DEFAULT_CEILING_MHZ :
           which == BP_LIM_LACT ? value == 1 : 0;
}

/* (3.0: moved here from srs_burnerd.c's --set-limit, the words unchanged, so the window shows the same text) */
/* (3.3) the floors' strong warning, one formatter: the heading and risk lines of the kind, then the shared lines (the noun
   "card" / "CPU" aside) and the way back. The GPU words are those 3.0 shipped, unchanged */
void bp_floor_warning(char *b, size_t n, int kind, int value, const char *limit_name, const char *program)
{
    size_t l;
    int cpu = kind == BP_FLOOR_CPU;
    if (!n) return;
    b[0] = 0;
    if (cpu)
        l = (size_t)snprintf(b, n, "MOVE THE CPU CURVE OPTIMIZER FLOOR TO %d?  (default %d)\n"
                   "You are removing a safety limit. With too little voltage a core becomes unstable: programs can crash, the PC can\n"
                   "restart, unsaved work can be lost, data being written during a crash can be damaged and results can be silently\n"
                   "wrong. A core that passes one test can still fail under another load.\n",
                   value, BP_CPU_FLOOR_DEFAULT);
    else
        l = (size_t)snprintf(b, n, "MOVE THE UNDERVOLT FLOOR TO %d mV?  (default %d mV)\n"
                   "You are removing a safety limit. With too little voltage the card becomes unstable: the screen can freeze,\n"
                   "programs and games can crash, the PC can restart, unsaved work can be lost and results can be silently\n"
                   "wrong. A card that clocks higher at the same power limit runs its power stages and cables just as hard.\n",
                   value, BP_DEFAULT_FLOOR_MV);
    if (l < n)
        snprintf(b + l, n - l, "Values beyond what the %s is rated for can damage it. Warranty: running the %s outside its factory\n"
                 "settings may not be covered. This is your decision and your responsibility.\n"
                 "To undo: pkexec %s --set-limit %s=default\n", cpu ? "CPU" : "card", cpu ? "CPU" : "card", program, limit_name);
}

int bp_floor_loosens(int kind, int value)
{
    return kind == BP_FLOOR_CPU ? value < BP_CPU_FLOOR_DEFAULT : value < BP_DEFAULT_FLOOR_MV;
}

void bp_limit_warning(char *b, size_t n, int which, int value, const char *program)
{
    size_t l;
    if (!n) return;
    b[0] = 0;
    if (which == BP_LIM_LACT)
        l = (size_t)snprintf(b, n, "ALLOW \"TEST ANYWAY\" WHILE LACT RUNS?  (default: not allowed)\n"
                   "With this, a request that says \"override_lact\": true may change a card while LACT controls it. LACT puts its\n"
                   "own values back at its next apply; until then the card runs values LACT does not know about, and the two\n"
                   "programs can fight over the card. The screen can freeze, the PC can restart, unsaved work can be lost.\n");
    else if (which == BP_LIM_FLOOR) {
        bp_floor_warning(b, n, BP_FLOOR_GPU, value, bp_limit_names[BP_LIM_FLOOR], program);   /* (3.3: the one formatter) */
        return;
    }
    else
        l = (size_t)snprintf(b, n, "MOVE THE CORE CLOCK CEILING TO %+d MHz?  (default %+d MHz)\n"
                   "You are removing a safety limit. Clock offsets this high freeze and reset cards; the PC can restart and\n"
                   "unsaved work can be lost. A higher clock draws more power and makes more heat.\n",
                   value, BP_DEFAULT_CEILING_MHZ);
    if (l < n)
        snprintf(b + l, n - l, "Values beyond what the card is rated for can damage it. Warranty: running the card outside its factory\n"
                 "settings may not be covered. This is your decision and your responsibility.\n"
                 "To undo: pkexec %s --set-limit %s=default\n", program, bp_limit_names[which >= 0 && which < BP_LIM_N ? which : 0]);
}

/* one whole number (an optional sign, digits, nothing else but blanks around it) */
static int whole(const char *s, long *v)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s || (*s != '-' && *s != '+' && (*s < '0' || *s > '9'))) return 0;
    errno = 0;
    *v = strtol(s, &e, 10);
    if (errno || e == s || (e == s + 1 && (*s == '-' || *s == '+'))) return 0;
    while (*e == ' ' || *e == '\t' || *e == '\r') e++;
    return !*e;
}

int bp_limits_parse(const char *text, bp_limits *L, char *why, size_t n)
{
    char line[200];
    const char *p = text;
    int seen_floor = 0, seen_ceil = 0, seen_lact = 0, no = 0;
    bp_limits_default(L);
    if (n) why[0] = 0;
    while (*p) {
        size_t l = strcspn(p, "\n");
        char *k, *eq, *v, *e;
        long x;
        no++;
        if (l >= sizeof line) { snprintf(why, n, "line %d of the limits file is too long", no); return -1; }
        memcpy(line, p, l);
        line[l] = 0;
        p += l + (p[l] == '\n');
        k = line;
        while (*k == ' ' || *k == '\t') k++;
        if (!*k || *k == '#' || *k == '\r') continue;
        if (!(eq = strchr(k, '='))) { snprintf(why, n, "line %d of the limits file is not \"name = value\"", no); return -1; }
        *eq = 0;
        v = eq + 1;
        for (e = eq; e > k && (e[-1] == ' ' || e[-1] == '\t'); e--) e[-1] = 0;
        if (!strcmp(k, "voltage_floor_mv")) {
            if (seen_floor++ || !whole(v, &x) || x > 0 || x < BP_LOWEST_FLOOR_MV) {
                snprintf(why, n, "voltage_floor_mv in the limits file must appear once and be a whole number of mV from %d to 0", BP_LOWEST_FLOOR_MV);
                return -1;
            }
            L->floor_mv = (int)x;
            snprintf(L->floor_source, sizeof L->floor_source, "file");
        } else if (!strcmp(k, "sclk_ceiling_mhz")) {
            if (seen_ceil++ || !whole(v, &x) || x < 0 || x > BP_HIGHEST_CEILING_MHZ) {
                snprintf(why, n, "sclk_ceiling_mhz in the limits file must appear once and be a whole number of MHz from 0 to %d", BP_HIGHEST_CEILING_MHZ);
                return -1;
            }
            L->ceiling_mhz = (int)x;
            snprintf(L->ceiling_source, sizeof L->ceiling_source, "file");
        } else if (!strcmp(k, "allow_lact_override")) {
            if (seen_lact++ || !whole(v, &x) || (x != 0 && x != 1)) {
                snprintf(why, n, "allow_lact_override in the limits file must appear once and be 0 or 1");
                return -1;
            }
            L->allow_lact_override = (int)x;
        } else {
            char shown[44];
            size_t i;
            for (i = 0; k[i] && i < 40; i++) shown[i] = k[i] >= 0x20 && k[i] < 0x7f ? k[i] : '?';
            shown[i] = 0;
            snprintf(why, n, "the limits file has a name srs-burnerd does not know (%s)", shown);
            return -1;
        }
    }
    /* the suggested cap is never above the ceiling */
    if (L->suggested_cap_mhz > L->ceiling_mhz) L->suggested_cap_mhz = L->ceiling_mhz;
    /* (3.0, the owner's decision "follow the moved floor") the deepest suggestion and start-up value follow a floor the
       administrator moved below its default: a search's suggestion (still with its safety margin) and a start-up profile may
       then go down to that floor, never past it. With the default floor (or a stricter one) it stays -110 mV, as before */
    if (L->floor_mv < L->suggested_floor_mv) L->suggested_floor_mv = L->floor_mv;
    return 0;
}

static void add(bp_plan *p, int file, const char *fmt, long long v1, long long v2, int nargs)
{
    if (p->n >= BP_MAX_WRITES) return;
    p->w[p->n].file = file;
    if (nargs == 0) snprintf(p->w[p->n].text, sizeof p->w[p->n].text, "%s", fmt);
    else if (nargs == 1) snprintf(p->w[p->n].text, sizeof p->w[p->n].text, fmt, v1);
    else snprintf(p->w[p->n].text, sizeof p->w[p->n].text, fmt, v1, v2);
    p->n++;
}

#define REFUSE(c, ...) do { *code = (c); snprintf(msg, n, __VA_ARGS__); return -1; } while (0)
#define HAVE(r) ((r)[0] != BC_NONE && (r)[1] != BC_NONE)

static const char *src_word(const char *s) { return !strcmp(s, "file") ? "set in /etc/srs-burner/limits.conf" : "the default"; }

int bp_make(const bc_card *g, const bp_limits *L, const bp_want *w, int lact_running, bp_plan *p,
            const char **code, char *msg, size_t n)
{
    int od_writes = 0;
    memset(p, 0, sizeof *p);
    p->want_vo = p->want_sclk = p->want_mclk = p->want_power_w = BC_NONE;
    *code = NULL;
    if (n) msg[0] = 0;
    if (w->has_nvmem || w->has_lock || w->unlock)   /* (3.0: the NVIDIA settings; burner_nvplan.c plans those) */
        REFUSE("not-supported", "the memory clock offset and the clock lock are NVIDIA settings; this card is %s (driver %s)", g->vendor,
               g->driver[0] ? g->driver : "none");
    if (!w->reset && !w->has_vo && !w->has_sclk && !w->has_mclk && !w->has_power)
        REFUSE("bad-request", "the request names no value to change");
    if (w->reset && (w->has_vo || w->has_sclk || w->has_mclk || w->has_power))
        REFUSE("bad-request", "back to factory settings takes no values");
    /* only what is clearly handled */
    if (strcmp(g->vendor, "amd") || strcmp(g->driver, "amdgpu"))
        REFUSE("not-supported", "SRS changes settings only on AMD cards with the amdgpu driver in this version; this card is %s (driver %s)",
               g->vendor, g->driver[0] ? g->driver : "none");
    if (g->asleep)
        REFUSE("asleep", "the card is asleep (powered down by the kernel to save energy), or the kernel does not say it is awake (its "
               "power/runtime_status is not \"active\" or cannot be read). SRS does not wake a card to change it; use the card (or read "
               "it with --wake) and try again");
    if (g->od == BC_OD_OLDER)
        REFUSE("not-supported", "this card has the older OverDrive table (clock and voltage points); SRS does not change it yet");
    if (g->od == BC_OD_UNREADABLE) REFUSE("not-supported", "the card's OverDrive table cannot be read");
    if (g->od != BC_OD_OFFSETS)
        REFUSE("not-supported", "this card has no OverDrive table SRS can change (OverDrive may be switched off in the driver: amdgpu.ppfeaturemask)");
    /* the LACT gate (Tux Burner phase 6): before any value is looked at. The override counts only when root allowed it */
    if (lact_running && !w->override_lact)
        REFUSE("lact-running", "LACT is running and controls this card's voltage, clock and power settings, so SRS leaves them alone. "
               "To try it anyway (a test only: LACT puts its own values back at its next apply), send the request again with "
               "\"override_lact\": true (the window asks \"Test anyway\"; the command line: --override-lact)%s",
               L->allow_lact_override ? "" : "; that answer must first be allowed by the administrator: Limits and LACT... on SRS's "
                                             "Try a setting page, or pkexec /usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 "
                                             "--i-accept-the-risk");
    if (lact_running && !L->allow_lact_override)
        REFUSE("lact-running", "LACT is running and controls this card's settings. \"override_lact\" (test anyway) is switched off for this "
               "service: the administrator allows it with Limits and LACT... on SRS's Try a setting page, or pkexec "
               "/usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 --i-accept-the-risk");

    if (w->reset) {
        /* the driver's own factory table, then the factory power limit last (a commit can reset it anyway) */
        add(p, BPF_OD, "r", 0, 0, 0);
        add(p, BPF_OD, "c", 0, 0, 0);
        p->commit = 1;
        if (g->vo_mv != BC_NONE) p->want_vo = 0;
        if (g->sclk_off_mhz != BC_NONE && HAVE(g->r_sclk)) p->want_sclk = 0;
        if (g->cap_default_w != BC_NONE && g->cap_w != BC_NONE && g->cap_min_w != BC_NONE && g->cap_max_w != BC_NONE &&
            g->cap_default_w >= g->cap_min_w && g->cap_default_w <= g->cap_max_w) {
            add(p, BPF_POWER, "%lld", (long long)g->cap_default_w * 1000000LL, 0, 1);
            p->want_power_w = g->cap_default_w;
        } else snprintf(p->note, sizeof p->note, "the power limit was left as it is: the driver does not report its factory value");
        return 0;
    }

    /* the checks, in the write order: memory clock, core clock, voltage, power */
    if (w->has_mclk) {
        if (g->mclk_max_mhz == BC_NONE || !HAVE(g->r_mclk))
            REFUSE("no-range", "the driver does not report a memory clock range for this card, so SRS does not change it");
        if (w->mclk_max_mhz < g->r_mclk[0] || w->mclk_max_mhz > g->r_mclk[1])
            REFUSE("out-of-range", "memory clock %d MHz is outside the driver's range for this card (%d .. %d MHz)", w->mclk_max_mhz, g->r_mclk[0], g->r_mclk[1]);
        /* amdgpu assigns the highest memory clock first and refuses it below the lowest only afterwards: the refused
           value would stay in its staged table (smu_v14_0_2_od_edit_dpm_table). So it is never sent */
        if (g->mclk_min_mhz == BC_NONE)
            REFUSE("no-range", "the driver does not show the card's lowest memory clock (the \"0:\" line under OD_MCLK), so SRS cannot tell "
                   "whether it would refuse %d MHz and does not change it", w->mclk_max_mhz);
        if (w->mclk_max_mhz < g->mclk_min_mhz)
            REFUSE("out-of-range", "memory clock %d MHz is below the card's lowest memory clock (%d MHz, the \"0:\" line under OD_MCLK). The "
                   "driver refuses a highest memory clock below the lowest one, but only after putting it into its staged table, so SRS "
                   "does not send it", w->mclk_max_mhz, g->mclk_min_mhz);
    }
    if (w->has_sclk) {
        if (!HAVE(g->r_sclk) || g->sclk_off_mhz == BC_NONE) {
            if (g->sclk_max_mhz != BC_NONE)
                REFUSE("not-supported", "this card (RDNA 3) has a highest core clock instead of a core clock offset; SRS does not change it yet");
            REFUSE("no-range", "the driver does not report a core clock offset range for this card, so SRS does not change it");
        }
        if (w->sclk_off_mhz < g->r_sclk[0] || w->sclk_off_mhz > g->r_sclk[1])
            REFUSE("out-of-range", "core clock offset %+d MHz is outside the driver's range for this card (%+d .. %+d MHz)", w->sclk_off_mhz, g->r_sclk[0], g->r_sclk[1]);
        if (w->sclk_off_mhz > L->ceiling_mhz)
            REFUSE("above-ceiling", "core clock offset %+d MHz is above SRS's clock ceiling (%+d MHz, %s). Higher offsets freeze and reset cards. "
                   "Moving the ceiling needs the administrator password and a strong warning: %s sclk-ceiling=MHZ --i-accept-the-risk",
                   w->sclk_off_mhz, L->ceiling_mhz, src_word(L->ceiling_source), SET_LIMIT_CMD);
        if (w->sclk_off_mhz > L->suggested_cap_mhz && !w->past_suggested_cap)
            REFUSE("needs-confirmation", "core clock offset %+d MHz is above the suggested limit (%+d MHz); offsets this high have frozen and "
                   "reset cards in testing. The request must say that the user confirmed it (typed the number): \"past_suggested_cap\": true",
                   w->sclk_off_mhz, L->suggested_cap_mhz);
    }
    if (w->has_vo) {
        if (g->vo_mv == BC_NONE || !HAVE(g->r_vo))
            REFUSE("no-range", "the driver does not report a voltage offset range for this card, so SRS does not change it");
        if (w->vo_mv < g->r_vo[0] || w->vo_mv > g->r_vo[1])
            REFUSE("out-of-range", "voltage offset %+d mV is outside the driver's range for this card (%+d .. %+d mV)", w->vo_mv, g->r_vo[0], g->r_vo[1]);
        if (w->vo_mv < L->floor_mv)
            REFUSE("below-floor", "voltage offset %d mV is below SRS's undervolt floor (%d mV, %s). Deeper undervolts make the card unstable: "
                   "the screen can freeze and the PC can reset. Moving the floor needs the administrator password and a strong warning: "
                   "%s voltage-floor=MV --i-accept-the-risk", w->vo_mv, L->floor_mv, src_word(L->floor_source), SET_LIMIT_CMD);
        if (w->vo_mv > 0)
            REFUSE("overvolt", "voltage offset %+d mV would raise the voltage (overvolt); SRS only lowers it (0 mV or less)", w->vo_mv);
    }
    if (w->has_power) {
        if (g->cap_w == BC_NONE || g->cap_min_w == BC_NONE || g->cap_max_w == BC_NONE)
            REFUSE("no-range", "the driver does not report the power limit and its range (power1_cap_min / power1_cap_max) for this card, so SRS does not change it");
        if (w->power_w < g->cap_min_w || w->power_w > g->cap_max_w)
            REFUSE("out-of-range", "power limit %d W is outside the card's range (%d .. %d W); the card's firmware allows no more and SRS offers no way past it",
                   w->power_w, g->cap_min_w, g->cap_max_w);
        if (g->cap_default_w == BC_NONE)
            REFUSE("no-range", "the driver does not report the card's factory power limit (power1_cap_default), so SRS cannot tell whether %d W is above it and does not change it", w->power_w);
        if (w->power_w > g->cap_default_w && !w->above_factory_power)
            REFUSE("needs-confirmation", "power limit %d W is above the factory limit (%d W). This can overheat or damage the graphics card, its power "
                   "cables and connectors, and the power supply. The request must say that the user confirmed it (typed the number): "
                   "\"above_factory_power\": true", w->power_w, g->cap_default_w);
    }

    /* the writes. Every OverDrive value asked for is staged and committed: the file shows the driver's STAGED table,
       so a value it shows may never have been committed. Only an equal power limit (the firmware's own value) is skipped.
       4.2.1 (drm/amd 5935, the head of burner_plan.h): the lines, then the power limit, then the commit */
    {
        int writes_power = w->has_power && (w->rewrite || w->power_w != g->cap_w), restage = 0, n_req;
        if (w->has_mclk) { add(p, BPF_OD, "m 1 %lld", w->mclk_max_mhz, 0, 1); od_writes++; p->want_mclk = w->mclk_max_mhz; }
        if (w->has_sclk) { add(p, BPF_OD, "s %lld", w->sclk_off_mhz, 0, 1); od_writes++; p->want_sclk = w->sclk_off_mhz; }
        if (w->has_vo) { add(p, BPF_OD, "vo %lld", w->vo_mv, 0, 1); od_writes++; p->want_vo = w->vo_mv; }
        n_req = od_writes;
        if (!w->no_recommit) {
            /* (Fable review of 4.2.1, finding 1) on the older kernels EVERY OverDrive upload - the commit as well as the
               power-limit write - resets each feature that was not staged since the last upload, so every plan that
               commits stages the table's other lines again, with or without a power limit */
            if (od_writes) restage = 1;
            else if (writes_power && ((g->vo_mv != BC_NONE && g->vo_mv) || (g->sclk_off_mhz != BC_NONE && g->sclk_off_mhz) ||
                                      g->mclk_max_mhz != BC_NONE))
                restage = 1;                              /* a power limit alone on a card with OverDrive lines: the re-commit */
        }
        if (restage) {   /* the table's other lines at the values it shows - only when every one is inside SRS's limits */
            bp_plan t = *p;
            bp_carry kc[BP_MAX_CARRY];
            int k, nk = 0;
            char bad[600];
            if (bp_carried(g, L, &t, 0, &nk, kc, bad, sizeof bad)) restage = 0;
            p->restage_at = p->n;
            for (k = 0; restage && k < nk; k++) {
                if (!strcmp(kc[k].key, "mclk_max_mhz") && p->want_mclk == BC_NONE) { add(p, BPF_OD, "m 1 %lld", kc[k].value, 0, 1); p->want_mclk = kc[k].value; p->restaged++; }
                else if (!strcmp(kc[k].key, "sclk_offset_mhz") && p->want_sclk == BC_NONE) { add(p, BPF_OD, "s %lld", kc[k].value, 0, 1); p->want_sclk = kc[k].value; p->restaged++; }
                else if (!strcmp(kc[k].key, "voltage_offset_mv") && p->want_vo == BC_NONE) { add(p, BPF_OD, "vo %lld", kc[k].value, 0, 1); p->want_vo = kc[k].value; p->restaged++; }
            }
            if (!p->restaged && !n_req) restage = 0;   /* (a power limit alone and nothing to stage again: no commit) */
            od_writes = n_req + p->restaged;
        }
        if (writes_power) { add(p, BPF_POWER, "%lld", (long long)w->power_w * 1000000LL, 0, 1); p->want_power_w = w->power_w; }
        if (od_writes) { add(p, BPF_OD, "c", 0, 0, 0); p->commit = 1; }
    }
    /* the commit sends the driver's whole table: every value the request does not set must be inside the limits too */
    if (p->commit) {
        char bad[600];
        if (bp_carried(g, L, p, 0, &p->nc, p->carry, bad, sizeof bad)) {
            p->n = p->nc = 0;
            REFUSE("foreign-value", "the card's OverDrive table holds a value this request does not set and that is outside SRS's limits: %s. "
                   "A commit sends the driver's whole table to the card, so SRS does not commit it, and every voltage or clock change needs "
                   "a commit. Set that value inside the limits in the same request, or put the card back to factory settings (another "
                   "program, LACT for example, may have set it); while it is there a power-limit change is refused too", bad);
        }
    } else if (p->n && !w->rewrite) {
        /* RTM review M30 / L46 (the owner's decision of 2026-11-28): a power limit alone is refused too while the table shows
           a value outside SRS's limits - on some kernels a power-limit write may send the staged table. Here, so that every
           planner (the service, "burner plan", the window's and the profiles' pre-checks) says the same; not for the
           service's own write-backs (rewrite: power_back, bp_restore) */
        bp_plan none;
        int k = 0;
        char bad[600];
        memset(&none, 0, sizeof none);
        none.want_vo = none.want_sclk = none.want_mclk = none.want_power_w = BC_NONE;
        if (bp_carried(g, L, &none, 0, &k, NULL, bad, sizeof bad)) {
            p->n = p->nc = 0;
            REFUSE("foreign-value", "the card's OverDrive table shows a value outside SRS's limits: %s. On some kernels a power-limit write may also send the "
                   "driver's staged (not yet committed) values to the card (Linux 7.4 does not; other kernels were not checked), and SRS "
                   "cannot tell a value another program only staged from one the card already runs, so it does not change the power limit "
                   "while such a value is there. Bring that value inside SRS's limits in the program that set it (LACT, for example), or "
                   "reset it there, or use Go back to factory settings, first. Nothing was changed", bad);
        }
    }
    if (!p->n) snprintf(p->note, sizeof p->note, "the card already has this power limit; nothing is written");
    else if (p->want_power_w != BC_NONE && g->cap_default_w != BC_NONE && p->want_power_w > g->cap_default_w)
        snprintf(p->note, sizeof p->note, "above the factory limit SMU 14 keeps the power limit in whole percent of the firmware's own limit "
                                          "(often the factory limit), so it may read up to %d W less", p->want_power_w / 100 + 1);
    if (p->n && p->restaged) {
        size_t l = strlen(p->note);
        if (p->want_power_w != BC_NONE)
            snprintf(p->note + l, sizeof p->note - l, "%sthe card's other OverDrive values were staged again as they are and the power limit "
                     "written before the commit, so the card keeps its other values: on Linux before 7.3.9 a commit or a power-limit "
                     "change could silently put a value that was not staged with it back to factory while the file still showed it. "
                     "These values are the ones the file shows as staged, so one that another program staged and did not commit "
                     "goes to the card with this commit too", l ? "; " : "");
        else
            snprintf(p->note + l, sizeof p->note - l, "%sthe card's other OverDrive values were staged again as they are before the commit, "
                     "so the card keeps its other values: on Linux before 7.3.9 a commit could silently put a value that was not "
                     "staged with it back to factory while the file still showed it", l ? "; " : "");
    }
    return 0;
}

#define CARRY_MAX_WHY 4
int bp_carried(const bc_card *t, const bp_limits *L, const bp_plan *p, int staged, int *nc, bp_carry *out, char *why, size_t n)
{
    size_t o = 0;
    int bad = 0, k = 0;
    if (n) why[0] = 0;
    *nc = 0;
#define BAD(...) do { bad++; if (o < n) o += (size_t)snprintf(why + o, n - o, "%s", o ? "; " : ""); \
                      if (o < n) o += (size_t)snprintf(why + o, n - o, __VA_ARGS__); } while (0)
#define KEEP(k_, what_, unit_, v_, sg_) do { if (k < BP_MAX_CARRY) { if (out) { out[k].key = k_; out[k].what = what_; out[k].unit = unit_; \
                      out[k].value = v_; out[k].sign = sg_; } k++; } } while (0)
#define INR(v, r) (HAVE(r) && (v) >= (r)[0] && (v) <= (r)[1])
    /* SRS's own values: right before the commit they must show as staged */
    if (staged) {
        /* (RTM review L41: a line that is gone from the table is said as such, never as -2147483648) */
        if (p->want_mclk != BC_NONE && t->mclk_max_mhz != p->want_mclk) {
            if (t->mclk_max_mhz == BC_NONE) BAD("the memory clock line is gone from the table, SRS staged %d MHz (another program changed the table)", p->want_mclk);
            else BAD("the memory clock reads %d MHz, SRS staged %d MHz (another program changed the table)", t->mclk_max_mhz, p->want_mclk);
        }
        if (p->want_sclk != BC_NONE && t->sclk_off_mhz != p->want_sclk) {
            if (t->sclk_off_mhz == BC_NONE) BAD("the core clock offset line is gone from the table, SRS staged %+d MHz (another program changed the table)", p->want_sclk);
            else BAD("the core clock offset reads %+d MHz, SRS staged %+d MHz (another program changed the table)", t->sclk_off_mhz, p->want_sclk);
        }
        if (p->want_vo != BC_NONE && t->vo_mv != p->want_vo) {
            if (t->vo_mv == BC_NONE) BAD("the voltage offset line is gone from the table, SRS staged %+d mV (another program changed the table)", p->want_vo);
            else BAD("the voltage offset reads %+d mV, SRS staged %+d mV (another program changed the table)", t->vo_mv, p->want_vo);
        }
    }
    if (p->want_vo == BC_NONE && t->vo_mv != BC_NONE) {
        if (!HAVE(t->r_vo)) BAD("voltage offset %+d mV (the driver reports no range for it)", t->vo_mv);
        else if (!INR(t->vo_mv, t->r_vo)) BAD("voltage offset %+d mV (outside the driver's range %+d .. %+d mV)", t->vo_mv, t->r_vo[0], t->r_vo[1]);
        else if (t->vo_mv < L->floor_mv) BAD("voltage offset %d mV (below SRS's undervolt floor of %d mV)", t->vo_mv, L->floor_mv);
        else if (t->vo_mv > 0) BAD("voltage offset %+d mV (a positive offset: overvolt)", t->vo_mv);
        else KEEP("voltage_offset_mv", "voltage offset", "mV", t->vo_mv, 1);
    }
    if (p->want_sclk == BC_NONE && t->sclk_off_mhz != BC_NONE) {
        if (!HAVE(t->r_sclk)) BAD("core clock offset %+d MHz (the driver reports no range for it)", t->sclk_off_mhz);
        else if (!INR(t->sclk_off_mhz, t->r_sclk)) BAD("core clock offset %+d MHz (outside the driver's range %+d .. %+d MHz)", t->sclk_off_mhz, t->r_sclk[0], t->r_sclk[1]);
        else if (t->sclk_off_mhz > L->ceiling_mhz) BAD("core clock offset %+d MHz (above SRS's clock ceiling of %+d MHz)", t->sclk_off_mhz, L->ceiling_mhz);
        else KEEP("sclk_offset_mhz", "core clock offset", "MHz", t->sclk_off_mhz, 1);
    }
    {   /* the memory clock: the highest (unless the plan sets it) and the lowest (SRS never sets it) */
        int hi = p->want_mclk != BC_NONE ? p->want_mclk : t->mclk_max_mhz;
        if (p->want_mclk == BC_NONE && t->mclk_max_mhz != BC_NONE) {
            if (!INR(t->mclk_max_mhz, t->r_mclk)) BAD("memory clock (highest) %d MHz (outside the driver's range, or no range reported)", t->mclk_max_mhz);
            else KEEP("mclk_max_mhz", "memory clock (highest)", "MHz", t->mclk_max_mhz, 0);
        }
        if (t->mclk_min_mhz != BC_NONE) {
            if (!INR(t->mclk_min_mhz, t->r_mclk)) BAD("memory clock (lowest) %d MHz (outside the driver's range, or no range reported)", t->mclk_min_mhz);
            else if (hi != BC_NONE && t->mclk_min_mhz > hi) BAD("memory clock (lowest) %d MHz (above the highest, %d MHz)", t->mclk_min_mhz, hi);
            else KEEP("mclk_min_mhz", "memory clock (lowest)", "MHz", t->mclk_min_mhz, 0);
        }
    }
    /* RDNA 3: the lowest and highest core clock (SRS never sets them) */
    if (t->sclk_max_mhz != BC_NONE) {
        if (!INR(t->sclk_max_mhz, t->r_sclk_abs)) BAD("core clock (highest) %d MHz (outside the driver's range, or no range reported)", t->sclk_max_mhz);
        else KEEP("sclk_max_mhz", "core clock (highest)", "MHz", t->sclk_max_mhz, 0);
    }
    if (t->sclk_min_mhz != BC_NONE) {
        if (!INR(t->sclk_min_mhz, t->r_sclk_abs)) BAD("core clock (lowest) %d MHz (outside the driver's range, or no range reported)", t->sclk_min_mhz);
        else if (t->sclk_max_mhz != BC_NONE && t->sclk_min_mhz > t->sclk_max_mhz) BAD("core clock (lowest) %d MHz (above the highest, %d MHz)", t->sclk_min_mhz, t->sclk_max_mhz);
        else KEEP("sclk_min_mhz", "core clock (lowest)", "MHz", t->sclk_min_mhz, 0);
    }
#undef BAD
#undef KEEP
#undef INR
    *nc = bad ? 0 : k;
    return bad ? -1 : 0;
}

void bp_carry_text(const bp_carry *c, int nc, char *b, size_t n)
{
    size_t o = 0;
    int i;
    if (n) b[0] = 0;
    for (i = 0; i < nc && o < n; i++)
        o += (size_t)snprintf(b + o, n - o, c[i].sign ? "%s%s %+d %s" : "%s%s %d %s", i ? ", " : "", c[i].what, c[i].value, c[i].unit);
}

int bp_power_ok(int want, int got, int default_w, int max_w)
{
    if (got == BC_NONE || want == BC_NONE) return 0;
    if (got == want) return 1;
    if (default_w == BC_NONE || want <= default_w || got > want || got < default_w || (max_w != BC_NONE && got > max_w)) return 0;
    /* above the message limit M the card keeps M * floor(want * 100 / M) / 100 W (whole watts): less than one step
       (M / 100, plus a watt of rounding) below want, and never below M, so M / 100 <= got / 100 */
    return 100LL * (want - got) < (long long)got + 100;
}

/* (4.2.1: a line the plan only staged again counts as one of its values here too - put back at the same value, so the
   put-back ends with a commit and the card's state is known again, as when the commit came before the power limit) */
int bp_restore(const bc_card *now, const bc_card *before, const bp_limits *L, const bp_plan *p, bp_plan *r,
               char *skipped, size_t n)
{
    bp_want w;
    const char *code;
    char msg[400];
    size_t o = 0;
    int i;
    memset(&w, 0, sizeof w);
    memset(r, 0, sizeof *r);
    r->want_vo = r->want_sclk = r->want_mclk = r->want_power_w = BC_NONE;
    if (n) skipped[0] = 0;
    w.override_lact = w.past_suggested_cap = w.above_factory_power = w.rewrite = 1;   /* the service's own follow-up */
#define SKIP(what) do { if (o < n) o += (size_t)snprintf(skipped + o, n - o, "%s%s", o ? ", " : "", what); } while (0)
    if (p->want_mclk != BC_NONE) {
        if (before->mclk_max_mhz == BC_NONE) SKIP("memory clock (not known before)");
        else if (now->mclk_min_mhz != BC_NONE && before->mclk_max_mhz < now->mclk_min_mhz) SKIP("memory clock (its earlier value is below the card's lowest memory clock now)");
        else if (HAVE(now->r_mclk) && before->mclk_max_mhz >= now->r_mclk[0] && before->mclk_max_mhz <= now->r_mclk[1]) { w.has_mclk = 1; w.mclk_max_mhz = before->mclk_max_mhz; }
        else SKIP("memory clock (its earlier value is outside the driver's range)");
    }
    if (p->want_sclk != BC_NONE) {
        if (before->sclk_off_mhz == BC_NONE) SKIP("core clock offset (not known before)");
        else if (HAVE(now->r_sclk) && before->sclk_off_mhz >= now->r_sclk[0] && before->sclk_off_mhz <= now->r_sclk[1] &&
                 before->sclk_off_mhz <= L->ceiling_mhz) { w.has_sclk = 1; w.sclk_off_mhz = before->sclk_off_mhz; }
        else SKIP("core clock offset (its earlier value is outside the limits)");
    }
    if (p->want_vo != BC_NONE) {
        if (before->vo_mv == BC_NONE) SKIP("voltage offset (not known before)");
        else if (HAVE(now->r_vo) && before->vo_mv >= now->r_vo[0] && before->vo_mv <= now->r_vo[1] && before->vo_mv >= L->floor_mv &&
                 before->vo_mv <= 0) { w.has_vo = 1; w.vo_mv = before->vo_mv; }
        else SKIP("voltage offset (its earlier value is outside the limits, for example below the undervolt floor)");
    }
    if (p->want_power_w != BC_NONE && now->cap_w != before->cap_w) {   /* (the power limit reads the firmware: equal = untouched) */
        if (before->cap_w == BC_NONE) SKIP("power limit (not known before)");
        else if (now->cap_min_w != BC_NONE && now->cap_max_w != BC_NONE && before->cap_w >= now->cap_min_w && before->cap_w <= now->cap_max_w) {
            w.has_power = 1; w.power_w = before->cap_w;
        } else SKIP("power limit (its earlier value is outside the card's range)");
    }
#undef SKIP
    if (!w.has_mclk && !w.has_sclk && !w.has_vo && !w.has_power) return 0;
    if (bp_make(now, L, &w, 0, r, &code, msg, sizeof msg)) {
        if (o < n) snprintf(skipped + o, n - o, "%sall (%s)", o ? ", " : "", msg);
        r->n = 0;
        return -1;
    }
    /* the power limit exactly as it was (it need not be whole watts) */
    for (i = 0; i < r->n; i++)
        if (r->w[i].file == BPF_POWER && before->cap_uw >= 0 && (before->cap_uw + 500000) / 1000000 == before->cap_w)
            snprintf(r->w[i].text, sizeof r->w[i].text, "%lld", before->cap_uw);
    return 0;
}

/* the value lines of a fan file (between its heading and OD_RANGE), on one line: "0: 25C 15%, 1: 45C 30%" */
static void fan_value(const char *t, char *b, size_t n)
{
    size_t o = 0;
    int first = 1;
    if (n) b[0] = 0;
    t += strcspn(t, "\n");                       /* the heading ("FAN_MINIMUM_PWM:") */
    while (*t == '\n') t++;
    while (*t && strncmp(t, "OD_RANGE", 8) && o + 1 < n) {
        size_t l = strcspn(t, "\n"), i;
        if (l) {
            if (!first && o + 2 < n) { b[o++] = ','; b[o++] = ' '; }
            for (i = 0; i < l && o + 1 < n; i++) b[o++] = t[i] >= 0x20 && t[i] < 0x7f ? t[i] : '?';
            first = 0;
        }
        t += l;
        while (*t == '\n') t++;
    }
    if (n) b[o < n ? o : n - 1] = 0;
}

int bp_fan_changed(const bc_fan *was, const bc_fan *now, char *why, size_t n)
{
    size_t o = 0;
    int k, bad = 0;
    if (n) why[0] = 0;
    for (k = 0; k < BC_FAN_FILES; k++) {
        char a[120], b[120], one[300];
        if (was->state[k] == 1 && now->state[k] == 1 && !strcmp(was->text[k], now->text[k])) continue;
        if (was->state[k] == 0 && now->state[k] == 0) continue;
        bad++;
        if (now->state[k] == -1) snprintf(one, sizeof one, "%s (cannot be read, so SRS cannot tell whether it changed)", bc_fan_names[k]);
        else if (was->state[k] == -1) snprintf(one, sizeof one, "%s (it could not be read at the start)", bc_fan_names[k]);
        else if (now->state[k] == 0) snprintf(one, sizeof one, "%s (gone since the start)", bc_fan_names[k]);
        else if (was->state[k] == 0) snprintf(one, sizeof one, "%s (appeared since the start)", bc_fan_names[k]);
        else {
            fan_value(was->text[k], a, sizeof a);
            fan_value(now->text[k], b, sizeof b);
            if (strcmp(a, b)) snprintf(one, sizeof one, "%s (was %s, now %s)", bc_fan_names[k], a, b);
            else snprintf(one, sizeof one, "%s (its text changed)", bc_fan_names[k]);
        }
        if (o < n) o += (size_t)snprintf(why + o, n - o, "%s%s", o ? "; " : "", one);
    }
    return bad;
}
