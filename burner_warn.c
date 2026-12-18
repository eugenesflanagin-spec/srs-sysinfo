/* burner_warn.c - SRS Burner's per-change warnings and its refusals in plain words (see burner_warn.h; design 4.4).
 * Every warning has the four parts the owner asked for: what can be damaged, warranty, whose responsibility, how to undo.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_warn.h"
#include "burner_agree.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UNDO "To undo: \"Go back to how it was\" or \"Go back to factory settings\" on this tab, or sysreport-search burner " \
             "restore start / restore stock, or switch the PC fully off and on - the card then starts at factory settings, " \
             "unless you chose a start-up profile (it is applied again after login) or another program such as LACT " \
             "applies its own."
/* (3.0 phase 11 triple check) an NVIDIA card has no start-up profile in this version, and its factory start is hedged */
#define NV_UNDO "To undo: \"Go back to how it was\" or \"Go back to factory settings\" on this tab, or sysreport-search burner " \
                "restore start / restore stock, or switch the PC fully off and on - the card then starts at factory settings (as " \
                "NVIDIA's driver documents it; not checked on a real card), unless another program such as LACT or nvidia-settings " \
                "applies its own."
#define WARRANTY "Warranty: running the card outside its factory settings is at your own risk; the maker of your card may " \
                 "refuse warranty for damage caused by it."
#define YOURS "This is your decision and your responsibility. SRS is free software with no warranty (GNU GPL version 3, " \
              "sections 15 and 16)."

/* the sub-line of a value the card's file already shows: it is sent anyway (bw_build) */
#define AGAIN "the card's file shows it already, but that is the driver's STAGED value, perhaps never committed: it is sent and " \
              "committed again"

static int lim(int v, int dflt) { return v == GTN_NONE ? dflt : v; }

void bw_drop_equal_power(const gtune_gpu *g, bp_want *w)
{
    if (w->has_power && g->cap_w != GTN_NONE && w->power_w == g->cap_w) w->has_power = 0;
}

static bw_item *next(bw_list *l)
{
    bw_item *it;
    if (l->n >= BW_MAX) return NULL;
    it = &l->it[l->n++];
    memset(it, 0, sizeof *it);
    return it;
}

/* (3.0 RTM, owner F7) the words about LACT, ONE text for Try a setting's "Test anyway" and the search pages' "Test anyway
   while LACT runs" (no copy drift): allowed = the administrator allows the test; search = the words of a search page (the
   tick's name, one search, where Limits and LACT... is) */
#define BW_LACT_TEST "LACT is running and controls this card. This is a test only: LACT puts its own values back at its next apply."
void bw_lact_words(int allowed, int search, char *out, size_t n)
{
    if (allowed && search)
        snprintf(out, n, BW_LACT_TEST " Tick \"Test anyway while LACT runs\" to start the search with it. It counts for this one "
                 "search and is never remembered.");
    else if (allowed)
        snprintf(out, n, BW_LACT_TEST " Tick \"Test anyway\" to go ahead. It counts for this one change and is never remembered.");
    else
        snprintf(out, n, "LACT is running and controls this card, so SRS's GPU service refuses every change while it "
                 "runs%s. A test while LACT runs (\"Test anyway\") is switched off for this service. The administrator can allow it "
                 "(strong warning, password) with Limits and LACT... on %s (Allow testing while LACT runs), or in a terminal: "
                 "pkexec /usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 --i-accept-the-risk. Or quit LACT's service first.",
                 search ? ", and a search does not start" : "", search ? "the Try a setting page" : "this page");
}

static void lact_part(const gtune_gpu *g, int lact_running, bw_list *l)
{
    l->lact_running = lact_running;
    l->lact_allowed = g->svc_allow_lact;
    if (!lact_running) return;
    bw_lact_words(g->svc_allow_lact, 0, l->lact, sizeof l->lact);
}

/* (3.0) the last line of every NVIDIA warning */
#define NV_UNTESTED "NVIDIA support in SRS is UNTESTED on real cards: no NVIDIA card was ever used to build or test it. Please report " \
                    "what you see. This value has not been checked on your card."

/* 3.0: an NVIDIA card's warnings (core and memory clock offsets, the power limit - never above factory -, the clock lock).
   The same four parts as the AMD ones: what can go wrong and be damaged, warranty, your responsibility, how to undo */
static int nv_build(const gtune_gpu *g, const bp_want *w, int lact_running, bw_list *l)
{
    bw_item *it;
    char single[60] = "";
    int cap = lim(g->nv_core_cap, 150);
    if (w->has_nvmem && (it = next(l))) {
        snprintf(it->key, sizeof it->key, "memory");
        snprintf(it->title, sizeof it->title, "Change the memory clock offset to %+d MHz?", w->nvmem_off_mhz);
        if (g->nv_mem != GTN_NONE) snprintf(it->sub, sizeof it->sub, "(memory clock offset %+d MHz; now %+d MHz)", w->nvmem_off_mhz, g->nv_mem);
        snprintf(it->body, sizeof it->body,
                 "- What can go wrong: video memory that runs too fast often shows no error at all - it gets SLOWER, because it "
                 "re-sends data it got wrong. It can also show wrong colours or dots on the screen (artefacts), crash programs "
                 "and games, freeze the screen or restart the PC, and unsaved work can be lost.\n"
                 "- Damage: a faster memory clock makes the card draw more power and run hotter, which can overheat or damage "
                 "the graphics card.\n- %s\n- %s\n- %s", WARRANTY, YOURS, NV_UNDO);
        snprintf(it->foot, sizeof it->foot, NV_UNTESTED);
        snprintf(single, sizeof single, "%+d MHz", w->nvmem_off_mhz);
    }
    if (w->has_sclk && (it = next(l))) {
        snprintf(it->key, sizeof it->key, "clock");
        if (w->sclk_off_mhz > cap) {
            snprintf(it->title, sizeof it->title, "%+d MHz is above the suggested limit for NVIDIA cards (%+d MHz).", w->sclk_off_mhz, cap);
            snprintf(it->typed, sizeof it->typed, "%d", w->sclk_off_mhz);
            snprintf(it->typed_ask, sizeof it->typed_ask, "This is above the suggested limit. Type %d to confirm:", w->sclk_off_mhz);
            it->danger = 1;
            l->past_cap = 1;
        } else snprintf(it->title, sizeof it->title, "Change the core clock offset to %+d MHz?", w->sclk_off_mhz);
        if (g->nv_core != GTN_NONE) snprintf(it->sub, sizeof it->sub, "(core clock offset %+d MHz; now %+d MHz)", w->sclk_off_mhz, g->nv_core);
        snprintf(it->body, sizeof it->body,
                 "%s- What can go wrong: a higher clock can make the card unstable. The screen can freeze, programs and games can "
                 "crash, the PC can restart, unsaved work can be lost, and results can be silently wrong.\n"
                 "- Damage: a faster clock makes the card draw more power and run hotter, which can lead to overheating or "
                 "damage of the graphics card or its power cables.\n- %s\n- %s\n- %s",
                 w->sclk_off_mhz > cap ? "Clock offsets this high have frozen and reset cards.\n\n" : "", WARRANTY, YOURS, NV_UNDO);
        snprintf(it->foot, sizeof it->foot, NV_UNTESTED);
        snprintf(single, sizeof single, "%+d MHz", w->sclk_off_mhz);
    }
    if ((w->has_lock || w->unlock) && (it = next(l))) {
        snprintf(it->key, sizeof it->key, "lock");
        if (w->unlock) {
            snprintf(it->title, sizeof it->title, "Remove the core clock lock?");
            snprintf(it->body, sizeof it->body,
                     "The card's own clock control comes back (NVIDIA's reset of the locked clocks). This direction is safe. It also "
                     "removes a lock another program set: NVML cannot tell whose lock it is.\n\n%s", NV_UNDO);
            snprintf(single, sizeof single, "(remove the lock)");
        } else {
            snprintf(it->title, sizeof it->title, "Lock the core clock between %d and %d MHz?", w->lock_min_mhz, w->lock_max_mhz);
            if (g->nv_clk[0] != GTN_NONE) snprintf(it->sub, sizeof it->sub, "(the card supports %d .. %d MHz)", g->nv_clk[0], g->nv_clk[1]);
            snprintf(it->body, sizeof it->body,
                     "The card keeps its core clock inside these two numbers. A lowest clock near the top holds the card at a high "
                     "clock even when it has little to do: it draws more power and runs hotter at idle. A highest clock below the "
                     "card's own top makes it slower and cooler (that direction is safe). SRS never locks above the card's own "
                     "highest clock.\n"
                     "- What can go wrong: a card held at a high clock can be less stable, and programs can crash.\n"
                     "- Damage: more heat and power over a long time can wear the card and its power stages.\n- %s\n- %s\n"
                     "- To undo: \"Remove the lock\", \"Go back to how it was\" or \"Go back to factory settings\" (each removes it), or "
                     "switch the PC fully off and on.\n\nNVML cannot read a clock lock back: SRS shows the lock it set itself.", WARRANTY, YOURS);
            snprintf(single, sizeof single, "%d .. %d MHz", w->lock_min_mhz, w->lock_max_mhz);
        }
        snprintf(it->foot, sizeof it->foot, NV_UNTESTED);
    }
    if (w->has_power && (it = next(l))) {
        int fac = g->cap_default_w, raise = g->cap_w == GTN_NONE || w->power_w > g->cap_w;
        snprintf(it->key, sizeof it->key, "power");
        snprintf(it->title, sizeof it->title, "%s the power limit to %d W?", raise ? "Raise" : "Lower", w->power_w);
        if (fac != GTN_NONE && g->cap_w != GTN_NONE) snprintf(it->sub, sizeof it->sub, "(factory %d W; now %d W)", fac, g->cap_w);
        else if (fac != GTN_NONE) snprintf(it->sub, sizeof it->sub, "(factory %d W; now not reported)", fac);   /* (RTM review L35) */
        if (raise)
            snprintf(it->body, sizeof it->body,
                     "The card will be allowed to draw more power than now and will run hotter, up to its factory limit. On NVIDIA "
                     "cards SRS never sets a power limit above factory.\n"
                     "- This can overheat or damage the graphics card, its power cables and connectors, and the power supply, if "
                     "they are not fit for the card's factory power. A PCIe 8-pin (6+2) cable is rated for 150 W, the slot for 75 W, "
                     "a 12V-2x6 cable for 600 W. Each plug should have its own cable from the power supply, fully pushed in.\n"
                     "- %s\n- %s\n- %s", WARRANTY, YOURS, NV_UNDO);
        else
            snprintf(it->body, sizeof it->body, "The card will be slower and cooler. This direction is safe.\n\nTo undo: \"Go back to how it was\" or "
                     "\"Go back to factory settings\" on this tab, or sysreport-search burner restore stock.");
        if (fac != GTN_NONE && w->power_w > fac) it->danger = 1;   /* (the service refuses it anyway: above-factory) */
        snprintf(it->foot, sizeof it->foot, NV_UNTESTED);
        snprintf(single, sizeof single, "%d W", w->power_w);
    }
    lact_part(g, lact_running, l);
    if (l->n == 1) snprintf(l->apply, sizeof l->apply, "Apply %s", single);
    else if (l->n > 1) snprintf(l->apply, sizeof l->apply, "Apply %d changes", l->n);
    return l->n;
}

const char *bw_undervolt_readback(void)
{
    return "The voltage offset above is what the driver's file shows. Reading it back cannot prove that the card runs it: on Linux "
           "before 7.3.9 a power-limit change after the undervolt could drop it silently while the file still showed it. SRS writes "
           "in the order that keeps it; only a measurement under load proves it (Find a safe undervolt compares the card's voltage "
           "with and without the offset).";
}

const char *bw_above_factory_risk(void)
{
    return "- This can overheat or damage the graphics card, its power cables and connectors, and the power supply. A "
           "PCIe 8-pin (6+2) cable is rated for 150 W, the slot for 75 W, a 12V-2x6 cable for 600 W: a card with two "
           "8-pin plugs has 2 x 150 + 75 = 375 W in all. Count the cables on your card. Each plug should have its own "
           "cable from the power supply, fully pushed in.\n"
           "- Warranty: damage from running above the factory limit may not be covered.\n"
           "- This is your decision and your responsibility. SRS cannot know what your cables, power supply and "
           "cooling can take.";
}

int bw_startup_floor(const gtune_gpu *g)
{
    int s = lim(g->svc_suggest_floor_mv, BP_SUGGESTED_FLOOR_MV);
    if (g->svc_suggest_floor_mv != GTN_NONE && g->svc_floor_mv != GTN_NONE && s < g->svc_floor_mv) s = g->svc_floor_mv;
    if (g->svc_suggest_floor_mv != GTN_NONE && g->svc_floor_mv == GTN_NONE) s = BP_SUGGESTED_FLOOR_MV;   /* (no floor: no deeper word) */
    return s;
}

int bw_startup_blocks(const gtune_gpu *g, const bp_want *w, const bw_item *it)
{
    if (it->typed[0]) return 1;
    if (!it->tick[0]) return 0;
    return !(!strcmp(it->key, "voltage") && w->has_vo && w->vo_mv >= bw_startup_floor(g));
}

int bw_build(const gtune_gpu *g, const bp_want *w, int lact_running, bw_list *l)
{
    bw_item *it;
    char single[60] = "";
    /* (3.0, "follow the moved floor": the service's suggested floor follows a floor the administrator moved deeper; the tick
       of a value below -110 mV stays: a deeper value is still deeper than SRS suggests by default) */
    int sfloor = lim(g->svc_suggest_floor_mv, BP_SUGGESTED_FLOOR_MV);
    if (sfloor < BP_SUGGESTED_FLOOR_MV) sfloor = BP_SUGGESTED_FLOOR_MV;
    int cap = lim(g->svc_suggest_cap_mhz, BP_SUGGESTED_CAP_MHZ);
    memset(l, 0, sizeof *l);
    if (gtune_is_nvidia(g)) return nv_build(g, w, lact_running, l);

    if (w->has_mclk && (it = next(l))) {
        snprintf(it->key, sizeof it->key, "memory");
        snprintf(it->title, sizeof it->title, "Set the video memory speed to %d MHz?", w->mclk_max_mhz);
        if (g->mclk_max_mhz == w->mclk_max_mhz) snprintf(it->sub, sizeof it->sub, "(highest memory clock %d MHz; %s)", w->mclk_max_mhz, AGAIN);
        else if (g->mclk_max_mhz != GTN_NONE) snprintf(it->sub, sizeof it->sub, "(highest memory clock %d MHz; now %d MHz)", w->mclk_max_mhz, g->mclk_max_mhz);
        else snprintf(it->sub, sizeof it->sub, "(highest memory clock %d MHz)", w->mclk_max_mhz);
        /* 3.1.0 (the owner's hands-on test, 2026-12-01): the risk of ANY live change of the memory clock, plain words first */
        snprintf(it->body, sizeof it->body,
                 "- Changing the VRAM speed can freeze the whole PC on some cards - save your work first. Any change, up or down, "
                 "makes the card retrain its memory while the screen is on, and on some cards that alone locks the PC up.\n"
                 "- What can go wrong: video memory that runs too fast often shows no error at all - it gets SLOWER, because it "
                 "re-sends data it got wrong. It can also show wrong colours or dots on the screen (artefacts), crash programs "
                 "and games, freeze the screen or restart the PC, and unsaved work can be lost.\n"
                 "- Damage: a faster memory clock makes the card draw more power and run hotter, which can overheat or damage "
                 "the graphics card.\n- %s\n- %s\n- %s", WARRANTY, YOURS, UNDO);
        snprintf(it->foot, sizeof it->foot, "This value has not been checked on your card.");
        snprintf(single, sizeof single, "%d MHz", w->mclk_max_mhz);
    }
    if (w->has_sclk && (it = next(l))) {
        snprintf(it->key, sizeof it->key, "clock");
        if (w->sclk_off_mhz > cap) {
            snprintf(it->title, sizeof it->title, "%+d MHz is above the suggested limit (%+d MHz).", w->sclk_off_mhz, cap);
            snprintf(it->typed, sizeof it->typed, "%d", w->sclk_off_mhz);
            snprintf(it->typed_ask, sizeof it->typed_ask, "This is above the suggested limit. Type %d to confirm:", w->sclk_off_mhz);
            it->danger = 1;
            l->past_cap = 1;
        } else snprintf(it->title, sizeof it->title, "Change the core clock offset to %+d MHz?", w->sclk_off_mhz);
        if (g->sclk_off_mhz == w->sclk_off_mhz) snprintf(it->sub, sizeof it->sub, "(core clock offset %+d MHz; %s)", w->sclk_off_mhz, AGAIN);
        else if (g->sclk_off_mhz != GTN_NONE) snprintf(it->sub, sizeof it->sub, "(core clock offset %+d MHz; now %+d MHz)", w->sclk_off_mhz, g->sclk_off_mhz);
        snprintf(it->body, sizeof it->body,
                 "%s- What can go wrong: a higher clock can make the card unstable. The screen can freeze, programs and games can "
                 "crash, the PC can restart, unsaved work can be lost, and results can be silently wrong.\n"
                 "- Damage: a faster clock makes the card draw more power and run hotter, which can lead to overheating or "
                 "damage of the graphics card or its power cables.\n- %s\n- %s\n- %s",
                 w->sclk_off_mhz > cap ? "Clock offsets this high have frozen and reset cards in testing.\n\n" : "", WARRANTY, YOURS, UNDO);
        snprintf(it->foot, sizeof it->foot, "This value has not been checked on your card.");
        snprintf(single, sizeof single, "%+d MHz", w->sclk_off_mhz);
    }
    if (w->has_vo && (it = next(l))) {
        snprintf(it->key, sizeof it->key, "voltage");
        if (w->vo_mv < 0) snprintf(it->title, sizeof it->title, "Lower the GPU voltage by %d mV?", -w->vo_mv);
        else snprintf(it->title, sizeof it->title, "Put the GPU voltage back to its factory level (offset %d mV)?", w->vo_mv);
        if (g->vo_mv == w->vo_mv) snprintf(it->sub, sizeof it->sub, "(voltage offset %+d mV; %s)", w->vo_mv, AGAIN);
        else if (g->vo_mv != GTN_NONE) snprintf(it->sub, sizeof it->sub, "(voltage offset %+d mV; now %+d mV)", w->vo_mv, g->vo_mv);
        snprintf(it->body, sizeof it->body,
                 "- What can go wrong: with too little voltage the card becomes unstable. The screen can freeze, programs and "
                 "games can crash, the PC can restart, unsaved work can be lost, and results can be silently wrong. If the "
                 "card's power limit is what holds it back, a lower voltage also lets it clock higher, which changes its heat "
                 "and power draw.\n"
                 "- Damage: changing the voltage can lead to overheating or damage of the graphics card or its power cables: a "
                 "card that clocks higher at the same power limit runs its power stages and cables just as hard, for longer. An "
                 "undervolt by itself rarely harms hardware, but crashes and hard resets are not free of risk for your data and "
                 "your system either.\n- %s\n- %s\n"
                 "- To undo: \"Go back to how it was\" or \"Go back to factory settings\". If the screen freezes and does not come "
                 "back, hold the power button; the card then starts at factory settings (a start-up profile, if you chose "
                 "one, is turned off after that). SRS does not apply an unchecked value at start-up.", WARRANTY, YOURS);
        if (w->vo_mv < sfloor) {
            snprintf(it->tick, sizeof it->tick, "I know this is below my suggested floor (%+d mV), deeper than SRS suggests", sfloor);
            it->danger = 1;
        }
        snprintf(it->foot, sizeof it->foot, "This value has not been checked on your card.");
        snprintf(single, sizeof single, "%+d mV", w->vo_mv);
    }
    if (w->has_power && (it = next(l))) {
        int fac = g->cap_default_w, raise = g->cap_w == GTN_NONE || w->power_w > g->cap_w, above = fac == GTN_NONE || w->power_w > fac;
        char cmax[120];   /* (RTM review L35: a highest limit the card does not report is said so, never -2147483648 W) */
        if (g->cap_max_w != GTN_NONE) snprintf(cmax, sizeof cmax, "The card's firmware allows no more than %d W; SRS offers no way past that.", g->cap_max_w);
        else snprintf(cmax, sizeof cmax, "The card does not report its highest power limit; its firmware still allows no more than that.");
        snprintf(it->key, sizeof it->key, "power");
        if (raise) snprintf(it->title, sizeof it->title, "Raise the power limit to %d W?", w->power_w);
        else snprintf(it->title, sizeof it->title, "Lower the power limit to %d W?", w->power_w);
        if (fac != GTN_NONE && w->power_w > fac)
            snprintf(it->sub, sizeof it->sub, "(factory %d W; this is %d %% above factory)", fac, (int)((w->power_w - fac) * 100.0 / fac + 0.5));
        else if (fac != GTN_NONE && g->cap_w != GTN_NONE) snprintf(it->sub, sizeof it->sub, "(factory %d W; now %d W)", fac, g->cap_w);
        else if (fac != GTN_NONE) snprintf(it->sub, sizeof it->sub, "(factory %d W; now not reported)", fac);   /* (RTM review L35) */
        if (raise)
            snprintf(it->body, sizeof it->body,
                     "The card will be allowed to draw more power and will run hotter.\n%s\n"
                     "- To undo: \"Go back to factory settings\" on this tab, or sysreport-search burner restore stock, or switch "
                     "the PC fully off and on (the card then starts at factory settings, unless another program such as LACT "
                     "applies its own; a start-up profile never holds a power limit above factory).\n\n%s", bw_above_factory_risk(), cmax);
        else
            snprintf(it->body, sizeof it->body,
                     "The card will be slower and cooler. This direction is safe.%s\n\n"
                     "To undo: \"Go back to how it was\" or \"Go back to factory settings\" on this tab, or sysreport-search "
                     "burner restore stock.",
                     above && fac != GTN_NONE ? " It stays above the factory power limit, though: everything said about a raised "
                                                "power limit (heat, cables, connectors, power supply, warranty, your responsibility) "
                                                "still applies." : "");
        if (above) {
            snprintf(it->typed, sizeof it->typed, "%d", w->power_w);
            snprintf(it->typed_ask, sizeof it->typed_ask, "This is above the factory limit. Type %d to confirm:", w->power_w);
            it->danger = 1;
            l->above_factory = 1;
        }
        snprintf(single, sizeof single, "%d W", w->power_w);
    }
    lact_part(g, lact_running, l);
    if (l->n == 1) snprintf(l->apply, sizeof l->apply, "Apply %s", single);
    else if (l->n > 1) snprintf(l->apply, sizeof l->apply, "Apply %d changes", l->n);
    return l->n;
}

void bw_checked(bw_list *l, const char *checked_by)
{
    int i;
    if (!checked_by || !checked_by[0]) return;
    for (i = 0; i < l->n; i++)
        snprintf(l->it[i].foot, sizeof l->it[i].foot, "From a checked profile. Checked: %.300s. No test proves a value stable in every "
                 "program.", checked_by);
}

void bw_unchecked_with(bw_list *l, const char *why)
{
    int i;
    if (!why || !why[0]) return;
    for (i = 0; i < l->n; i++)
        snprintf(l->it[i].foot, sizeof l->it[i].foot, "From a checked profile, but NOT checked for this apply: %.300s. This value has not been "
                 "checked on your card as it is set now.", why);
}

int bw_factory(const gtune_gpu *g, int lact_running, bw_list *l) { return bw_factory_fan(g, lact_running, 0, l); }
int bw_factory_fan(const gtune_gpu *g, int lact_running, int keep_fan, bw_list *l)
{
    bw_item *it;
    char p[80];
    memset(l, 0, sizeof *l);
    it = next(l);
    snprintf(it->key, sizeof it->key, "factory");
    snprintf(it->title, sizeof it->title, "Go back to factory settings?");
    if (g->cap_default_w != GTN_NONE) snprintf(p, sizeof p, "the factory power limit (%d W)", g->cap_default_w);
    else snprintf(p, sizeof p, "the power limit as it is (the driver does not report its factory value)");
    if (gtune_is_nvidia(g)) {   /* (3.0) NVIDIA: NVML's own resets, one step at a time */
        snprintf(it->body, sizeof it->body,
                 "SRS's GPU service asks NVIDIA's driver (NVML) to remove the core clock lock and a memory clock lock, to set the core "
                 "and memory clock offsets back to 0, and then sets %s. Every step is tried, also when one of them is refused.\n\n"
                 "This direction is safe. It is never undone by SRS. If LACT or another program set the card's values, it may "
                 "put its own back at its next apply.\n\n" NV_UNTESTED, p);
        lact_part(g, lact_running, l);
        snprintf(l->apply, sizeof l->apply, "Go back to factory settings");
        return 1;
    }
    if (keep_fan) {   /* 3.0 RTM final fixes (p1-F7): the service resets line by line then, never with the driver's "r" */
        const char *who = keep_fan == 1 ? "LACT" : "CoolerControl";
        snprintf(it->body, sizeof it->body,
                 "%s controls this card's fan, so SRS leaves the fan alone: the driver's own reset would reset the fan too. Instead "
                 "SRS's GPU service sets the voltage offset and the core clock offset back to 0 and then sets %s. The memory clock "
                 "(and on RDNA 3 cards, the RX 7000 series, the lowest and highest core clock) is not written - only the driver's "
                 "own reset knows its factory value (on Linux before 7.3.9 the commit can still put the memory clock back to "
                 "factory, while the driver's file shows the old value). To reset the fan and the memory clock too: quit %s (and turn its service off), "
                 "then use Go back to factory settings again.\n\n"
                 "This direction is safe. It is never undone by SRS. If LACT or another program set the card's values, it may "
                 "put its own back at its next apply.", who, p, who);
    } else
    snprintf(it->body, sizeof it->body,
             "SRS's GPU service asks the card's driver to put the voltage offset, the core clock offset, the memory clock and the "
             "card's own fan settings back to the driver's defaults, and then sets %s.\n\n"
             "This direction is safe. It is never undone by SRS. If LACT or another program set the card's values, it may "
             "put its own back at its next apply.", p);
    lact_part(g, lact_running, l);
    snprintf(l->apply, sizeof l->apply, "Go back to factory settings");
    return 1;
}

/* ------------------------------------------------------------------ text for a terminal */
static size_t wrap(char *b, size_t n, size_t o, const char *text, int width, const char *indent)
{
    const char *p = text;
    int col = 0;
    while (*p && o < n) {
        size_t w = strcspn(p, " \n");
        if (col && col + 1 + (int)w > width) { o += (size_t)snprintf(b + o, n - o, "\n%s", indent); col = (int)strlen(indent); }
        else if (col) { o += (size_t)snprintf(b + o, n - o, " "); col++; }
        else { o += (size_t)snprintf(b + o, n - o, "%s", indent); col = (int)strlen(indent); }
        if (o < n) o += (size_t)snprintf(b + o, n - o, "%.*s", (int)w, p);
        col += (int)w;
        p += w;
        if (*p == '\n') { if (o < n) o += (size_t)snprintf(b + o, n - o, "\n"); col = 0; p++; }
        while (*p == ' ') p++;
    }
    if (col && o < n) o += (size_t)snprintf(b + o, n - o, "\n");
    return o < n ? o : n;
}

void bw_text(const bw_list *l, char *b, size_t n, int width)
{
    size_t o = 0;
    int i;
    if (!n) return;
    b[0] = 0;
    for (i = 0; i < l->n && o < n; i++) {
        const bw_item *it = &l->it[i];
        char line[600];
        snprintf(line, sizeof line, "%s%s %s", it->danger ? "!! " : "", it->title, it->sub);
        o = wrap(b, n, o, line, width, "");
        if (o < n) o += (size_t)snprintf(b + o, n - o, "\n");
        o = wrap(b, n, o, it->body, width, "  ");
        if (it->tick[0] && o < n) { o += (size_t)snprintf(b + o, n - o, "\n"); snprintf(line, sizeof line, "[needs: %s]", it->tick); o = wrap(b, n, o, line, width, "  "); }
        if (it->foot[0] && o < n) { o += (size_t)snprintf(b + o, n - o, "\n"); o = wrap(b, n, o, it->foot, width, "  "); }
        if (o < n) o += (size_t)snprintf(b + o, n - o, "\n");
    }
    if (l->lact[0] && o < n) { o = wrap(b, n, o, l->lact, width, ""); if (o < n) o += (size_t)snprintf(b + o, n - o, "\n"); }
}

int bw_typed_ok(const bw_item *it, const char *typed)
{
    char t[64];
    size_t a = 0, e;
    if (!it->typed[0]) return 1;
    if (!typed) return 0;
    while (typed[a] == ' ' || typed[a] == '\t') a++;
    e = strlen(typed);
    while (e > a && (typed[e - 1] == ' ' || typed[e - 1] == '\t' || typed[e - 1] == '\n' || typed[e - 1] == '\r')) e--;
    if (e - a >= sizeof t) return 0;
    memcpy(t, typed + a, e - a);
    t[e - a] = 0;
    if (!strcmp(t, it->typed)) return 1;
    return !strcmp(it->key, "clock") && t[0] == '+' && !strcmp(t + 1, it->typed);
}

/* ------------------------------------------------------------------ refusals in plain words */
static const struct { const char *code, *words; } refusals[] = {
    { "no-agreement", "The GPU service's changes are locked: the GPU tuning agreement has not been accepted for the service itself. "
                      "An administrator unlocks it once (password): pkexec /usr/lib/srs/srs-burnerd --setup " BURNER_ACCEPT_OPT },
    { "no-agreement-user", "You have not accepted the GPU tuning agreement yet. Press \"Unlock GPU tuning...\" on the SRS Burner tab, "
                           "or run sysreport-search burner agree in a terminal." },
    { "lact-running", "LACT is running and controls this card, so the GPU service left the card alone. Quit LACT's service first, or "
                      "- if the administrator allows tests while LACT runs - tick \"Test anyway\" (LACT puts its own values back at "
                      "its next apply). The administrator allows those tests with Limits and LACT... on the Try a setting page "
                      "(Allow testing while LACT runs), or: pkexec /usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 "
                      "--i-accept-the-risk." },
    { "foreign-value", "A commit sends the driver's whole table to the card, and another value in that table is outside SRS's limits "
                       "(or another program changed the table while SRS was writing), so the GPU service does not commit. Usually it is a "
                       "value another program such as LACT set - for example an undervolt below SRS's floor. Include that value, inside "
                       "the limits, in the same change, or use \"Go back to factory settings\". A power-limit change is refused too while "
                       "such a value is there (on some kernels a power-limit write may send the driver's staged values as well)." },
    { "asleep", "The card is asleep (powered down by the kernel to save energy). The GPU service does not wake a card to change it. "
                "Use the card (start a program on it) and try again." },
    { "out-of-range", "The value is outside what the card's driver accepts for this card." },
    { "no-range", "The card's driver does not report a range for this value, so the GPU service does not change it." },
    { "below-floor", "The voltage offset is below SRS's undervolt floor. Moving the floor needs the administrator password and a strong "
                     "warning (srs-burnerd --set-limit voltage-floor=MV --i-accept-the-risk)." },
    { "overvolt", "SRS never raises the voltage above the factory level (no positive voltage offset)." },
    { "above-ceiling", "The core clock offset is above SRS's clock ceiling. Moving the ceiling needs the administrator password and a "
                       "strong warning (srs-burnerd --set-limit sclk-ceiling=MHZ --i-accept-the-risk)." },
    { "needs-confirmation", "The change goes past a rated limit and was not confirmed (the new number was not typed)." },
    { "other-service", "Another GPU tuning program (Tux Burner's service or CoreCtrl's helper; for the fan also CoolerControl; for an "
                       "NVIDIA card also GreenWithEnvy or nvidia-settings) is running. Two programs must not change the same card; stop the "
                       "other one first." },
    /* 3.0: the fan */
    { "lact-fan", "LACT is running or set to start with the PC: LACT controls this card's fan, so SRS never changes the fan - also not "
                  "with \"Test anyway\". Change the fan in LACT, or stop LACT's service and turn it off at start-up first." },
    { "fan-unsafe", "SRS does not set this fan setting: it breaks one of SRS's fan rules (a safe minimum speed at every temperature, the "
                    "first point at 40 C or lower, full speed at 85 C or lower, a zero-RPM stop temperature of 50 C or lower - also the "
                    "card's own when zero RPM is turned on - and no curve while zero RPM is on above 50 C). The rules are made so that "
                    "a card is not left without cooling." },
    { "not-confirmed", "The fan curve was not confirmed: the temperature where it reaches full speed was not typed." },
    { "unsupported", "This card's driver does not offer that setting." },
    { "fan-staged", "A fan change (a fan curve or zero RPM) did not finish on this card and left fan values waiting in the driver (or "
                    "the fan curve the driver shows is outside SRS's fan rules). SRS commits no voltage or clock change on it and changes "
                    "no power limit, until the fan is put back: use \"Fans back to automatic\" or \"Go back to factory settings\"." },
    /* 3.0: NVIDIA (untested on real cards) */
    { "nvml-unavailable", "SRS's GPU service cannot use NVIDIA's management library (NVML) for this card: it is not installed, it did not "
                          "start, or it names another card at this address. The service's words say which. Nothing was changed." },
    { "above-factory", "On NVIDIA cards SRS never sets a power limit above the card's factory limit (NVIDIA support is untested on real "
                       "cards). It only lowers the limit or puts it back." },
    { "curve-shaped", "Another program shaped this NVIDIA card's voltage / clock curve (some points carry offsets of their own). A core or "
                      "memory clock offset written now could wipe that shape, so SRS writes no offset. \"Go back to factory settings\" "
                      "resets it; a power limit change still works." },
    { "curve-unavailable", "The card's voltage / clock curve cannot be read on this PC (the NVIDIA driver's NVAPI library is missing, or "
                           "does not offer the calls SRS reads). Nothing else is affected." },
    { "busy", "Another change to a graphics card is still in progress. Try again in a moment." },
    { "session-active", "Another tuning session is open on this card: another SRS window (or a search) is changing it, and only it may "
                        "change the card now. Change it there or close it. Right after a window crashed, wait until its start values are "
                        "back (about 35 s, longer while the service cannot write them: LACT runs, the card sleeps, a GPU reset - at most "
                        "1 hour; burner status shows it)." },
    { "session-returning", "A window that was tuning this card stopped answering, and SRS's GPU service is about to put back what the "
                           "driver's table showed when it began (or waits until it can: LACT runs, the card sleeps, a GPU reset - at most "
                           "1 hour). Wait, then look at the card again (burner status shows it)." },
    { "no-auto-return", "If this window stopped answering, SRS's GPU service could NOT put this card's values back by itself: its own "
                        "checks would refuse them (a value outside SRS's limits, or one in the driver's table that a commit would carry). "
                        "SRS asks you to confirm that before the first change (type NO RETURN)." },
    { "state-unwritable", "SRS's GPU service could not write to its state folder (a full or read-only disk?), so it wrote nothing." },
    { "no-session", "SRS's GPU service has ended this window's tuning session (it did not answer in time, or the start values were put "
                    "back). Nothing was changed; the next change begins a new session." },
    { "not-yours", "That tuning session belongs to another user." },
    { "reset-wait", "The GPU was just reset (the kernel reported it). SRS's GPU service changes nothing on this card until it has been "
                    "quiet for 15 s. A reset is a sign that the last setting went too far." },
    { "return-failed", "SRS's GPU service could not put the start values back. It left the card as it was: look at the card and use one "
                       "of the ways back." },
    { "wrong-card", "The card at that address is not the one SRS asked about (another card?). Nothing was changed; press Refresh." },
    { "no-card", "The GPU service does not find this card." },
    { "not-supported", "The GPU service cannot change this card, or this value on this card, yet." },
    { "bad-limits", "The GPU service's limits file cannot be used, so it refuses every change until an administrator fixes it." },
    { "read-back", "The card did not take the whole change (another program may be changing this card). See the service's words for "
                   "what was put back." },
    { "write-failed", "The card's driver refused a value. See the service's words for what the card runs now." },
    { "not-allowed", "The GPU service does not serve this user. Set it up for you once (password): pkexec /usr/lib/srs/srs-burnerd --setup" },
    { "not-set-up", "The GPU service is not set up for any user yet: pkexec /usr/lib/srs/srs-burnerd --setup" },
    { "bad-settings", "The GPU service's settings file is not safe, so it lets nobody in." },
    { "bad-request", "The GPU service did not understand the request (is it from another SRS version?)." },
    { "no-service", "SRS's GPU service (srs-burnerd) is not running or not set up, so nothing can be changed." },
    { "timeout", "The GPU service did not answer in time. SRS cannot say whether the card changed: press Refresh and look at the "
                 "values before you try again." },
};

const char *bw_refusal_words(const char *code)
{
    size_t i;
    for (i = 0; code && i < sizeof refusals / sizeof refusals[0]; i++) if (!strcmp(refusals[i].code, code)) return refusals[i].words;
    return "";
}

/* ------------------------------------------------------------------ 3.0: the fan's warnings */
static const struct { const char *head, *text; } fan_curve_w[] = {
    { "A fan curve that is too slow can overheat the graphics card.", "The fans decide how hot the card gets. SRS checks every curve "
      "against its own rules before anything is written - every point at least 15 %, the first point at 40 C or lower, rising to 100 % "
      "at 85 C, and full speed asked for from the last point up (the hotspot temperature, as the card measures it) - and the card's firmware still protects itself (it slows down, "
      "and at its limit it switches off). But a curve slower than the card's own lets it run hotter, and hotter chips age faster: a card "
      "that runs hot for a long time can be damaged." },
    { "What can be damaged.", "The graphics card itself - its chip, its video memory and its power stages - and the parts near it that "
      "take its heat. Dust, a blocked case or a fan that has failed make every curve less safe: check that the fans really spin." },
    { "Warranty.", "The maker of your card may refuse warranty for damage caused by running it outside its factory settings, and a fan "
      "curve of your own is outside them." },
    { "This is your decision and your responsibility.", "SRS cannot see your case, the room temperature or the state of your fans." },
    { "To undo:", "Fans back to automatic on this page, or sysreport-search burner fan auto; Go back to factory settings puts the card's "
      "own fan settings back too. Switching the PC fully off and on starts the card with its own fan control (unless another program, "
      "such as LACT, sets its own)." },
    { "LACT and CoolerControl.", "SRS never changes the fan while LACT runs or is set to start, nor while CoolerControl runs or is set to "
      "start: they may drive the same fan, and two programs must not set it." },
};
static const struct { const char *head, *text; } fan_zero_w[] = {
    { "Fans may stop when cool (zero RPM).", "When it is on, the fans may stand still while the card is cooler than the stop temperature: "
      "quiet when the card has little to do, and the card runs warmer then. When they start again is decided by the card's firmware: it "
      "has a start temperature of its own that the driver does not show and SRS cannot set (not checked on a real card). SRS sets a stop "
      "temperature of 50 C or lower only." },
    { "To undo:", "Change it back here, or Fans back to automatic, or Go back to factory settings." },
};
static const struct { const char *head, *text; } fan_auto_w[] = {
    { "Fans back to automatic.", "The card's own fan curve and its own zero-RPM setting come back (the values the driver started with), "
      "and the card's firmware controls the fan by itself again." },
};

const char *bw_fan_par(int kind, int i, const char **head)
{
#define PICK(t) do { if (i < 0 || (size_t)i >= sizeof t / sizeof t[0]) return NULL; *head = t[i].head; return t[i].text; } while (0)
    if (kind == BW_FAN_CURVE) PICK(fan_curve_w);
    if (kind == BW_FAN_ZERO) PICK(fan_zero_w);
    if (kind == BW_FAN_AUTO) PICK(fan_auto_w);
#undef PICK
    return NULL;
}
