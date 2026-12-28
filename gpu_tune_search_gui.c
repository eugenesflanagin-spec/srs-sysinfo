/* gpu_tune_search_gui.c - the SRS Burner (GPU Tuning) tab's search pages: "Find a safe undervolt" (SRS 3.0 phase 6;
 * design 4.6) and, from the same code (phase 8), "Find a safe overclock" and "Find best efficiency" - one page per
 * search (gtune_search_new's axis), each following only runs of its own search; phase 9 adds "Find best VRAM speed",
 * whose plot is the bandwidth at each memory clock (the "hill" the user should see, design 4.6). The overclock page also answers the
 * search's pause at the suggested cap: a dialog whose "Go on" button works only with the typed number (the search's
 * last value), whose default button decides nothing, and which sends its answer for that run only (gtr_answer). A page:
 * the explanation with the numbers filled in, the warning, Options, Start, the live run (status line, table, plot),
 * the result, the history, and the note of a step that never finished.
 *
 * The window decides nothing and writes nothing: Start runs the search runner (gpu_tune_run.c) as its own process -
 * this same program in command-line mode, "burner search undervolt --yes --run-id RUN ..." - in a session of its own
 * (setsid), and the page follows the run's event log (~/.local/state/srs/burner-runs/RUN.jsonl) every half second. So
 * the window can be closed and opened again while a search runs: a new page finds the running search (its lock) and
 * reads its log from the start. Stop asks the runner to stop (SIGTERM, burner search stop); the runner ends its step at
 * once and its tuning session puts the card back on its start values (SRS's GPU service waits for quiet first after a
 * reset). Before Start the Try a setting page's tuning session is ended with "keep" (SRS's GPU service holds one session
 * at a time; the card keeps its values, which become the search's start values). If the search then does not start,
 * the page says which values the card is on now and how to put it back.
 *
 * Rules: the warning is shown before every search, Start needs "I have saved my work" ticked, the confirmation's
 * default button is Cancel (Enter cancels); the Last value goes no deeper than the administrator's floor (and the
 * driver's range), and a Last value past -110 mV (BS_DEEP_CONFIRM_MV) needs the value typed in the Start dialog, as the
 * command line's --confirm to=MV (3.0, "follow the moved floor"); it never offers a power limit. 3.1.0: the efficiency
 * page's First power limit above factory (a card above factory only, the tick "Start at your present limit") needs the
 * number typed in the Start dialog too (--confirm start=W).
 *
 * Tests (tests/burner-search-gui-test.sh): SRS_TEST_SEARCH_SCRIPT=FILE drives the page line by line and
 * SRS_TEST_SEARCH_LOG=FILE gets what it shows; only with SRS_TESTING=1, a made-up /sys (SRS_TEST_SYSFS_ROOT) and a test
 * socket (SRS_BURNERD_SOCKET).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "gpu_tune_gui.h"
#include "burner_warn.h"
#include "burner_search.h"
#include "burner_pulse.h"
#include "gpu_tune.h"
#include "gpu_tune_gui_dlg.h"
#include "gpu_tune_run.h"
#include "runenv.h"
#include "cycler.h"   /* cc_active, cc_running_anywhere: 3.2, one load at a time */
#include "load_gate.h"   /* 4.0: lg_blocked(LG_BURNER_SEARCH) - a CO search, Memory Test, a CPU check */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SG_MAXPT 4096

enum { SC_VALUE, SC_RESULT, SC_SECONDS, SC_HOT, SC_POWER, SC_SPEED, SC_N };
enum { HC_STARTED, HC_CARD, HC_RANGE, HC_RESULT, HC_N };

typedef struct {
    GtkWidget *page, *card, *nums, *crash, *b_forget, *o_secs, *o_final, *o_start, *o_to, *o_step, *saved, *b_start, *b_stop, *b_hist;
    GtkWidget *o_limit, *o_limit_note;   /* 3.1: the temperature limit (shared by the four pages and Quick tune) and its range */
    GtkWidget *o_pulse;                  /* 4.2.1, the undervolt page only: "Pulsed load" (NULL on the other pages) */
    int limit_asking;                    /* its typed confirmation is open or waiting */
    int ax;                         /* BS_AX_*: which search this page is (3.0 phase 8: one page per search, the same code) */
    const bs_axis *A;
    int ranged;                     /* the First / Last value boxes got the card's own range and defaults once */
    GtkWidget *b_pause;             /* "Answer the pause...": shown while this page's search waits at the suggested cap */
    int paused, pause_to, pause_cap, pause_next, pause_open, pause_wait_s;
    GtkWidget *status, *result, *why, *plot, *runbox;
    GtkListStore *steps, *hist;
    GtkWidget *tool;                /* the Try a setting page beside this one */
    gtune_status *st;
    int idx;
    char pci[16];
    /* the run being followed */
    char run[64], evp[600];
    long off;
    int following, ended, gone_polls, dead, hold;
    int trial_kept;                 /* Start ended Try a setting's session ("keep"): the card is on the values tried there */
    char run_tag[12];               /* (owner, Quick tune) a word in the next run's id ("test", "plan"): its history tells them apart */
    guint timer;
    guint watch;                    /* 3.0 phase 8 triple check: while it follows nothing, a search started elsewhere (the
                                       command line) is looked for every second: its page follows it, another page says so */
    char ended_run[64];             /* the run this page followed to its end (the lock is held a moment longer) */
    char seen_run[64];              /* the running search the page has shown (followed, or named as another one) */
    int total, value, seconds, final_s_override;
    /* 3.1.0 (the owner's hands-on test): while a search runs, the header names the value it STARTED from and the one it has
       the card on now (hd_*: from the search's own events - "voltage offset now -110 mV" stayed on the start value during
       a final check at -130 mV), and the final check shows its whole progress (fc_*: load i of N, passed, time left) */
    int hd_have, hd_start, hd_now, hd_mode, hd_index, hd_total;   /* hd_mode: 0 a step, 1 the final check, 2 stepped back */
    int in_final, fc_on, fc_off, fc_index, fc_total, fc_pass;
    /* (3.0 RTM, owner F7) why Start is greyed must always show: blocked = the page's orange line names a reason (refresh);
       nums_update never turns Start on past it. While LACT runs and the administrator allows tests, the page offers
       "Test anyway while LACT runs" (lact_offer) and Start needs it ticked; the search then gets --override-lact */
    int blocked, lact_offer;
    GtkWidget *lact_box, *lact_note, *lact_tick;
    /* 3.1.0 (the owner's hands-on test), the efficiency page: a card whose power limit now is ABOVE its factory limit may
       start its table at that present limit - the tick (above_offer: shown only then) moves the First power limit there
       and lets the box go up to it; Start then asks for the start value typed, and the search gets --confirm start=W */
    int above_offer;
    GtkWidget *above_box, *above_note, *above_tick;
    GtkTreeIter cur;
    int have_cur;
    /* the plot */
    int npt;
    double pt_t[SG_MAXPT], pt_g[SG_MAXPT];
    int pt_v[SG_MAXPT];
    /* 3.0 phase 9, the VRAM page: each step's bandwidth at its memory clock (the plot's hill) */
    int nhill;
    int hill_v[BS_MAX_STEPS], hill_ok[BS_MAX_STEPS];
    double hill_bw[BS_MAX_STEPS];
} sgui;

static GtkWidget *g_sdlg;           /* the dialog that is open now (tests read it) */
static FILE *g_slog;
static char **g_sscript;
static int g_sline, g_swait, g_swait_n;
static int g_sclick;   /* a click the script queued has not run yet: the next command waits for it (as in gpu_tune_gui.c) */

/* the runner this window started: reaped by its child watch (also after the page is gone) */
static struct { GPid pid; int done, status; char start_txt[600]; } g_child;

static GtkWidget *lbl(const char *text, int wrap)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (wrap) { gtk_label_set_line_wrap(GTK_LABEL(l), TRUE); gtk_label_set_max_width_chars(GTK_LABEL(l), 110); }
    return l;
}
static void cls(GtkWidget *w, const char *c, int on)
{
    GtkStyleContext *sc = gtk_widget_get_style_context(w);
    if (on) gtk_style_context_add_class(sc, c); else gtk_style_context_remove_class(sc, c);
}
/* a value of search ax with its unit: "-80 mV", "0 mV", "+25 MHz", "290 W" */
static const char *sv(int ax, char *b, size_t n, int v)
{
    const bs_axis *A = &bs_axes[ax >= 0 && ax < BS_AX_N ? ax : 0];
    if (v == BS_NONE || v == GTN_NONE) snprintf(b, n, "-");
    else if (!v || !A->sign) snprintf(b, n, "%d %s", v, A->unit);
    else snprintf(b, n, "%+d %s", v, A->unit);
    return b;
}
static GtkWindow *top(sgui *S) { GtkWidget *t = gtk_widget_get_toplevel(S->page); return GTK_IS_WINDOW(t) ? GTK_WINDOW(t) : NULL; }

/* ------------------------------------------------------------------ the numbers */
static int spin(GtkWidget *s) { return gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(s)); }

static void cfg_from_page(sgui *S, bs_cfg *c)
{
    bs_cfg_default(c, S->ax);
    c->seconds = spin(S->o_secs);
    c->final_s = S->final_s_override >= 0 ? S->final_s_override : spin(S->o_final) * 60;
    c->start = spin(S->o_start);
    c->stop = spin(S->o_to);
    if (S->o_step) c->step = spin(S->o_step);   /* the VRAM page's step (its lowest = the smallest that can show a rise) */
    if (S->o_pulse && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->o_pulse))) {   /* 4.2.1: the pulsed load */
        c->pulse_on_s = BPL_DEF_ON_S;
        c->pulse_off_s = BPL_DEF_OFF_S;
    }
    if (S->ax == BS_AX_POWER) {   /* 3.1.0: the tick's start above factory (Start asks for the typed number before it counts:
                                     on_start); a Quick tune Test is one row */
        c->above_ok = S->above_offer && S->above_tick && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->above_tick));
        c->one_row = !strcmp(S->run_tag, "test");
    }
}
/* 3.1.0: the efficiency page's First / Last power limit boxes - from the card's lowest limit to the lower of its limit now and
   its factory limit, or, with the tick (a card above factory only), up to its limit now. moved: the tick was just clicked
   (the First power limit goes to the new top) */
static void on_above(GtkToggleButton *t, gpointer d);
static void power_boxes(sgui *S, const gtune_gpu *g, int moved)
{
    int top, hi, on;
    char t[700];
    if (!g || g->cap_w == GTN_NONE || g->cap_min_w == GTN_NONE || g->cap_default_w == GTN_NONE) return;
    top = g->cap_w < g->cap_default_w ? g->cap_w : g->cap_default_w;   /* never above the limit now, never above factory */
    if (top < g->cap_min_w) top = g->cap_min_w;
    S->above_offer = g->cap_w > g->cap_default_w && g->cap_max_w != GTN_NONE && g->cap_w <= g->cap_max_w;
    if (!S->above_offer && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->above_tick))) {   /* (the card went back to factory) */
        g_signal_handlers_block_by_func(S->above_tick, G_CALLBACK(on_above), S);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->above_tick), FALSE);
        g_signal_handlers_unblock_by_func(S->above_tick, G_CALLBACK(on_above), S);
    }
    on = S->above_offer && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->above_tick));
    hi = on ? g->cap_w : top;
    gtk_spin_button_set_range(GTK_SPIN_BUTTON(S->o_to), g->cap_min_w, hi);
    gtk_spin_button_set_range(GTK_SPIN_BUTTON(S->o_start), g->cap_min_w, hi);   /* (a value above it is pulled down to it) */
    if (!S->ranged) {
        S->ranged = 1;
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_start), hi);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_to), g->cap_min_w);
    } else if (moved) gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_start), hi);
    if (S->above_offer) {
        char lb[200];
        snprintf(lb, sizeof lb, "Start at your present limit, %d W (above the factory %d W) - Start asks you to type %d", g->cap_w, g->cap_default_w, g->cap_w);
        gtk_button_set_label(GTK_BUTTON(S->above_tick), lb);
        snprintf(t, sizeof t, "The card's power limit now (%d W) is above its factory limit (%d W): another program (LACT, for example) raised it. By "
                 "default this search starts at the factory %d W. With the tick it starts at %d W instead (or at any First power limit between, "
                 "in Options) and goes down from there; the rows above %d W run the card above factory, so Start asks you to type the first "
                 "power limit to confirm it. SRS still suggests only a power limit below factory.", g->cap_w, g->cap_default_w, g->cap_default_w,
                 g->cap_w, g->cap_default_w);
        gtk_label_set_text(GTK_LABEL(S->above_note), t);
    }
    gtk_widget_set_visible(S->above_box, S->above_offer && !S->following);
}
/* the VRAM page's step: never below the smallest step that can show a rise at the first memory clock (bs_vram_def_step:
   25 MHz, or 1 % of it rounded up to 5 MHz above 2500 MHz); the value follows the lowest up, never down */
static void vram_step_range(sgui *S)
{
    double lo, hi;
    int mn;
    if (!S->o_step) return;
    mn = bs_vram_def_step(spin(S->o_start));
    gtk_spin_button_get_range(GTK_SPIN_BUTTON(S->o_step), &lo, &hi);
    if ((int)lo != mn) gtk_spin_button_set_range(GTK_SPIN_BUTTON(S->o_step), mn, bs_axes[BS_AX_VRAM].max_step);
}

static void nums_update(sgui *S)
{
    bs_cfg c;
    bs_bounds b;
    char t[2000], v1[24], v2[24], v3[24], v4[24], why[600];
    int vals[BS_MAX_STEPS], n, cv, ok;
    const gtune_gpu *g = S->idx >= 0 ? &S->st->gpu[S->idx] : NULL;
    if (!g) { gtk_label_set_text(GTK_LABEL(S->nums), "No graphics card found."); gtk_widget_set_sensitive(S->b_start, FALSE); return; }
    vram_step_range(S);
    cfg_from_page(S, &c);
    memset(&b, 0, sizeof b);
    b.origin = BS_NONE;
    if (S->ax == BS_AX_CLOCK) {   /* as the runner: the ceiling is the far end, the suggested cap (never above +500 MHz) the pause */
        b.driver_lo = g->r_sclk[0] == GTN_NONE ? BS_NONE : g->r_sclk[0];
        b.driver_hi = g->r_sclk[1] == GTN_NONE ? BS_NONE : g->r_sclk[1];
        b.floor = g->svc_ceiling_mhz != GTN_NONE ? g->svc_ceiling_mhz : 1000;
        b.suggest_floor = g->svc_suggest_cap_mhz != GTN_NONE ? g->svc_suggest_cap_mhz : 500;
        if (b.suggest_floor > 500) b.suggest_floor = 500;
        if (b.suggest_floor < 0) b.suggest_floor = 0;
        b.now = g->sclk_off_mhz == GTN_NONE ? BS_NONE : g->sclk_off_mhz;
        if (g->od != 1 || g->sclk_off_mhz == GTN_NONE) b.driver_lo = BS_NONE;
    } else if (S->ax == BS_AX_POWER) {   /* never above the limit now, never above the factory limit */
        b.driver_lo = g->cap_min_w == GTN_NONE ? BS_NONE : g->cap_min_w;
        b.driver_hi = g->cap_max_w == GTN_NONE ? BS_NONE : g->cap_max_w;
        b.floor = b.driver_lo;
        /* as the runner: the default last row is the higher of the lowest limit and half of factory (3.0 phase 8 triple check) */
        b.suggest_floor = b.driver_lo == BS_NONE ? BS_NONE : bs_eff_floor(b.driver_lo, g->cap_default_w == GTN_NONE ? BS_NONE : g->cap_default_w);
        b.origin = g->cap_w == GTN_NONE || g->cap_default_w == GTN_NONE ? BS_NONE : g->cap_w < g->cap_default_w ? g->cap_w : g->cap_default_w;
        b.now = g->cap_w == GTN_NONE ? BS_NONE : g->cap_w;
    } else if (S->ax == BS_AX_VRAM) {   /* as the runner: from the present memory clock up to the driver's highest */
        b.driver_lo = g->r_mclk[0] == GTN_NONE || g->mclk_min_mhz == GTN_NONE ? BS_NONE : g->r_mclk[0] > g->mclk_min_mhz ? g->r_mclk[0] : g->mclk_min_mhz;
        b.driver_hi = g->r_mclk[1] == GTN_NONE ? BS_NONE : g->r_mclk[1];
        b.floor = b.suggest_floor = b.driver_hi;
        b.now = g->mclk_max_mhz == GTN_NONE ? BS_NONE : g->mclk_max_mhz;
        if (g->od != 1) b.driver_lo = BS_NONE;
    } else {
    b.driver_lo = g->r_vo[0] == GTN_NONE ? BS_NONE : g->r_vo[0];
    b.driver_hi = g->r_vo[1] == GTN_NONE ? BS_NONE : g->r_vo[1];
    b.floor = g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : -110;
    /* as the runner: the service's suggested floor (-110 mV, or the administrator's floor moved deeper), never past its floor */
    b.suggest_floor = g->svc_suggest_floor_mv != GTN_NONE ? g->svc_suggest_floor_mv : -110;
    if (b.suggest_floor < b.floor) b.suggest_floor = b.floor;
    b.now = g->vo_mv;
    }
    b.crash = gtr_crash_get(S->pci, S->ax, &cv, NULL, 0, NULL) ? cv : BS_NONE;
    /* (deep_ok: a Last value past -110 mV is confirmed by the value typed in the Start dialog, on_start) */
    ok = !bs_check(&c, &b, S->ax == BS_AX_VOLTAGE, why, sizeof why);
    n = ok ? bs_plan(&c, vals, BS_MAX_STEPS) : 0;
    if (ok && n > 0 && S->ax != BS_AX_VOLTAGE) {   /* 3.0 phase 8: the numbers of the overclock and the efficiency search */
        char fin[200], tl[160];
        int mins = (n * c.seconds + c.final_s + 59) / 60;
        if (g->junction_c >= 0 || g->edge_c >= 0) snprintf(tl, sizeof tl, "%s %d C", g->junction_c >= 0 ? "hotspot (junction)" : "edge", gtune_search_limit_get());
        else snprintf(tl, sizeof tl, "%d C - but this card reports no temperature, so the limit cannot stop a step", gtune_search_limit_get());
        if (c.final_s) snprintf(fin, sizeof fin, "%d minute%s of load at the suggestion, in 60 s load / 15 s pause cycles (Options: Final check (minutes))", (c.final_s + 59) / 60,
                                (c.final_s + 59) / 60 == 1 ? "" : "s");
        else snprintf(fin, sizeof fin, "none - the result will say \"not checked\"");
        if (S->ax == BS_AX_VRAM)
            snprintf(t, sizeof t, "Memory clocks: %s to %s in %d MHz steps (%d steps), %d s each of GPU Burnin's VRAM pattern load (most of the free "
                     "video memory filled, every value read back and compared), then its bandwidth probe. Stop at the first wrong value, or when "
                     "the bandwidth is not more than 0.5 %% higher than at the best step before (the memory re-sends what arrived wrong instead "
                     "of getting faster).\nSuggestion: one step (%d MHz) below the step with the best bandwidth - never the start itself. Only the memory "
                     "clock is changed: never the power limit, the voltage or the core clock, and not the memory timings. It starts at the "
                     "value the card has now and only goes up: the first step measures the card as it is (nothing changed), the first change "
                     "is one step up. SRS cannot read the factory memory clock.\nChanging the VRAM speed can freeze the whole PC on some "
                     "cards - save your work first.\nFinal check: %s.\nAt most about %d minute%s of full "
                     "load; a step stops at the temperature limit, %s. The card ends on the values it has now (%s).",
                     sv(S->ax, v1, sizeof v1, vals[0]), sv(S->ax, v2, sizeof v2, vals[n - 1]), c.step, n, c.seconds, c.step, fin, mins,
                     mins == 1 ? "" : "s", tl, sv(S->ax, v4, sizeof v4, g->mclk_max_mhz));
        else if (S->ax == BS_AX_CLOCK) {
            char pz[300] = "";
            if (vals[n - 1] > b.suggest_floor)
                snprintf(pz, sizeof pz, "\nThe search PAUSES at the suggested cap (%s) and goes past it only if you then type %d (its last value). "
                         "Without that it ends there.", sv(S->ax, v3, sizeof v3, b.suggest_floor), vals[n - 1]);
            snprintf(t, sizeof t, "Values: %s to %s in %d MHz steps (%d steps), %d s of GPU Burnin each, stop at the first failure or when a step is "
                     "more than %d %% slower than the step before (or more than %d %% slower than the fastest step so far).%s\nSuggestion: the "
                     "highest value that passed, %d MHz lower. Only the clock "
                     "offset is changed: never the power limit, never the voltage.\nFinal check: %s.\nAt most about %d minute%s of full GPU load; "
                     "a step stops at the temperature limit, %s. The card ends on the values it has now (%s).",
                     sv(S->ax, v1, sizeof v1, vals[0]), sv(S->ax, v2, sizeof v2, vals[n - 1]), c.step, n, c.seconds, c.drop_pct, 2 * c.drop_pct, pz, c.margin,
                     fin, mins, mins == 1 ? "" : "s", tl, sv(S->ax, v4, sizeof v4, g->sclk_off_mhz));
        } else if (c.one_row && n == 1) {   /* 3.1.0: a Quick tune Test of one power limit */
            char ab[300] = "";
            if (c.start > g->cap_default_w)
                snprintf(ab, sizeof ab, " It is ABOVE the factory limit (%d W), at most the limit the card has now (%d W): Start asks you to type %d to "
                         "confirm it.", g->cap_default_w, g->cap_w, c.start);
            snprintf(t, sizeof t, "Test of one power limit: %s, %d s of GPU Burnin. It is measured (speed, power drawn, work per watt); a Test "
                     "suggests nothing.%s\nAt most about %d minute%s of full GPU load; it stops at the temperature limit, %s. The card ends on "
                     "the values it has now (%s).", sv(S->ax, v1, sizeof v1, vals[0]), c.seconds, ab, mins, mins == 1 ? "" : "s", tl,
                     sv(S->ax, v4, sizeof v4, g->cap_w));
        } else if (c.start > b.origin) {   /* 3.1.0: the tick's start above factory (typed at Start) */
            snprintf(t, sizeof t, "Power limits: %s down to %s in %d W steps (%d rows), %d s of GPU Burnin each; every row runs. It starts ABOVE "
                     "the factory limit (%d W), at most at the limit the card has now (%d W): the rows above %d W run the card above factory, and "
                     "Start asks you to type %d to confirm it. It only goes down from there.\nSuggestion: the row below the factory limit that "
                     "does the most work per watt while keeping %d %% of the first row's speed (%d W). SRS never suggests more power than "
                     "factory.\nFinal check: %s.\nAt most about %d minute%s of full GPU load; a row stops at the temperature limit, %s. The card "
                     "ends on the values it has now (%s).",
                     sv(S->ax, v1, sizeof v1, vals[0]), sv(S->ax, v2, sizeof v2, vals[n - 1]), c.step, n, c.seconds, g->cap_default_w, g->cap_w,
                     g->cap_default_w, c.start, c.share_pct, c.start, fin, mins, mins == 1 ? "" : "s", tl, sv(S->ax, v4, sizeof v4, g->cap_w));
        } else {
            char ab[500] = "";
            if (g->cap_w > g->cap_default_w)   /* (as the runner says it: 3.0 phase 8 triple check) */
                snprintf(ab, sizeof ab, "\nThe card's limit now (%d W) is above its factory limit (%d W): the table starts at %d W and the share of "
                         "full speed is measured against %d W, not %d W. At the end SRS's GPU service puts %d W back - your start value, above "
                         "factory, not a suggestion (it may read up to one percent step lower).", g->cap_w, g->cap_default_w, b.origin, b.origin,
                         g->cap_w, g->cap_w);
            snprintf(t, sizeof t, "Power limits: %s down to %s in %d W steps (%d rows), %d s of GPU Burnin each; every row runs. Never a value "
                     "above %d W (the lower of the limit now, %d W, and the factory limit, %d W).\nSuggestion: the row that does the most work per "
                     "watt while keeping %d %% of the first row's speed. SRS never suggests more power.\nFinal check: %s.\nAt most about %d "
                     "minute%s of full GPU load; a row stops at the temperature limit, %s. The card ends on the values it has now (%s).%s",
                     sv(S->ax, v1, sizeof v1, vals[0]), sv(S->ax, v2, sizeof v2, vals[n - 1]), c.step, n, c.seconds, b.origin, g->cap_w, g->cap_default_w,
                     c.share_pct, fin, mins, mins == 1 ? "" : "s", tl, sv(S->ax, v4, sizeof v4, g->cap_w), ab);
        }
    } else
    if (ok && n > 0) {
        char fin[200], tl[160];
        if (g->junction_c >= 0 || g->edge_c >= 0) snprintf(tl, sizeof tl, "%s %d C", g->junction_c >= 0 ? "hotspot (junction)" : "edge", gtune_search_limit_get());
        else snprintf(tl, sizeof tl, "%d C - but this card reports no temperature, so the limit cannot stop a step", gtune_search_limit_get());
        if (c.final_s) snprintf(fin, sizeof fin, "%d minute%s of load at the suggestion, in 60 s load / 15 s pause cycles (Options: Final check (minutes))", (c.final_s + 59) / 60,
                                (c.final_s + 59) / 60 == 1 ? "" : "s");
        else snprintf(fin, sizeof fin, "none - the result will say \"not checked\"");
        char dp[400] = "", v5[24], ld[400] = "";
        if (c.pulse_on_s > 0) {   /* 4.2.1: the pulsed load, in the plan's words */
            bs_load_text(&c, ld + 1, sizeof ld - 1);
            ld[0] = '\n';
            if (ld[1] == 'l') ld[1] = 'L';
            strncat(ld, ".", sizeof ld - strlen(ld) - 1);
        }
        if (c.stop < BS_DEEP_CONFIRM_MV)
            snprintf(dp, sizeof dp, "\nThe last value is past %d mV: Start asks you to type it (%d) to confirm. Values that deep crash the PC more "
                     "often; SRS's GPU service writes them only because the administrator moved its floor (to %s).", BS_DEEP_CONFIRM_MV, c.stop,
                     sv(S->ax, v5, sizeof v5, b.floor));
        snprintf(t, sizeof t, "Values: %s to %s in %d mV steps (%d steps), %d s of GPU Burnin each, stop at the first failure.\n"
                 "Suggestion: the deepest value that passed, %d mV back toward factory - never deeper than %s%s.%s%s\n"
                 "Final check: %s.\nAt most about %d minute%s of full GPU load; a step stops at the temperature limit, %s. "
                 "The card ends on the values it has now (%s).",
                 sv(S->ax, v1, sizeof v1, vals[0]), sv(S->ax, v2, sizeof v2, vals[n - 1]), c.step, n, c.seconds, c.margin, sv(S->ax, v3, sizeof v3, b.suggest_floor),
                 b.suggest_floor < BS_DEEP_CONFIRM_MV ? " (the administrator's floor)" : "", dp, ld,
                 fin, (n * c.seconds + c.final_s + 59) / 60, (n * c.seconds + c.final_s + 59) / 60 == 1 ? "" : "s", tl, sv(S->ax, v4, sizeof v4, g->vo_mv));
    } else snprintf(t, sizeof t, "This search cannot run with these numbers: %s.", why);
    gtk_label_set_text(GTK_LABEL(S->nums), t);
    gtk_widget_set_sensitive(S->b_start, ok && n > 0 && !S->following && !S->blocked && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->saved)) &&
                                         (!S->lact_offer || gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->lact_tick))));
}
static void on_opt(GtkWidget *w, gpointer d) { (void)w; nums_update(d); }
static void on_above(GtkToggleButton *t, gpointer d)
{
    sgui *S = d;
    (void)t;
    if (S->following) return;
    power_boxes(S, S->idx >= 0 ? &S->st->gpu[S->idx] : NULL, 1);
    nums_update(S);
}

/* ------------------------------------------------------------------ history */
static void hist_fill(sgui *S)
{
    bs_record *r = g_new0(bs_record, 100);
    int n = gtr_history_list(r, 100), i;
    gtk_list_store_clear(S->hist);
    for (i = 0; i < n; i++) {
        GtkTreeIter it;
        char range[60], st[24], a[24], b[24];
        if (gtr_run_is_test(r[i].run)) continue;   /* (owner) Quick tune's tests are in its own history, not offered as searches */
        snprintf(st, sizeof st, "%.16s", r[i].started);
        if (strlen(st) > 10) st[10] = ' ';
        {   /* (every search's runs are listed; each in its own unit) */
            int rax = bs_axis_find(r[i].kind) >= 0 ? bs_axis_find(r[i].kind) : BS_AX_VOLTAGE;
            snprintf(range, sizeof range, "%s to %s, %d s", sv(rax, a, sizeof a, r[i].start),
                     sv(rax, b, sizeof b, r[i].last_value != BS_NONE ? r[i].last_value : r[i].stop), r[i].seconds);   /* (the last planned value) */
        }
        gtk_list_store_append(S->hist, &it);
        gtk_list_store_set(S->hist, &it, HC_STARTED, st, HC_CARD, r[i].card, HC_RANGE, range, HC_RESULT, r[i].summary, -1);
    }
    g_free(r);
}

/* ------------------------------------------------------------------ the card and the note */
static int run_axis(const char *run);
static void follow(sgui *S, const char *run);
/* 3.1: the temperature limit box: 70 .. the highest for this card (gtr_limit_max: its critical temperature minus 5 C, at most
   110; 100 without one), set to the remembered value (never past this card's highest) without asking anything */
static void limit_box(sgui *S, const gtune_gpu *g)
{
    int crit = -1, mx = 100, v = gtune_search_limit_get();
    const char *sn = "hotspot (junction)";
    char t[400];
    if (!S->o_limit) return;
    if (g) mx = gtr_limit_max(g, &crit, &sn);
    if (v > mx) v = mx;
    S->limit_asking++;   /* (setting the box is not a choice: no question) */
    gtk_spin_button_set_range(GTK_SPIN_BUTTON(S->o_limit), 70, mx);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_limit), v);
    S->limit_asking--;
    if (crit > 0) snprintf(t, sizeof t, "70 to %d C: this card's own critical %s temperature is %d C. Above 100 C you type the value to confirm it.", mx, sn, crit);
    else snprintf(t, sizeof t, "70 to 100 C (this card reports no critical temperature)");
    gtk_label_set_text(GTK_LABEL(S->o_limit_note), t);
}

/* the page's header: the card, and its value of this page's setting - read from the card while no search runs; while
   one runs, the value it started from and the one the search has the card on now (3.1.0, one builder for both) */
static void card_head(sgui *S, const gtune_gpu *g)
{
    char t[900], v[24], v2[24], now[120] = "";
    if (!g) return;
    if (S->following && S->hd_have) {
        if (S->hd_now == BS_NONE) snprintf(now, sizeof now, " (the search runs)");
        else if (S->hd_mode == 1) snprintf(now, sizeof now, ", now %s (final check)", sv(S->ax, v2, sizeof v2, S->hd_now));
        else if (S->hd_mode == 2) snprintf(now, sizeof now, ", now %s (stepped back)", sv(S->ax, v2, sizeof v2, S->hd_now));
        else snprintf(now, sizeof now, ", now %s (step %d of %d)", sv(S->ax, v2, sizeof v2, S->hd_now), S->hd_index, S->hd_total);
        snprintf(t, sizeof t, "%s  (%s, PCI %s)  -  %s: started at %s%s", g->name, g->card, g->pci, S->A->what,
                 S->hd_start == BS_NONE ? "(not known)" : sv(S->ax, v, sizeof v, S->hd_start), now);
    } else snprintf(t, sizeof t, "%s  (%s, PCI %s)  -  %s now %s", g->name, g->card, g->pci, S->A->what,
                    sv(S->ax, v, sizeof v, S->ax == BS_AX_CLOCK ? g->sclk_off_mhz : S->ax == BS_AX_POWER ? g->cap_w :
                                           S->ax == BS_AX_VRAM ? g->mclk_max_mhz : g->vo_mv));
    gtk_label_set_text(GTK_LABEL(S->card), t);
}
static void card_head_now(sgui *S) { card_head(S, S->st && S->idx >= 0 && S->idx < S->st->ngpu ? &S->st->gpu[S->idx] : NULL); }

static void refresh(sgui *S)
{
    gtune_status *st = g_new0(gtune_status, 1);
    const gtune_gpu *g;
    char t[900], why[900], when[40];
    int cv, ended;
    gtune_read(st, 0);
    g_free(S->st);
    S->st = st;
    S->idx = S->pci[0] ? gtune_find_pci(st, S->pci) : -1;
    if (S->idx < 0) S->idx = gtune_pick(st);
    g = S->idx >= 0 ? &st->gpu[S->idx] : NULL;
    if (g) snprintf(S->pci, sizeof S->pci, "%s", g->pci);
    limit_box(S, g);
    if (g) card_head(S, g);
    else {
        snprintf(t, sizeof t, "%s", st->testmode ? "Test mode: the real graphics card is not read" : "No graphics card found");
        gtk_label_set_text(GTK_LABEL(S->card), t);
    }
    if (g && gtr_crash_get(g->pci, S->ax, &cv, when, sizeof when, &ended)) {
        char cvt[24];
        const char *side = S->A->dir < 0 ? "above" : "below";
        sv(S->ax, cvt, sizeof cvt, cv);
        if (cv == 0) snprintf(cvt, sizeof cvt, "%s%d %s", S->A->sign ? "+" : "", cv, S->A->unit);   /* ("+0 mV", as the runner writes it) */
        if (cv == BS_UNKNOWN)
            snprintf(t, sizeof t, "The last search did not finish, at a value SRS cannot read (its note is damaged). SRS cannot tell how that "
                     "search ended. No search starts until you forget it. That value was NOT proven safe.");
        else if (ended == GTR_ENDED_PAUSED)   /* killed (or a lock-up) while it waited at the suggested cap (3.0 phase 8 triple check) */
            snprintf(t, sizeof t, "The last search did not finish: it waited at the suggested cap with the card on %s (since %s). %s The next "
                     "search stops one step %s it. That value was NOT proven safe.", cvt, when, gtr_ended_words(ended), side);
        else if (ended != GTR_ENDED_LOCKUP)   /* it ended, but the card was not confirmed off that value (3.0 phase 6 review 3) */
            snprintf(t, sizeof t, "The last search ended while the card was on %s (that step began %s). %s The next search stops one step "
                     "%s it. That value was NOT proven safe.", cvt, when, gtr_ended_words(ended), side);
        else
            snprintf(t, sizeof t, "The last search did not finish: the step at %s was running (it began %s). %s The next search stops one step "
                     "%s it. That value was NOT proven safe.", cvt, when, gtr_ended_words(ended), side);
        gtk_label_set_text(GTK_LABEL(S->crash), t);
        gtk_widget_set_visible(S->crash, TRUE);
        gtk_widget_set_visible(S->b_forget, TRUE);
    } else { gtk_widget_set_visible(S->crash, FALSE); gtk_widget_set_visible(S->b_forget, FALSE); }
    why[0] = 0;
    if (!S->following) {
        /* LACT runs (the window sees its socket, or the service's automatic-return answer is "test-anyway") */
        int lact = st->lact.running || (g && !strcmp(g->svc_auto_return, "test-anyway"));
        S->lact_offer = 0;
        if (g && srs_runenv_get()->sandbox && !gtune_can_write(st, S->idx, why, sizeof why)) { /* inside a sandbox: why says it, before the agreement */ }
        else if (!gtune_agreement_get(NULL, 0)) snprintf(why, sizeof why, "Accept the GPU tuning agreement first (Try a setting: Unlock GPU tuning...).");
        else if (g && !gtune_can_write(st, S->idx, why, sizeof why)) { /* why says it */ }
        else if (g && lact && !g->svc_allow_lact) bw_lact_words(0, 1, why, sizeof why);   /* (owner F7: where to allow it) */
        else if (g && lact && strcmp(g->svc_auto_return, "yes") && strcmp(g->svc_auto_return, "test-anyway"))
            snprintf(why, sizeof why, "No automatic return for this card now, not even as a test while LACT runs (%s): a search needs it, so it "
                     "does not start. Go back to factory settings first (Try a setting, with Test anyway).",
                     g->svc_auto_why[0] ? g->svc_auto_why : "SRS's GPU service could not put its values back");
        else if (g && lact) S->lact_offer = 1;   /* the tick: Start only with it (owner F7) */
        else if (g && strcmp(g->svc_auto_return, "yes"))
            snprintf(why, sizeof why, "No automatic return for this card now (%s): a search needs it, so it does not start. Go back to factory "
                     "settings first.", g->svc_auto_why[0] ? g->svc_auto_why : "SRS's GPU service could not put its values back");
        S->blocked = why[0] != 0;
        gtk_label_set_text(GTK_LABEL(S->why), why);
        gtk_widget_set_visible(S->why, why[0] != 0);
        if (!S->lact_offer && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->lact_tick))) {   /* never kept past its moment */
            g_signal_handlers_block_by_func(S->lact_tick, G_CALLBACK(on_opt), S);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->lact_tick), FALSE);
            g_signal_handlers_unblock_by_func(S->lact_tick, G_CALLBACK(on_opt), S);
        }
        gtk_widget_set_visible(S->lact_box, S->lact_offer);
    }
    if (S->above_box && !(g && S->ax == BS_AX_POWER && !S->following)) gtk_widget_set_visible(S->above_box, FALSE);
    if (g && S->ax == BS_AX_CLOCK && g->r_sclk[1] != GTN_NONE && !S->following) {   /* 0 .. the service's ceiling (the pause asks at the cap) */
        int hi = g->svc_ceiling_mhz != GTN_NONE ? g->svc_ceiling_mhz : 1000;
        if (g->r_sclk[1] < hi) hi = g->r_sclk[1];
        if (hi < 0) hi = 0;
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(S->o_to), 0, hi);
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(S->o_start), 0, hi);
        if (!S->ranged) {   /* once: from the offset the card has now (design 4.6), up to the ceiling */
            S->ranged = 1;
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_start), g->sclk_off_mhz != GTN_NONE && g->sclk_off_mhz > 0 && g->sclk_off_mhz <= hi ? g->sclk_off_mhz : 0);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_to), hi);
        }
    } else if (g && S->ax == BS_AX_POWER && g->cap_w != GTN_NONE && g->cap_min_w != GTN_NONE && g->cap_default_w != GTN_NONE && !S->following) {
        power_boxes(S, g, 0);   /* (never above the limit now; above factory only with the tick, typed at Start) */
    } else if (g && S->ax == BS_AX_VRAM && g->r_mclk[0] != GTN_NONE && g->r_mclk[1] != GTN_NONE && g->mclk_max_mhz != GTN_NONE && !S->following) {
        int lo = g->r_mclk[0], hi = g->r_mclk[1];   /* the driver's range; the start from the card's present memory clock */
        if (g->mclk_min_mhz != GTN_NONE && g->mclk_min_mhz > lo) lo = g->mclk_min_mhz;
        if (lo > hi) lo = hi;
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(S->o_to), lo, hi);
        /* 3.0 phase 9 triple check: the first memory clock never above the one the card has now (the runner refuses it too).
           3.1.0 (the owner's hands-on test, 2026-12-01): never below it either - the box IS the card's memory clock now, every
           time the page is refreshed (a value kept from earlier, or one that slipped lower, never becomes the start) */
        {
            int now = g->mclk_max_mhz >= lo && g->mclk_max_mhz <= hi ? g->mclk_max_mhz : lo;
            gtk_spin_button_set_range(GTK_SPIN_BUTTON(S->o_start), now, now);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_start), now);
            gtk_widget_set_sensitive(S->o_start, FALSE);
        }
        if (!S->ranged) {
            S->ranged = 1;
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_to), hi);
        }
    } else
    if (S->ax == BS_AX_VOLTAGE && g && g->r_vo[0] != GTN_NONE && !S->following) {   /* the Last value never offers more than the service and the driver allow */
        /* (3.0, "follow the moved floor": down to the administrator's floor - before, never past the suggested -110 mV; a
           Last value past -110 mV asks for the typed value at Start) */
        int deep = g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : -110;
        if (g->r_vo[0] > deep) deep = g->r_vo[0];
        if (deep > 0) deep = 0;
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(S->o_to), deep, 0);
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(S->o_start), deep, 0);
    }
    nums_update(S);
    if (why[0]) gtk_widget_set_sensitive(S->b_start, FALSE);
    if (!S->following) {   /* 3.0 phase 8 triple check: a search started elsewhere (the command line) */
        char run[64];
        int pid, ax;
        S->seen_run[0] = 0;
        int rr = gtr_running(&pid, run, sizeof run) && run[0] && strcmp(run, S->ended_run);
        ax = rr ? run_axis(run) : -1;
        if (g_slog && rr) { fprintf(g_slog, "refresh: %s runs, %s\n", run, ax >= 0 ? bs_axes[ax].id : "its kind is not known yet"); fflush(g_slog); }   /* (tests) */
        if (rr && ax >= 0) {
            /* (a search whose kind is not known yet - it has just taken the lock - is looked at again a second later) */
            snprintf(S->seen_run, sizeof S->seen_run, "%s", run);
            if (ax == S->ax) follow(S, run);
            else {
                char t[400];
                snprintf(t, sizeof t, "%s is running now (%s, one search at a time): its own page shows it. This search can start when it has ended.",
                         bs_axes[ax].title, run);
                gtk_label_set_text(GTK_LABEL(S->why), t);
                gtk_widget_set_visible(S->why, TRUE);
                S->blocked = 1;   /* (owner F7: a number changed now does not turn Start on) */
                gtk_widget_set_sensitive(S->b_start, FALSE);
            }
        }
    }
}

/* every second while the page follows nothing: a search that appeared (or ended) since the last look refreshes the page */
static gboolean watch_tick(gpointer d)
{
    sgui *S = d;
    char run[64];
    int pid, r;
    if (S->dead) { S->watch = 0; return G_SOURCE_REMOVE; }
    if (S->following || S->hold) return G_SOURCE_CONTINUE;
    r = gtr_running(&pid, run, sizeof run) && run[0] && strcmp(run, S->ended_run);
    if (r ? strcmp(run, S->seen_run) != 0 : S->seen_run[0] != 0) {
        if (g_slog) { fprintf(g_slog, "watch: %s %s\n", r ? "a search runs:" : "the search has ended", r ? run : S->seen_run); fflush(g_slog); }   /* (tests) */
        refresh(S);
    }
    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ following a run */
static void row_text(sgui *S, const bs_event *e, const char *res)
{
    char v[24], secs[24] = "", hot[24] = "", pw[24] = "", sp[24] = "";
    if (!S->have_cur) return;
    if (e->seconds > 0 || e->kind == BSE_RESULT || e->kind == BSE_FINAL_RESULT) snprintf(secs, sizeof secs, "%d s", e->seconds);
    if (e->hot_c != BS_NONE) snprintf(hot, sizeof hot, "%d C", e->hot_c);
    if (e->power_w != BS_NONE) snprintf(pw, sizeof pw, "%d W", e->power_w);
    if (S->ax == BS_AX_VRAM) { if (e->bw > 0) snprintf(sp, sizeof sp, "%.1f GB/s", e->bw); }   /* (3.0 phase 9: the bandwidth) */
    else if (e->gflops >= 0) snprintf(sp, sizeof sp, "%.0f GFLOPS", e->gflops);
    gtk_list_store_set(S->steps, &S->cur, SC_VALUE, sv(S->ax, v, sizeof v, e->value), SC_RESULT, res, -1);
    if (secs[0]) gtk_list_store_set(S->steps, &S->cur, SC_SECONDS, secs, -1);
    if (hot[0]) gtk_list_store_set(S->steps, &S->cur, SC_HOT, hot, -1);
    if (pw[0]) gtk_list_store_set(S->steps, &S->cur, SC_POWER, pw, -1);
    if (sp[0]) gtk_list_store_set(S->steps, &S->cur, SC_SPEED, sp, -1);
}

/* the search did not start: nothing was changed by it. Which values the card is on now, and - when Start ended Try a
   setting's session first (the card keeps what was tried there) - how to put it back */
static void not_started(sgui *S, const char *why)
{
    char t[1600], vals[400] = "";
    gtune_status *st = g_new0(gtune_status, 1);
    int i;
    gtune_read(st, 0);
    if ((i = gtune_find_pci(st, S->pci)) >= 0) {
        const gtune_gpu *g = &st->gpu[i];
        char a[24];
        size_t l = (size_t)snprintf(vals, sizeof vals, "voltage offset %s", g->vo_mv == GTN_NONE ? "not known" : sv(BS_AX_VOLTAGE, a, sizeof a, g->vo_mv));
        if (g->sclk_off_mhz != GTN_NONE) l += (size_t)snprintf(vals + l, sizeof vals - l, ", clock offset %+d MHz", g->sclk_off_mhz);
        if (g->mclk_max_mhz != GTN_NONE) l += (size_t)snprintf(vals + l, sizeof vals - l, ", memory clock %d MHz", g->mclk_max_mhz);
        if (g->cap_w != GTN_NONE) snprintf(vals + l, sizeof vals - l, ", power limit %d W", g->cap_w);
    }
    g_free(st);
    snprintf(t, sizeof t, "The search did not start (nothing was changed by it)%s%s. The card is on: %s.%s", why && *why ? ": " : "", why ? why : "",
             vals[0] ? vals : "(SRS could not read it)",
             S->trial_kept ? " These are the values you tried in Try a setting: its session was ended (keeping them) so the search could start. "
                             "To put the card back: Try a setting, Go back to how it was... (or Go back to factory settings...), or "
                             "sysreport-search burner restore start (or restore stock)." : "");
    gtk_widget_set_visible(S->runbox, TRUE);   /* (the status line lives there; a fresh page has it hidden) */
    gtk_label_set_text(GTK_LABEL(S->status), t);
    cls(S->status, "burner-orange", S->trial_kept);
    S->trial_kept = 0;
}

/* 3.1.0 (owner): the final check's whole progress on the status line - load i of N, how many passed, the pause, about how
   long it still takes - and where its length is set (it looked endless: the row's "56 s of 60" began again every load) */
static void fc_status(sgui *S, double in_load_s, int pausing)
{
    char t[500], v[24];
    size_t l;
    bs_final_progress(t, sizeof t, sv(S->ax, v, sizeof v, S->value), S->fc_index, S->fc_total, S->fc_pass, S->fc_on, S->fc_off, in_load_s, pausing);
    l = strlen(t);
    if (!(pausing && S->fc_index >= S->fc_total)) snprintf(t + l, sizeof t - l, " Its length: Options, Final check (minutes).");
    gtk_label_set_text(GTK_LABEL(S->status), t);
}

static gboolean pause_idle(gpointer d);
static void on_event(sgui *S, const bs_event *e)
{
    char t[1600], v[24], v2[24];
    switch (e->kind) {
    case BSE_START:
        gtk_list_store_clear(S->steps);
        S->have_cur = 0;
        S->npt = 0;
        S->nhill = 0;
        S->total = e->total;
        S->hd_have = 1;   /* (3.1.0) the header: the value the search started from */
        S->hd_start = e->start_value;
        S->hd_now = BS_NONE;
        S->in_final = S->fc_index = S->fc_total = S->fc_pass = 0;
        S->fc_on = e->final_load_s > 0 ? e->final_load_s : 0;   /* (0: an older runner's log - no time left is said) */
        S->fc_off = e->final_pause_s > 0 ? e->final_pause_s : 0;
        card_head_now(S);
        snprintf(t, sizeof t, "Search started: %d values, %d s each.", e->total, e->seconds);
        gtk_label_set_text(GTK_LABEL(S->status), t);
        gtk_label_set_text(GTK_LABEL(S->result), "");
        break;
    case BSE_STEP: case BSE_FINAL:
        gtk_list_store_append(S->steps, &S->cur);
        S->have_cur = 1;
        S->value = e->value;
        S->seconds = e->seconds;
        S->in_final = e->kind == BSE_FINAL;
        S->hd_now = e->value;
        S->hd_mode = S->in_final;
        S->hd_index = e->index;
        S->hd_total = e->total;
        card_head_now(S);
        if (S->in_final) {
            char res[80];
            S->fc_index = e->index;
            S->fc_total = e->total;
            snprintf(res, sizeof res, "final check: load %d of %d running", e->index, e->total);
            row_text(S, e, res);
            gtk_list_store_set(S->steps, &S->cur, SC_SECONDS, "", -1);
            fc_status(S, 0, 0);
            break;
        }
        row_text(S, e, "running");
        gtk_list_store_set(S->steps, &S->cur, SC_SECONDS, "", -1);
        snprintf(t, sizeof t, "Step %d of %d: %s", e->index, e->total, sv(S->ax, v, sizeof v, e->value));
        gtk_label_set_text(GTK_LABEL(S->status), t);
        break;
    case BSE_SAMPLE:
        if (S->npt < SG_MAXPT) { S->pt_t[S->npt] = e->t_s; S->pt_g[S->npt] = S->ax == BS_AX_VRAM ? e->bw : e->gflops; S->pt_v[S->npt] = e->value; S->npt++; }
        if (S->have_cur) {
            char res[80];
            if (S->in_final) {   /* 3.1.0: which load, not only its seconds (they begin again with every load) */
                snprintf(res, sizeof res, "final check: load %d of %d: %.0f s of %d", S->fc_index, S->fc_total, e->step_t_s < 0 ? 0 : e->step_t_s, S->seconds);
                fc_status(S, e->step_t_s, 0);
            } else snprintf(res, sizeof res, "running: %.0f s of %d", e->step_t_s < 0 ? 0 : e->step_t_s, S->seconds);
            row_text(S, e, res);
        }
        gtk_widget_queue_draw(S->plot);
        break;
    case BSE_RESULT: case BSE_FINAL_RESULT: {
        char res[200], fpre[64] = "";
        if (e->kind == BSE_FINAL_RESULT) {   /* 3.1.0: which load of the final check (a failure in the pause after one has no index) */
            if (e->index > 0) snprintf(fpre, sizeof fpre, "final check: load %d of %d%s", e->index, e->total, e->verdict == BSV_PASS ? " " : ": ");
            else snprintf(fpre, sizeof fpre, "final check, the pause after load %d: ", S->fc_index);
        }
        snprintf(res, sizeof res, "%s%s", fpre,
                 e->verdict == BSV_PASS ? "passed" : e->verdict == BSV_LIMIT ? "refused (a limit)" : e->verdict == BSV_FAIL ? bs_failure_words(e->failure) : bs_failure_words(e->failure));
        if (e->verdict == BSV_FAIL && (!strcmp(e->failure, "speed-drop") || !strcmp(e->failure, "bandwidth-flat") || !strcmp(e->failure, "bandwidth-fell")))
            snprintf(res, sizeof res, "ENDS HERE: %s", bs_failure_words(e->failure));
        else
        if (e->verdict == BSV_FAIL) { char up[200]; snprintf(up, sizeof up, "FAILED: %s", res); snprintf(res, sizeof res, "%s", up); }
        if (e->verdict == BSV_PASS && e->kind == BSE_RESULT && S->ax == BS_AX_POWER && e->watts > 0 && e->gflops > 0)
            snprintf(res, sizeof res, "passed: %.3f GFLOPS/W", e->gflops / e->watts);   /* (the draw is in the Power column: the
                                                                                           row stays narrow enough for Speed) */
        if (S->have_cur) row_text(S, e, res);
        if (e->kind == BSE_FINAL_RESULT && e->verdict == BSV_PASS && e->index > 0) {   /* 3.1.0: the pause, and what comes next */
            S->fc_pass++;
            S->fc_index = e->index;
            if (e->total > 0) S->fc_total = e->total;
            fc_status(S, -1, 1);
        }
        if (S->ax == BS_AX_VRAM && e->kind == BSE_RESULT && e->bw > 0 && S->nhill < BS_MAX_STEPS) {   /* the hill: one point per step */
            S->hill_v[S->nhill] = e->value;
            S->hill_bw[S->nhill] = e->bw;
            S->hill_ok[S->nhill] = e->verdict == BSV_PASS;
            S->nhill++;
            gtk_widget_queue_draw(S->plot);
        }
        break; }
    case BSE_WAIT:
        snprintf(t, sizeof t, "Waiting until both reset watches have been quiet for %d s (nothing is written meanwhile)...", e->seconds);
        gtk_label_set_text(GTK_LABEL(S->status), t);
        break;
    case BSE_BACK:
        if (e->ok) {
            snprintf(t, sizeof t, "Stepped back to %s, the last value that passed.", sv(S->ax, v, sizeof v, e->value));
            S->hd_now = e->value;   /* (3.1.0: the header follows the card) */
            S->hd_mode = 2;
            card_head_now(S);
        }
        else if (e->skipped)   /* (RTM review L85: on purpose, not a failure) */
            snprintf(t, sizeof t, "No step back to %s: another program changed or staged another of the card's values, and a step back would "
                     "send it to the card too. The search's tuning session puts every start value back at the end.", sv(S->ax, v, sizeof v, e->value));
        else snprintf(t, sizeof t, "Could NOT step back to %s (%s). The search's tuning session puts the start values back at the end.",
                      sv(S->ax, v, sizeof v, e->value), e->detail[0] ? e->detail : "no reason given");
        gtk_label_set_text(GTK_LABEL(S->status), t);
        break;
    case BSE_PAUSE:   /* 3.0 phase 8: the search waits at the suggested cap for the typed number */
        S->paused = 1;
        S->pause_to = e->to;
        S->pause_cap = e->cap;
        S->pause_next = e->value;
        S->pause_wait_s = e->wait_s;
        snprintf(t, sizeof t, "PAUSED at the suggested cap (%s). The search goes past it only if you type %d (its last value) - Answer the "
                 "pause... Without an answer in %d minutes it ends here.", sv(S->ax, v, sizeof v, e->cap), e->to, (e->wait_s + 59) / 60);
        gtk_label_set_text(GTK_LABEL(S->status), t);
        cls(S->status, "burner-orange", 1);
        gtk_widget_set_visible(S->b_pause, TRUE);
        g_idle_add(pause_idle, S);   /* (not from inside the timer: the page goes on following the log behind the dialog) */
        break;
    case BSE_PAUSE_END:
        S->paused = 0;
        gtk_widget_set_visible(S->b_pause, FALSE);
        cls(S->status, "burner-orange", 0);
        gtk_label_set_text(GTK_LABEL(S->status), e->confirmed ? "Confirmed: the search goes on past the suggested cap." :
                           e->text[0] ? e->text : "The search ends at the suggested cap.");
        if (S->pause_open && g_sdlg) gtk_dialog_response(GTK_DIALOG(g_sdlg), GTK_RESPONSE_CANCEL);   /* the question is over */
        break;
    case BSE_END:
        S->ended = 1;
        S->paused = 0;
        gtk_widget_set_visible(S->b_pause, FALSE);
        if (S->pause_open && g_sdlg) gtk_dialog_response(GTK_DIALOG(g_sdlg), GTK_RESPONSE_CANCEL);
        if (!strcmp(e->ending, "not-started")) {   /* it never changed the card: no "back on the start values" to confirm */
            gtk_label_set_text(GTK_LABEL(S->result), "");
            not_started(S, e->text);
            break;
        }
        S->trial_kept = 0;
        if (e->have_suggestion && S->ax == BS_AX_POWER) {
            const char *w = strstr(e->text, "); ");   /* the runner's numbers: "suggested 250 W (checked); 0.480 GFLOPS per watt at ..." */
            snprintf(t, sizeof t, "Suggested: power limit %s (%s). %s\nSRS keeps this result: on the Profiles page, Import a search result... saves "
                     "it as a profile (only this value), which you can apply, use at start-up%s or save for LACT. To try it now: Try a setting, "
                     "power limit %s, Apply. SRS never suggests more power.", sv(S->ax, v, sizeof v, e->suggestion),
                     e->checked ? "checked by the final check" : "NOT checked", w ? w + 3 : "", e->checked ? "" : " (only when checked)",
                     sv(S->ax, v2, sizeof v2, e->suggestion));
        } else if (e->have_suggestion && S->ax == BS_AX_VRAM) {
            int k, best = -1;
            char bb[80] = "";
            /* the runner's best is its last good value (every pass beats the best before it); else the highest, the later of two
               that round alike (3.0 phase 9 triple check: two passes of the same rounded bandwidth named the suggestion itself) */
            for (k = 0; k < S->nhill; k++) if (S->hill_ok[k] && e->have_good && S->hill_v[k] == e->last_good) best = k;
            if (best < 0) for (k = 0; k < S->nhill; k++) if (S->hill_ok[k] && (best < 0 || S->hill_bw[k] >= S->hill_bw[best])) best = k;
            if (best >= 0) snprintf(bb, sizeof bb, " Best bandwidth: %.1f GB/s at %s.", S->hill_bw[best], sv(S->ax, v2, sizeof v2, S->hill_v[best]));
            snprintf(t, sizeof t, "Suggested: memory clock %s (%s), one step below the step with the best bandwidth.%s\nSRS keeps this result: on "
                     "the Profiles page, Import a search result... saves it as a profile (only this value), which you can apply, use at "
                     "start-up%s or save for LACT. To try it now: Try a setting, video memory speed %s, Apply.", sv(S->ax, v, sizeof v, e->suggestion),
                     e->checked ? "checked by the final check" : "NOT checked", bb, e->checked ? "" : " (only when checked)", sv(S->ax, v, sizeof v, e->suggestion));
        } else if (e->have_suggestion && S->ax == BS_AX_CLOCK)
            snprintf(t, sizeof t, "Suggested: %s (%s). Highest value that passed: %s.%s\nSRS keeps this result: on the Profiles page, Import a search "
                     "result... saves it as a profile (only this value), which you can apply%s. To try it now: Try a setting, core clock offset "
                     "%s, Apply.", sv(S->ax, v, sizeof v, e->suggestion), e->checked ? "checked by the final check" : "NOT checked",
                     sv(S->ax, v2, sizeof v2, e->last_good),
                     e->past_cap && e->suggestion > 500 ? " It is ABOVE the suggested cap (+500 MHz): you confirmed going past it at the pause. "
                     "Applying it asks for the typed number again, and it cannot be used at start-up or saved for LACT." : "",
                     e->past_cap && e->suggestion > 500 ? "" : e->checked ? ", use at start-up or save for LACT" : ", use at start-up (only when checked) or save for LACT",
                     sv(S->ax, v, sizeof v, e->suggestion));
        else if (e->have_suggestion)
            snprintf(t, sizeof t, "Suggested: %s (%s). Deepest value that passed: %s.\nSRS keeps this result: on the Profiles page, Import a search "
                     "result... saves it as a profile (only this value), which you can apply, use at start-up%s or save for LACT. To try it now: Try a "
                     "setting, voltage offset %s, Apply.", sv(S->ax, v, sizeof v, e->suggestion),
                     e->checked ? "checked by the final check" : "NOT checked", sv(S->ax, v2, sizeof v2, e->last_good),
                     e->checked ? "" : " (only when checked)", sv(S->ax, v, sizeof v, e->suggestion));
        else if (e->have_partial && e->final_total > 0) {
            /* 3.1.0 (the owner stopped a final check twice after its loads had passed): how far the final check got, that
               a partial suggestion is no search result (Import a search result... cannot take it: the safety rule), how
               to use it anyway, and where the final check's length is set */
            char how[80], dur[80] = "", v3[24];
            int per = S->fc_on > 0 ? S->fc_on + 5 : 0;
            /* why the final check ended: its own field (review of 0031b1d: after steps that ended on a failing value the
               runner keeps "failure" = that step's reason, so a Stop read "ended without a verdict (wrong results)");
               an older runner's log has only "failure" */
            const char *fe = e->final_end[0] ? e->final_end : e->failure;
            if (!strcmp(fe, "stopped")) snprintf(how, sizeof how, "you stopped it");
            else if (!strcmp(fe, "temperature-limit")) snprintf(how, sizeof how, "it reached the temperature limit");
            else snprintf(how, sizeof how, "it ended without a verdict (%s)", bs_failure_words(fe));
            if (per) {   /* (the nearest minute, as the time left; 3.1.1: under a minute said so - a final check of a few seconds,
                            set on the command line, read "about 0 min") */
                int all_s = e->final_total * per + (e->final_total - 1) * S->fc_off;
                if (all_s < 30) snprintf(dur, sizeof dur, "the whole check takes under a minute; ");
                else snprintf(dur, sizeof dur, "the whole check takes about %d min; ", (all_s + 30) / 60);
            }
            snprintf(t, sizeof t, "No suggestion - the final check did not finish: %d of its %d loads at %s passed before %s (%sits length: Options, "
                     "Final check (minutes)).\nPartial suggestion: %s - PARTIAL, not checked by the whole final check (%s value that passed: %s). "
                     "SRS keeps no search result for a partial suggestion, so Import a search result... on the Profiles page cannot take it. To "
                     "use it anyway: Try a setting, set %s, Apply - then Save current values as... on the Profiles page (not checked). A whole "
                     "search, with its final check to the end, is safer.", e->final_passed, e->final_total, sv(S->ax, v3, sizeof v3, e->partial),
                     how, dur, sv(S->ax, v, sizeof v, e->partial), S->A->far_word, sv(S->ax, v2, sizeof v2, e->last_good),
                     sv(S->ax, v3, sizeof v3, e->partial));
        } else if (e->have_partial)
            snprintf(t, sizeof t, "No suggestion - the search did not finish. Partial suggestion: %s - PARTIAL, not checked by the final check "
                     "(%s value that passed: %s). Use it only with care; a whole search (or a final check) is safer.",
                     sv(S->ax, v, sizeof v, e->partial), S->A->far_word, sv(S->ax, v2, sizeof v2, e->last_good));
        else {   /* the runner's summary begins "no suggestion: ..." (3.0 triple check: not "No suggestion. no suggestion: ...") */
            const char *w = e->text;
            if (!strncmp(w, "no suggestion: ", 15)) w += 15;
            snprintf(t, sizeof t, "No suggestion: %s", w);
        }
        gtk_label_set_text(GTK_LABEL(S->result), t);
        if (e->safe_text[0]) {   /* 3.1.0: a start value had crashed the card: what was put back instead, never "back as it was" */
            snprintf(t, sizeof t, "The search has ended. %s%s", e->safe_text, e->safe_return && !e->returned ?
                     " The card does not read those values yet: check it (Report, or sysreport-search burner status)." : "");
            gtk_label_set_text(GTK_LABEL(S->status), t);
            cls(S->status, "burner-orange", 1);
        } else if (e->returned) {
            gtk_label_set_text(GTK_LABEL(S->status), "The search has ended. The card is back on the values it had when the search began.");
            cls(S->status, "burner-orange", 0);
        } else if (e->service_gone || !strcmp(e->failure, "service-gone")) {
            snprintf(t, sizeof t, "The search has ended: SRS's GPU service stopped running. NOTHING can put the card back until it runs again "
                     "(it reads %s, it had %s). Start the service again, then Try a setting, Go back to how it was... (or sysreport-search "
                     "burner restore start) - or restart the PC: the card then starts on its factory values.",
                     e->end_value == BS_NONE ? "nothing" : sv(S->ax, v, sizeof v, e->end_value), sv(S->ax, v2, sizeof v2, e->start_value));
            gtk_label_set_text(GTK_LABEL(S->status), t);
            cls(S->status, "burner-orange", 1);
        } else {   /* 3.0 triple check: what puts the card back, as the runner read it at the end */
            snprintf(t, sizeof t, "The search has ended, but the card is NOT confirmed back on the values it had when it began (it reads %s, it "
                     "had %s). Check it (Report, or sysreport-search burner status). %s", e->end_value == BS_NONE ? "nothing - is the card gone?" :
                     sv(S->ax, v, sizeof v, e->end_value), sv(S->ax, v2, sizeof v2, e->start_value),
                     !strcmp(e->card_session, "held") ? "SRS's GPU service still holds the search's session, so it puts them back by itself "
                                                         "after its quiet wait." :
                     !strcmp(e->card_session, "none") ? "SRS's GPU service holds no session for this card any more, so nothing will put them "
                                                         "back by itself: Try a setting, Go back to how it was... (or sysreport-search burner "
                                                         "restore start)." :
                     "SRS cannot tell whether anything puts them back by itself.");
            gtk_label_set_text(GTK_LABEL(S->status), t);
            cls(S->status, "burner-orange", 1);
        }
        break;
    case BSE_NOTE:
        if (strstr(e->text, "kernel log cannot be read") || strstr(e->text, "Warning")) { gtk_label_set_text(GTK_LABEL(S->why), e->text); gtk_widget_set_visible(S->why, TRUE); }
        break;
    default: break;
    }
}

/* 3.1.1 (review F4 of 3.1.0): the header's values of a run (hd_*) and the final check's progress (fc_*) belong to that run
   only. Before, they stayed after it ended: the next search's header showed "started at -110 mV, now -130 mV (final
   check)" of the run before until its first event came in */
static void hd_clear(sgui *S)
{
    S->hd_have = 0;
    S->hd_start = S->hd_now = BS_NONE;
    S->hd_mode = S->hd_index = S->hd_total = 0;
    S->in_final = S->fc_index = S->fc_total = S->fc_pass = 0;
}

static void follow_stop(sgui *S)
{
    if (g_slog) { fprintf(g_slog, "follow: stopped (%s, ended %d, gone polls %d)\n", S->run, S->ended, S->gone_polls); fflush(g_slog); }   /* (tests) */
    snprintf(S->ended_run, sizeof S->ended_run, "%s", S->run);
    if (S->pause_open && g_sdlg) gtk_dialog_response(GTK_DIALOG(g_sdlg), GTK_RESPONSE_CANCEL);   /* (3.0 phase 8 triple check) */
    S->paused = 0;
    gtk_widget_set_visible(S->b_pause, FALSE);
    S->following = 0;
    hd_clear(S);   /* (3.1.1: the header reads the card again, never the run that ended) */
    if (S->timer) { g_source_remove(S->timer); S->timer = 0; }
    gtk_widget_set_sensitive(S->b_stop, FALSE);
    hist_fill(S);
    refresh(S);
    if (S->tool) gtune_tool_refresh(S->tool);
}

static gboolean follow_tick(gpointer d)
{
    sgui *S = d;
    FILE *f;
    char *line = NULL;
    size_t cap = 0;
    ssize_t got;
    int pid;
    if (S->dead) { S->timer = 0; return G_SOURCE_REMOVE; }
    if ((f = fopen(S->evp, "r"))) {
        if (S->off) fseek(f, S->off, SEEK_SET);
        while ((got = getline(&line, &cap, f)) > 0) {   /* any length: a line longer than any buffer no longer stops the page */
            bs_event e;
            if (line[got - 1] != '\n') break;   /* half a line: read again next time */
            S->off = ftell(f);
            if (bs_event_parse(line, &e)) on_event(S, &e);   /* (a line too long for an event is skipped) */
        }
        free(line);
        fclose(f);
    }
    if (S->ended) { follow_stop(S); return G_SOURCE_REMOVE; }
    if (g_child.done && g_child.pid) {   /* the runner this window started ended without its last line */
        char *txt = NULL;
        if (g_file_get_contents(g_child.start_txt, &txt, NULL, NULL) && txt && *txt) {
            gtk_label_set_text(GTK_LABEL(S->why), g_strstrip(txt));
            gtk_widget_set_visible(S->why, TRUE);
        }
        g_free(txt);
        g_child.pid = 0;
        /* 3.0 triple check: "did not start" only when the runner said so (exit code 2) - not after a search that ran but
           whose event log this window could not read */
        if (!S->off && WIFEXITED(g_child.status) && WEXITSTATUS(g_child.status) == 2) { not_started(S, NULL); follow_stop(S); return G_SOURCE_REMOVE; }
        if (!S->off) {
            char t[600];
            snprintf(t, sizeof t, "The search has ended (exit code %d), but this window could not read its event log (%s). Its run record and "
                     "burner history say what it did; check the card (Report, or sysreport-search burner status).",
                     WIFEXITED(g_child.status) ? WEXITSTATUS(g_child.status) : -1, S->evp);
            gtk_label_set_text(GTK_LABEL(S->status), t);
            cls(S->status, "burner-orange", 1);
            follow_stop(S);
            return G_SOURCE_REMOVE;
        }
    }
    if (g_child.pid && !g_child.done) S->gone_polls = 0;   /* its own runner still runs: it is not gone (3.0 triple check) */
    else if (!gtr_running(&pid, NULL, 0)) {
        if (++S->gone_polls > 4) {
            gtk_label_set_text(GTK_LABEL(S->status), S->A->dir < 0 ?
                               "The search ended without writing its last line (was it killed?). SRS's GPU service puts the start "
                               "values back by itself after its quiet wait; the next search stops above the step that was running." :
                               "The search ended without writing its last line (was it killed?). SRS's GPU service puts the start "
                               "values back by itself after its quiet wait; the next search stops below the step that was running.");
            S->paused = 0;
            gtk_widget_set_visible(S->b_pause, FALSE);
            follow_stop(S);
            return G_SOURCE_REMOVE;
        }
    } else S->gone_polls = 0;
    return G_SOURCE_CONTINUE;
}

static void follow(sgui *S, const char *run)
{
    snprintf(S->run, sizeof S->run, "%s", run);
    gtr_events_path(run, S->evp, sizeof S->evp);
    S->off = 0;
    S->ended = 0;
    S->gone_polls = 0;
    S->following = 1;
    hd_clear(S);       /* (3.1.1) nothing of the run before: the header reads the card until this run's start event */
    card_head_now(S);
    gtk_widget_set_visible(S->runbox, TRUE);
    gtk_widget_set_sensitive(S->b_start, FALSE);
    gtk_widget_set_sensitive(S->b_stop, TRUE);
    gtk_widget_set_visible(S->why, FALSE);
    gtk_label_set_text(GTK_LABEL(S->status), "Starting the search...");
    if (!S->timer) S->timer = g_timeout_add(500, follow_tick, S);
}

/* ------------------------------------------------------------------ the plot: the value under test and the speed over time */
static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer d)
{
    sgui *S = d;
    GtkAllocation a;
    double tmax = 1, gmax = 1, x0 = 54, y0 = 10, pw, ph;
    int vmin = 0, vmax = 0, i;
    const char *unit = S->A->unit;
    char t[40];
    GtkStyleContext *sc = gtk_widget_get_style_context(w);
    GdkRGBA fg;
    gtk_widget_get_allocation(w, &a);
    gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &fg);
    pw = a.width - x0 - 70;
    ph = a.height - y0 - 26;
    if (pw < 20 || ph < 20) return FALSE;
    if (S->ax == BS_AX_VRAM) {   /* 3.0 phase 9: the bandwidth at each memory clock - the hill (design 4.6) */
        double bmin = 0, bmax = 1;
        int hmin = 0, hmax = 0, best = -1;
        for (i = 0; i < S->nhill; i++) {
            if (!i || S->hill_v[i] < hmin) hmin = S->hill_v[i];
            if (!i || S->hill_v[i] > hmax) hmax = S->hill_v[i];
            if (!i || S->hill_bw[i] < bmin) bmin = S->hill_bw[i];
            if (S->hill_bw[i] > bmax) bmax = S->hill_bw[i];
            if (S->hill_ok[i] && (best < 0 || S->hill_bw[i] > S->hill_bw[best])) best = i;
        }
        if (hmin == hmax) hmax = hmin + 25;
        bmin *= 0.97;   /* (a little room under the lowest point: the differences are a few percent) */
        if (bmax <= bmin) bmax = bmin + 1;
        cairo_set_line_width(cr, 1);
        cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.4);
        cairo_rectangle(cr, x0, y0, pw, ph);
        cairo_stroke(cr);
        cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.9);
        cairo_set_font_size(cr, 11);
        snprintf(t, sizeof t, "%.0f GB/s", bmax); cairo_move_to(cr, 4, y0 + 10); cairo_show_text(cr, t);
        snprintf(t, sizeof t, "%.0f GB/s", bmin); cairo_move_to(cr, 4, y0 + ph); cairo_show_text(cr, t);
        snprintf(t, sizeof t, "%d MHz", hmax); cairo_move_to(cr, x0 + pw + 4, y0 + ph); cairo_show_text(cr, t);
        snprintf(t, sizeof t, "%d MHz", hmin); cairo_move_to(cr, x0, y0 + ph + 16); cairo_show_text(cr, t);
        cairo_move_to(cr, x0 + 70, y0 + ph + 16);
        cairo_show_text(cr, S->nhill ? "bandwidth per memory clock (blue: passed, red: the end)" : "the bandwidth of each step appears here");
        if (!S->nhill) return FALSE;
        cairo_set_line_width(cr, 2);
        cairo_set_source_rgb(cr, 0.15, 0.45, 0.85);
        for (i = 0; i < S->nhill; i++) {
            double x = x0 + pw * (S->hill_v[i] - hmin) / (double)(hmax - hmin), y = y0 + ph * (1 - (S->hill_bw[i] - bmin) / (bmax - bmin));
            if (!i) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
        }
        cairo_stroke(cr);
        for (i = 0; i < S->nhill; i++) {
            double x = x0 + pw * (S->hill_v[i] - hmin) / (double)(hmax - hmin), y = y0 + ph * (1 - (S->hill_bw[i] - bmin) / (bmax - bmin));
            if (S->hill_ok[i]) cairo_set_source_rgb(cr, 0.15, 0.45, 0.85); else cairo_set_source_rgb(cr, 0.85, 0.15, 0.10);
            cairo_arc(cr, x, y, i == best ? 5 : 3.5, 0, 6.2832);
            cairo_fill(cr);
        }
        return FALSE;
    }
    for (i = 0; i < S->npt; i++) {
        if (S->pt_t[i] > tmax) tmax = S->pt_t[i];
        if (S->pt_g[i] > gmax) gmax = S->pt_g[i];
        if (S->ax == BS_AX_POWER && !i) vmin = vmax = S->pt_v[i];   /* the power limit has no zero line: its own range */
        if (S->pt_v[i] < vmin) vmin = S->pt_v[i];
        if (S->pt_v[i] > vmax) vmax = S->pt_v[i];
    }
    if (vmin == vmax) { if (S->ax == BS_AX_CLOCK) vmax = vmin + 25; else vmin = vmax - 10; }
    cairo_set_line_width(cr, 1);
    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.4);
    cairo_rectangle(cr, x0, y0, pw, ph);
    cairo_stroke(cr);
    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.9);
    cairo_set_font_size(cr, 11);
    snprintf(t, sizeof t, "%d %s", vmax, unit); cairo_move_to(cr, 4, y0 + 10); cairo_show_text(cr, t);
    snprintf(t, sizeof t, "%d %s", vmin, unit); cairo_move_to(cr, 4, y0 + ph); cairo_show_text(cr, t);
    snprintf(t, sizeof t, "%.0f GFLOPS", gmax); cairo_move_to(cr, x0 + pw + 4, y0 + 10); cairo_show_text(cr, t);
    snprintf(t, sizeof t, "%.0f s", tmax); cairo_move_to(cr, x0 + pw + 4, y0 + ph); cairo_show_text(cr, t);
    cairo_move_to(cr, x0, y0 + ph + 16); cairo_show_text(cr, S->ax == BS_AX_CLOCK ? "orange: core clock offset   blue: speed (GPU Burnin)" :
                                                                        S->ax == BS_AX_POWER ? "orange: power limit   blue: speed (GPU Burnin)" :
                                                                        "orange: voltage offset   blue: speed (GPU Burnin)");
    if (S->npt < 1) return FALSE;
    cairo_set_line_width(cr, 2);
    cairo_set_source_rgb(cr, 0.85, 0.45, 0.05);   /* the value under test */
    for (i = 0; i < S->npt; i++) {
        double x = x0 + pw * S->pt_t[i] / tmax, y = y0 + ph * (vmax - S->pt_v[i]) / (double)(vmax - vmin);
        if (!i) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0.15, 0.45, 0.85);   /* the speed */
    for (i = 0; i < S->npt; i++) {
        double x = x0 + pw * S->pt_t[i] / tmax, y = y0 + ph * (1 - (S->pt_g[i] < 0 ? 0 : S->pt_g[i]) / gmax);
        cairo_arc(cr, x, y, 1.6, 0, 6.2832);
        cairo_fill(cr);
    }
    return FALSE;
}

/* ------------------------------------------------------------------ dialogs */
/* (RTM review M7 / M14: gtd_run - a dialog destroyed with its window answers Cancel and is not touched again) */
static int dlg_run(sgui *S, GtkWidget *d)
{
    int r = gtd_run(&d, &S->hold, &g_sdlg);
    gtd_end(&d);
    return S->dead ? GTK_RESPONSE_CANCEL : r;
}
static GtkWidget *dlg_new(sgui *S, const char *title, const char *ok, GtkWidget **box)
{
    GtkWidget *d = gtk_dialog_new_with_buttons(title, top(S), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, NULL, NULL);
    GtkWidget *c = gtk_dialog_add_button(GTK_DIALOG(d), "Cancel", GTK_RESPONSE_CANCEL), *okb = gtk_dialog_add_button(GTK_DIALOG(d), ok, GTK_RESPONSE_OK);
    cls(okb, "destructive-action", 1);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    gtk_widget_set_can_default(c, TRUE);
    gtk_widget_grab_default(c);
    gtk_window_set_default_size(GTK_WINDOW(d), 760, -1);
    g_object_set_data(G_OBJECT(d), "cancel", c);
    *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(*box), 14);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), *box, TRUE, TRUE, 0);
    return d;
}
static void dpar(GtkWidget *box, const char *head, const char *text, int orange)
{
    GtkWidget *l = lbl(NULL, 1);
    char *mk = head && *head ? g_markup_printf_escaped("<b>%s</b> %s", head, text) : g_markup_escape_text(text, -1);
    gtk_label_set_markup(GTK_LABEL(l), mk);
    gtk_label_set_width_chars(GTK_LABEL(l), 84);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 84);
    if (orange) cls(l, "burner-orange", 1);
    g_free(mk);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 2);
}

/* ------------------------------------------------------------------ the pause at the suggested cap (3.0 phase 8)
   The search waits; this dialog is the only way the window answers it, and only with the typed number - the same rule
   as Try a setting's typed confirmation for a clock offset above the cap (bs_typed_is, the rule of bw_typed_ok). The default button ends
   nothing and confirms nothing ("Decide later"); "Go on" is greyed until the number matches. */
static void pause_typed(GtkEditable *e, gpointer d)
{
    GtkWidget *dl = d, *ok = gtk_dialog_get_widget_for_response(GTK_DIALOG(dl), GTK_RESPONSE_OK);
    gtk_widget_set_sensitive(ok, bs_typed_is(gtk_entry_get_text(GTK_ENTRY(e)), GPOINTER_TO_INT(g_object_get_data(G_OBJECT(dl), "to"))));
}
static void pause_ask(sgui *S)
{
    GtkWidget *dl, *box, *row, *e, *endb;
    char t[700], v[24], v2[24], why[300], typed[40];
    int to, cap, next, r;
    if (S->dead || S->pause_open || g_sdlg) return;
    if (!gtr_pause_get(NULL, 0, &next, &to, &cap)) return;   /* the search does not wait (any more) */
    dl = dlg_new(S, "Go past the suggested cap?", "Go on past the cap", &box);
    endb = gtk_dialog_add_button(GTK_DIALOG(dl), "End the search here", GTK_RESPONSE_REJECT);
    gtk_button_set_label(GTK_BUTTON(g_object_get_data(G_OBJECT(dl), "cancel")), "Decide later");
    (void)endb;
    {
        char *mk = g_markup_printf_escaped("<big><b>The search has reached the suggested cap (%s)</b></big>", sv(S->ax, v, sizeof v, cap));
        GtkWidget *l = lbl(NULL, 1);
        gtk_label_set_markup(GTK_LABEL(l), mk);
        g_free(mk);
        gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 4);
    }
    snprintf(t, sizeof t, "Every value up to %s passed. Clock offsets above the suggested cap have frozen and reset cards in testing: the "
             "screen can freeze or go black, the PC can lock up, and unsaved work can be lost. Overclocking can shorten the card's life "
             "and can void its warranty.", sv(S->ax, v, sizeof v, cap));
    dpar(box, "Above the suggested cap.", t, 1);
    snprintf(t, sizeof t, "If you go on, the search tests %s next and stops at %s at the latest (or at the first failure, or when the card "
             "gets slower). It still changes only the clock offset: never the power limit, never the voltage.", sv(S->ax, v, sizeof v, next),
             sv(S->ax, v2, sizeof v2, to));
    dpar(box, "What going on means.", t, 0);
    {
        int ws = S->pause_wait_s > 0 ? S->pause_wait_s : BS_PAUSE_WAIT_S;
        snprintf(t, sizeof t, "The search waits %d minute%s (the card stays on the last value that passed) and then ends at the cap, with "
                 "what it found up to there. \"End the search here\" does that now. \"Decide later\" closes this question; Answer the pause... "
                 "opens it again.", (ws + 59) / 60, (ws + 59) / 60 == 1 ? "" : "s");
        dpar(box, "If you do nothing.", t, 0);
    }
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    snprintf(t, sizeof t, "This is above the suggested cap. Type %d to confirm:", to);
    gtk_box_pack_start(GTK_BOX(row), lbl(t, 0), FALSE, FALSE, 0);
    e = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(e), 8);
    gtk_box_pack_start(GTK_BOX(row), e, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 6);
    g_object_set_data(G_OBJECT(dl), "entry", e);
    g_object_set_data(G_OBJECT(dl), "to", GINT_TO_POINTER(to));
    g_signal_connect(e, "changed", G_CALLBACK(pause_typed), dl);
    gtk_widget_set_sensitive(gtk_dialog_get_widget_for_response(GTK_DIALOG(dl), GTK_RESPONSE_OK), FALSE);
    S->pause_open = 1;
    typed[0] = 0;
    r = gtd_run(&dl, &S->hold, &g_sdlg);   /* (M7 / M14: the dialog destroyed with its window - dl is NULL, Cancel) */
    if (dl) snprintf(typed, sizeof typed, "%s", gtk_entry_get_text(GTK_ENTRY(e)));
    gtd_end(&dl);
    if (S->dead) { if (g_slog) { fprintf(g_slog, "pause: closed with the window, nothing sent\n"); fflush(g_slog); } return; }
    S->pause_open = 0;
    /* 3.0 phase 8 triple check: "sent" - the search decides (the first confirmation stands; a decline it has not read yet
       wins), and its own pause_end event then sets the page's line */
    if (r == GTK_RESPONSE_OK) {
        int ar = gtr_answer(typed, why, sizeof why);
        if (ar < 0) { snprintf(t, sizeof t, "Not sent: %s.", why); gtk_label_set_text(GTK_LABEL(S->status), t); }
        else if (ar == 1) { snprintf(t, sizeof t, "Not sent: %s. The search shows what it does next.", why); gtk_label_set_text(GTK_LABEL(S->status), t); }
        else gtk_label_set_text(GTK_LABEL(S->status), "Sent: the typed number went to the search. It goes on past the suggested cap once it has taken it...");
        if (g_slog) { fprintf(g_slog, "pause: typed %s\n", typed); fflush(g_slog); }
    } else if (r == GTK_RESPONSE_REJECT) {
        if (gtr_answer(NULL, why, sizeof why) < 0) { snprintf(t, sizeof t, "The search could not be told to end here: %s.", why); gtk_label_set_text(GTK_LABEL(S->status), t); }
        else gtk_label_set_text(GTK_LABEL(S->status), "Sent: the search is told to end at the suggested cap...");
        if (g_slog) { fprintf(g_slog, "pause: end here\n"); fflush(g_slog); }
    } else if (g_slog) { fprintf(g_slog, "pause: decide later\n"); fflush(g_slog); }
}
/* ------------------------------------------------------------------ 3.1: the temperature limit above 100 C
   (the owner's request: his card's own critical point is far above SRS's 95 C default). Above 100 C the value is typed to
   confirm it, as gpu-burn's --accept-high-limit; only then is it remembered (SRSDEF.ini). Cancel puts the box back. */
static void limit_typed(GtkEditable *e, gpointer d)
{
    GtkWidget *dl = d, *ok = gtk_dialog_get_widget_for_response(GTK_DIALOG(dl), GTK_RESPONSE_OK);
    gtk_widget_set_sensitive(ok, bs_typed_is(gtk_entry_get_text(GTK_ENTRY(e)), GPOINTER_TO_INT(g_object_get_data(G_OBJECT(dl), "to"))));
}
int gtune_search_limit_confirm(GtkWidget *page, int value)
{
    sgui *S = page ? g_object_get_data(G_OBJECT(page), "sgui") : NULL;
    GtkWidget *dl, *box, *row, *e;
    char t[900];
    int r;
    if (!S || S->dead || g_sdlg) return 0;
    if (value <= 100) return 1;
    dl = dlg_new(S, "Temperature limit above 100 C", "Use this limit", &box);
    {
        char *mk = g_markup_printf_escaped("<big><b>A temperature limit of %d C</b></big>", value);
        GtkWidget *l = lbl(NULL, 1);
        gtk_label_set_markup(GTK_LABEL(l), mk);
        g_free(mk);
        gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 4);
    }
    snprintf(t, sizeof t, "Above 100 C the card is near its own throttle and critical point: it slows itself down, and with weak cooling, "
             "old thermal paste or an overclock a fault becomes more likely. SRS stops a step only at the value you set here (%d C) - it "
             "never goes past the card's own critical temperature minus 5 C. The card's own protection stays on.", value);
    dpar(box, "At your own risk.", t, 1);
    dpar(box, "Where it applies.", "Every search (Undervolt, Overclock, Efficiency, VRAM speed) and Quick tune's Test... and Find best...; it is "
         "remembered for you. The VRAM speed search also watches the memory's own sensor: its limit follows the same rule against "
         "the memory's own critical temperature.", 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    snprintf(t, sizeof t, "Type %d to confirm:", value);
    gtk_box_pack_start(GTK_BOX(row), lbl(t, 0), FALSE, FALSE, 0);
    e = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(e), 8);
    {
        AtkObject *a = gtk_widget_get_accessible(e);
        if (a) atk_object_set_name(a, "Type the temperature limit to confirm it");
    }
    gtk_box_pack_start(GTK_BOX(row), e, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 6);
    g_object_set_data(G_OBJECT(dl), "entry", e);
    g_object_set_data(G_OBJECT(dl), "to", GINT_TO_POINTER(value));
    g_signal_connect(e, "changed", G_CALLBACK(limit_typed), dl);
    gtk_widget_set_sensitive(gtk_dialog_get_widget_for_response(GTK_DIALOG(dl), GTK_RESPONSE_OK), FALSE);
    r = gtd_run(&dl, &S->hold, &g_sdlg);
    gtd_end(&dl);
    if (g_slog) { fprintf(g_slog, "limit: %d %s\n", value, r == GTK_RESPONSE_OK ? "confirmed" : "not confirmed"); fflush(g_slog); }
    return r == GTK_RESPONSE_OK;
}

static gboolean limit_idle(gpointer d)
{
    sgui *S = d;
    int v, keep = gtune_search_limit_get();
    if (S->dead) return G_SOURCE_REMOVE;
    v = (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(S->o_limit));
    if (v != keep && (v <= 100 || gtune_search_limit_confirm(S->page, v)) && !S->dead) {
        if (gtune_search_limit_set(v)) gtk_label_set_text(GTK_LABEL(S->status), "The temperature limit could not be saved (SRSDEF.ini).");
    }
    if (!S->dead) {
        S->limit_asking = 0;
        refresh(S);   /* (the box shows what is remembered now; the plan text with it) */
    }
    return G_SOURCE_REMOVE;
}
static void on_limit(GtkSpinButton *s, gpointer d)
{
    sgui *S = d;
    (void)s;
    if (S->limit_asking) return;
    S->limit_asking = 1;
    g_idle_add(limit_idle, S);
}

static gboolean pause_idle(gpointer d) { sgui *S = d; if (!S->dead && S->paused && S->following) pause_ask(S); return G_SOURCE_REMOVE; }
static void on_pause(GtkButton *b, gpointer d) { (void)b; pause_ask(d); }

/* RTM review L44: the search's start.txt is opened ONCE, by on_start with O_NOFOLLOW (a link put there is never
   followed); the child only takes that file as its output (the kept descriptor closes itself at exec) */
static void child_setup(gpointer d)
{
    int fd = GPOINTER_TO_INT(d);
    setsid();   /* its own session: closing the window or its terminal does not end the search */
    if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); }
#if !GLIB_CHECK_VERSION(2, 74, 0)   /* no G_SPAWN_STDIN_FROM_DEV_NULL before GLib 2.74 (the AppImage builds on Ubuntu 22.04): */
    int nul = open("/dev/null", O_RDONLY | O_CLOEXEC);   /* never the terminal's stdin, whatever GLib's default */
    if (nul >= 0) { dup2(nul, 0); close(nul); }
#endif
}
static void child_done(GPid pid, gint status, gpointer d)
{
    (void)d;
    if (pid == g_child.pid) { g_child.done = 1; g_child.status = status; }
    g_spawn_close_pid(pid);
}

/* (3.0, "follow the moved floor") a Last value past -110 mV: the Start dialog's OK works only with that value typed. Enter in
   the field starts only when it is right; otherwise it says what is missing and never cancels (as Unlock GPU tuning, U1) */
typedef struct { GtkWidget *d, *ok, *entry, *hint; int to; const char *what; } deep_t;   /* (3.1.0: what = which value is typed) */
static void deep_typed(GtkEditable *e, gpointer p)
{
    deep_t *u = p;
    int right = bs_typed_is(gtk_entry_get_text(GTK_ENTRY(u->entry)), u->to);
    (void)e;
    gtk_widget_set_sensitive(u->ok, right);
    if (right) gtk_widget_hide(u->hint);   /* (what was missing is there now) */
}
static void deep_activate(GtkEntry *e, gpointer p)
{
    deep_t *u = p;
    char t[300];
    (void)e;
    if (gtk_widget_is_sensitive(u->ok)) { gtk_dialog_response(GTK_DIALOG(u->d), GTK_RESPONSE_OK); return; }
    snprintf(t, sizeof t, "Not yet: type %d exactly (%s), then press Enter or Start the search.", u->to, u->what);
    gtk_label_set_text(GTK_LABEL(u->hint), t);
    gtk_widget_show(u->hint);
    if (g_slog) { fprintf(g_slog, "start: Enter in the field - not yet (nothing cancelled)\n"); fflush(g_slog); }
}

static void on_start(GtkButton *b, gpointer d)
{
    sgui *S = d;
    GtkWidget *dl, *box;
    const char *head, *t;
    char run[64], *exe, a[12][32], dir[400], why[400];
    const char *argv[32];   /* (3.1: the limit and its confirmation too) */
    bs_cfg c;
    deep_t du;
    int i, n = 0, out_fd, deep, above, ov;
    time_t now = time(NULL);
    struct tm tm;
    GError *err = NULL;
    (void)b;
    if (S->following) return;
    if (cc_active() || cc_running_anywhere()) {   /* 3.2: the Core Cycler (here or in another SRS) needs the PC otherwise idle */
        gtk_label_set_text(GTK_LABEL(S->why), "Not started - the Core Cycler is running; wait for it or press Stop on its tab.");
        gtk_widget_set_visible(S->why, TRUE);
        return;
    }
    if (lg_blocked(LG_BURNER_SEARCH, why, sizeof why)) {   /* 4.0 (Task 10): the cross-chain gate (a CO search, Memory Test ...) */
        char line[440];
        snprintf(line, sizeof line, "Not started - %s", why);
        gtk_label_set_text(GTK_LABEL(S->why), line);
        gtk_widget_set_visible(S->why, TRUE);
        return;
    }
    if (gtr_running(NULL, NULL, 0)) {   /* (3.0 phase 8 triple check: said, not a button that does nothing) */
        refresh(S);
        if (!S->following) {
            /* (Start stays as it is: the lock may still be this page's own ended search for a moment, which no tick looks at
               again - a greyed Start would stay greyed; the next click checks again and says why) */
            gtk_label_set_text(GTK_LABEL(S->why), "Another search is running (one search at a time): its own page shows it. Stop it first, or wait.");
            gtk_widget_set_visible(S->why, TRUE);
        }
        return;
    }
    refresh(S);
    if (!gtk_widget_get_sensitive(S->b_start)) return;   /* (refresh showed why: the orange line, owner F7) */
    /* (owner F7) while LACT runs: only with the tick, which the administrator allows; the service decides again at
       every request (the session's begin and each change carry "override_lact") */
    ov = S->lact_offer && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->lact_tick));
    cfg_from_page(S, &c);
    dl = dlg_new(S, S->A->title, "Start the search", &box);
    {
        char *mk = g_markup_printf_escaped("<big><b>Start the search on %s?</b></big>", S->st->gpu[S->idx].name);
        GtkWidget *l = lbl(NULL, 1);
        gtk_label_set_markup(GTK_LABEL(l), mk);
        g_free(mk);
        gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 4);
    }
    dpar(box, "", gtk_label_get_text(GTK_LABEL(S->nums)), 0);
    for (i = 0; (t = bs_warning_par(S->ax, i, &head)); i++) dpar(box, head, t, i == 0);
    if (ov) dpar(box, "LACT is running.", "This search is a test while LACT runs (Test anyway): LACT puts its own values back at its next apply.", 1);
    if (S->idx >= 0) {   /* 3.1.0 (the owner's hands-on test): the card is on a value that crashed it recently */
        const gtune_gpu *cg = &S->st->gpu[S->idx];
        char cw[500], ct[900];
        int cc = gtr_card_crashed(cg->pci, cg->vo_mv, cg->sclk_off_mhz, cg->mclk_max_mhz, cw, sizeof cw);
        if (cc) {
            snprintf(ct, sizeof ct, "%s. Set a safe value first? (Cancel, then Try a setting or Go back to factory settings.) If you start anyway, %s", cw,
                     cc == 1 ? "SRS will NOT put that value back at the end: it puts this search's checked suggestion, the last value SRS checked on "
                               "this card, or factory settings back instead." :
                               "SRS puts this memory clock back at the end as it was: a search never lowers the memory clock by itself (lowering "
                               "it is the change that can freeze the PC).");
            dpar(box, "The card is on a value that crashed it.", ct, 1);
        }
    }
    deep = S->ax == BS_AX_VOLTAGE && c.stop < BS_DEEP_CONFIRM_MV;
    /* 3.1.0: a first power limit above factory (the tick; a card above factory only) is typed to confirm it, as Try a setting
       asks for a power limit above factory, with the same words */
    above = S->ax == BS_AX_POWER && c.above_ok && S->idx >= 0 && S->st->gpu[S->idx].cap_default_w != GTN_NONE &&
            c.start > S->st->gpu[S->idx].cap_default_w;
    if (deep || above) {   /* the typed value, as the command line's --confirm to=MV (--confirm start=W) */
        char tx[1600];
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        if (above) {
            const gtune_gpu *g = &S->st->gpu[S->idx];
            snprintf(tx, sizeof tx, "The first power limit, %d W, is above the card's factory limit (%d W): the rows above %d W run the card above "
                     "factory (it has %d W now; the search never goes above that, and only goes down from its start).\n%s\n- To undo: at the "
                     "end the search puts the card back on the values it had (%d W); Go back to factory settings on the Try a setting page "
                     "sets the factory %d W. SRS suggests only a power limit below factory.", c.start, g->cap_default_w, g->cap_default_w,
                     g->cap_w, bw_above_factory_risk(), g->cap_w, g->cap_default_w);
            dpar(box, "Above the factory power limit.", tx, 1);
        } else {
            snprintf(tx, sizeof tx, "The last value, %+d mV, is deeper than %d mV, the deepest a search goes by default. Your administrator moved "
                     "SRS's floor, so the GPU service writes it - but values this deep make the screen freeze, programs crash and the PC restart "
                     "more often, and results can be silently wrong.", c.stop, BS_DEEP_CONFIRM_MV);
            dpar(box, "Past the default floor.", tx, 1);
        }
        snprintf(tx, sizeof tx, "Type %d to confirm:", above ? c.start : c.stop);
        gtk_box_pack_start(GTK_BOX(row), lbl(tx, 0), FALSE, FALSE, 0);
        du.d = dl;
        du.to = above ? c.start : c.stop;
        du.what = above ? "the first power limit" : "the last value, with its minus sign";
        du.ok = gtk_dialog_get_widget_for_response(GTK_DIALOG(dl), GTK_RESPONSE_OK);
        du.entry = gtk_entry_new();
        gtk_entry_set_width_chars(GTK_ENTRY(du.entry), 8);
        gtk_entry_set_activates_default(GTK_ENTRY(du.entry), FALSE);   /* its own Enter: deep_activate */
        gtk_box_pack_start(GTK_BOX(row), du.entry, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 6);
        du.hint = lbl("", 1);
        gtk_widget_set_no_show_all(du.hint, TRUE);
        gtk_box_pack_start(GTK_BOX(box), du.hint, FALSE, FALSE, 0);
        g_object_set_data(G_OBJECT(dl), "entry", du.entry);   /* (the test script's dialog-type) */
        g_signal_connect(du.entry, "changed", G_CALLBACK(deep_typed), &du);
        g_signal_connect(du.entry, "activate", G_CALLBACK(deep_activate), &du);
        gtk_widget_set_sensitive(du.ok, FALSE);
    }
    if (dlg_run(S, dl) != GTK_RESPONSE_OK) { if (g_slog) { fprintf(g_slog, "start: cancelled\n"); fflush(g_slog); } return; }
    /* our own program first: a search that cannot start must not end Try a setting's session before */
    if (!(exe = g_file_read_link("/proc/self/exe", NULL)) || g_str_has_suffix(exe, " (deleted)")) {
        gtk_label_set_text(GTK_LABEL(S->why), "SRS could not find its own program file (or it was updated while running): start SRS again.");
        gtk_widget_set_visible(S->why, TRUE);
        g_free(exe);
        return;
    }
    localtime_r(&now, &tm);
    snprintf(run, sizeof run, "%s%s%s-%04d%02d%02d-%02d%02d%02d-w%d", S->A->id, S->run_tag[0] ? "-" : "", S->run_tag, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, (int)getpid() % 100000);
    snprintf(g_child.start_txt, sizeof g_child.start_txt, "%s/%s.start.txt", gtr_runs_dir(dir, sizeof dir), run);
    /* 3.0 triple check: the folder of the search's files must take a file - before Try a setting's session is ended. The
       file stays open: it becomes the search's output (L44) */
    out_fd = open(g_child.start_txt, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW | O_NOCTTY, 0600);
    if (out_fd < 0) {
        snprintf(why, sizeof why, "SRS cannot write in %s (%s), where the search keeps its event log and records", dir, strerror(errno));
        not_started(S, why);
        g_free(exe);
        return;
    }
    S->trial_kept = S->tool ? gtune_tool_end_session(S->tool) : 0;   /* one tuning session at a time: Try a setting's ends with "keep" */
    argv[n++] = exe; argv[n++] = "burner"; argv[n++] = "search"; argv[n++] = S->A->id; argv[n++] = "--yes"; argv[n++] = "--run-id"; argv[n++] = run;
    argv[n++] = "--pci"; argv[n++] = S->pci;
    snprintf(a[0], sizeof a[0], "%d", c.start); argv[n++] = "--start"; argv[n++] = a[0];
    snprintf(a[1], sizeof a[1], "%d", c.stop); argv[n++] = "--to"; argv[n++] = a[1];
    snprintf(a[2], sizeof a[2], "%d", c.seconds); argv[n++] = "--seconds"; argv[n++] = a[2];
    snprintf(a[3], sizeof a[3], "%d", c.final_s); argv[n++] = "--final-check"; argv[n++] = a[3];
    if (S->o_step) { snprintf(a[4], sizeof a[4], "%d", c.step); argv[n++] = "--step"; argv[n++] = a[4]; }
    {   /* 3.1: the remembered temperature limit (above 100 C it was typed to confirm it; the runner checks it against the card) */
        static char lim[16];
        int lc = gtune_search_limit_get();
        if (S->o_limit) {   /* (never past this card's own highest: a value remembered for another card is lowered to it) */
            double lo = 0, hi = 0;
            gtk_spin_button_get_range(GTK_SPIN_BUTTON(S->o_limit), &lo, &hi);
            if (hi >= 70 && lc > (int)hi) lc = (int)hi;
        }
        if (lc != BS_DEF_LIMIT_C) {
            snprintf(lim, sizeof lim, "%d", lc);
            argv[n++] = "--limit"; argv[n++] = lim;
            if (lc > 100) argv[n++] = "--accept-high-limit";
        }
    }
    if (deep) { snprintf(a[5], sizeof a[5], "to=%d", c.stop); argv[n++] = "--confirm"; argv[n++] = a[5]; }   /* (the value was typed above) */
    if (above) { snprintf(a[6], sizeof a[6], "start=%d", c.start); argv[n++] = "--confirm"; argv[n++] = a[6]; }   /* (3.1.0: typed above) */
    if (ov) argv[n++] = "--override-lact";   /* (owner F7: the tick; the runner and the service check it again) */
    if (c.pulse_on_s > 0) { snprintf(a[7], sizeof a[7], "%d:%d", c.pulse_on_s, c.pulse_off_s); argv[n++] = "--pulse"; argv[n++] = a[7]; }   /* (4.2.1) */
    argv[n] = NULL;
    if (g_slog) {   /* (tests) */
        fprintf(g_slog, "start argv:");
        for (i = 1; argv[i]; i++) fprintf(g_slog, " %s", argv[i]);
        fprintf(g_slog, "\n");
        fflush(g_slog);
    }
    g_child.done = 0;
#if GLIB_CHECK_VERSION(2, 74, 0)
#define SEARCH_SPAWN_FLAGS (G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDIN_FROM_DEV_NULL)
#else   /* GLib < 2.74: child_setup points stdin at /dev/null */
#define SEARCH_SPAWN_FLAGS G_SPAWN_DO_NOT_REAP_CHILD
#endif
    if (!g_spawn_async(NULL, (char **)argv, NULL, SEARCH_SPAWN_FLAGS, child_setup, GINT_TO_POINTER(out_fd), &g_child.pid, &err)) {
        close(out_fd);
        snprintf(why, sizeof why, "its program could not be started: %s", err ? err->message : "?");
        not_started(S, why);   /* with the values the card is on, and how to put a Try a setting trial back */
        g_clear_error(&err);
        g_free(exe);
        return;
    }
    close(out_fd);
    g_child_watch_add(g_child.pid, child_done, NULL);
    g_free(exe);
    if (g_slog) { fprintf(g_slog, "start: %s\n", run); fflush(g_slog); }
    follow(S, run);
    if (ov) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->lact_tick), FALSE);   /* for this one search: never remembered */
}

static void on_stop(GtkButton *b, gpointer d)
{
    sgui *S = d;
    (void)b;
    if (gtr_stop()) gtk_label_set_text(GTK_LABEL(S->status), "No search is running.");
    else gtk_label_set_text(GTK_LABEL(S->status), "Stopping: the search ends its step at once; its tuning session puts the card back on its start values...");
}

static void on_forget(GtkButton *b, gpointer d)
{
    sgui *S = d;
    GtkWidget *dl, *box;
    (void)b;
    dl = dlg_new(S, "Forget the step that never finished", "Forget it", &box);
    dpar(box, "That value was not proven safe.", "Forgetting it lets the next search test it again, and it can crash the PC or the graphics "
         "driver again. Keep it unless you know the lock-up had another cause.", 1);
    if (dlg_run(S, dl) != GTK_RESPONSE_OK) return;
    if (gtr_crash_forget(S->pci, S->ax) == -2)   /* a search runs: nothing is removed while it holds the lock */
        gtk_label_set_text(GTK_LABEL(S->status), "A search is running: nothing was forgotten. Stop it first.");
    refresh(S);
}
static void on_hist(GtkButton *b, gpointer d) { (void)b; hist_fill(d); }
static void on_saved(GtkToggleButton *t, gpointer d) { (void)t; refresh(d); }

/* ------------------------------------------------------------------ tests: the script */
static void tdump(sgui *S)
{
    GtkTreeIter it;
    gboolean more;
    int rows = 0;
    fprintf(g_slog, "card: %s\n", gtk_label_get_text(GTK_LABEL(S->card)));
    fprintf(g_slog, "numbers: %s\n", gtk_label_get_text(GTK_LABEL(S->nums)));
    if (S->o_limit) {   /* 3.1 */
        double lo = 0, hi = 0;
        gtk_spin_button_get_range(GTK_SPIN_BUTTON(S->o_limit), &lo, &hi);
        fprintf(g_slog, "limit: box %d, remembered %d, range %.0f..%.0f, note: %s\n", (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(S->o_limit)),
                gtune_search_limit_get(), lo, hi, gtk_label_get_text(GTK_LABEL(S->o_limit_note)));
    }
    fprintf(g_slog, "why: %s\n", gtk_widget_get_visible(S->why) ? gtk_label_get_text(GTK_LABEL(S->why)) : "");
    fprintf(g_slog, "crash: %s\n", gtk_widget_get_visible(S->crash) ? gtk_label_get_text(GTK_LABEL(S->crash)) : "");
    fprintf(g_slog, "status: %s\n", gtk_label_get_text(GTK_LABEL(S->status)));
    fprintf(g_slog, "result: %s\n", gtk_label_get_text(GTK_LABEL(S->result)));
    if (S->o_step) {
        double lo, hi;
        gtk_spin_button_get_range(GTK_SPIN_BUTTON(S->o_step), &lo, &hi);
        fprintf(g_slog, "step: %d (lowest %d, highest %d)\n", spin(S->o_step), (int)lo, (int)hi);
    }
    if (S->o_pulse) fprintf(g_slog, "pulse tick: %s\n", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->o_pulse)) ? "ticked" : "not ticked");   /* (4.2.1) */
    fprintf(g_slog, "lact tick: %s\n", !gtk_widget_get_visible(S->lact_box) ? "hidden" :
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->lact_tick)) ? "shown, ticked" : "shown, not ticked");
    if (gtk_widget_get_visible(S->lact_box)) fprintf(g_slog, "lact note: %s\n", gtk_label_get_text(GTK_LABEL(S->lact_note)));
    if (S->ax == BS_AX_POWER) {   /* 3.1.0 */
        double lo = 0, hi = 0;
        gtk_spin_button_get_range(GTK_SPIN_BUTTON(S->o_start), &lo, &hi);
        fprintf(g_slog, "above tick: %s\n", !gtk_widget_get_visible(S->above_box) ? "hidden" :
                gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->above_tick)) ? "shown, ticked" : "shown, not ticked");
        if (gtk_widget_get_visible(S->above_box)) fprintf(g_slog, "above label: %s\nabove note: %s\n", gtk_button_get_label(GTK_BUTTON(S->above_tick)),
                                                          gtk_label_get_text(GTK_LABEL(S->above_note)));
        fprintf(g_slog, "first power limit: %d (box %d .. %d)\n", spin(S->o_start), (int)lo, (int)hi);
    }
    fprintf(g_slog, "start: %s, stop: %s\n", gtk_widget_get_sensitive(S->b_start) ? "on" : "greyed", gtk_widget_get_sensitive(S->b_stop) ? "on" : "greyed");
    for (more = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(S->steps), &it); more; more = gtk_tree_model_iter_next(GTK_TREE_MODEL(S->steps), &it)) {
        char *c[SC_N];
        int k;
        for (k = 0; k < SC_N; k++) gtk_tree_model_get(GTK_TREE_MODEL(S->steps), &it, k, &c[k], -1);
        fprintf(g_slog, "row: %s | %s | %s | %s | %s | %s\n", c[0] ? c[0] : "", c[1] ? c[1] : "", c[2] ? c[2] : "", c[3] ? c[3] : "", c[4] ? c[4] : "", c[5] ? c[5] : "");
        for (k = 0; k < SC_N; k++) g_free(c[k]);
        rows++;
    }
    fprintf(g_slog, "rows: %d, plot points: %d\n", rows, S->npt);
    rows = 0;
    for (more = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(S->hist), &it); more; more = gtk_tree_model_iter_next(GTK_TREE_MODEL(S->hist), &it)) {
        char *r = NULL;
        gtk_tree_model_get(GTK_TREE_MODEL(S->hist), &it, HC_RESULT, &r, -1);
        if (!rows) fprintf(g_slog, "history first: %s\n", r ? r : "");
        g_free(r);
        rows++;
    }
    fprintf(g_slog, "history rows: %d\n", rows);
    {   /* 3.0 phase 9 triple check: the window's width (the test keeps it at most 1600 pixels, also on a result page) */
        GtkWidget *top = gtk_widget_get_toplevel(S->page);
        int mn = 0, nat = 0, w = 0, h = 0;
        if (top && gtk_widget_is_toplevel(top)) {
            while (gtk_events_pending()) gtk_main_iteration();
            gtk_widget_get_preferred_width(top, &mn, &nat);
            if (GTK_IS_WINDOW(top)) gtk_window_get_size(GTK_WINDOW(top), &w, &h);
        }
        fprintf(g_slog, "window width: %d (smallest %d, natural %d)\n", w, mn, nat);
    }
}
static void tdump_w(GtkWidget *w, gpointer d)
{
    if (GTK_IS_LABEL(w)) { const char *t = gtk_label_get_text(GTK_LABEL(w)); if (t && *t) fprintf(g_slog, "  text: %s\n", t); }
    else if (GTK_IS_BUTTON(w)) fprintf(g_slog, "  button: %s%s\n", gtk_button_get_label(GTK_BUTTON(w)) ? gtk_button_get_label(GTK_BUTTON(w)) : "",
                                       gtk_widget_has_default(w) ? " (default)" : "");
    if (GTK_IS_CONTAINER(w)) gtk_container_foreach(GTK_CONTAINER(w), tdump_w, d);
}
static void shot(GtkWidget *w, const char *path)
{
    GdkWindow *gw = gtk_widget_get_window(w);
    GdkPixbuf *pb;
    if (!gw) { fprintf(g_slog, "shot: no window\n"); return; }
    while (gtk_events_pending()) gtk_main_iteration();
    pb = gdk_pixbuf_get_from_window(gw, 0, 0, gdk_window_get_width(gw), gdk_window_get_height(gw));
    if (pb) { gdk_pixbuf_save(pb, path, "png", NULL, NULL); g_object_unref(pb); fprintf(g_slog, "shot: %s\n", path); }
}
/* (an idle source runs only when nothing of higher priority is ready: on a busy PC the script's next tick could come first) */
static gboolean idle_click(gpointer b) { g_sclick = 0; gtk_button_clicked(GTK_BUTTON(b)); return G_SOURCE_REMOVE; }

static gboolean script_tick(gpointer d)
{
    sgui *S = d;
    char *l, cmd[32] = "", a1[200] = "", a2[200] = "";
    if (!g_sscript || S->dead) return G_SOURCE_REMOVE;
    if (g_sclick) return G_SOURCE_CONTINUE;
    if (g_swait == 1 && S->following) return G_SOURCE_CONTINUE;                       /* wait-end */
    if (g_swait == 2 && !S->following && !S->ended) { g_swait = 0; }                  /* wait-run gave up */
    if (g_swait == 2 && !(S->following && S->have_cur)) return G_SOURCE_CONTINUE;     /* wait-step: the first step began */
    if (g_swait == 3 && S->following && !g_sdlg) return G_SOURCE_CONTINUE;            /* wait-pause: the pause dialog is open */
    if (g_swait == 4 && !S->following && ++g_swait_n < 200) return G_SOURCE_CONTINUE; /* wait-follow: a search started elsewhere is followed (60 s at most) */
    g_swait = 0;
    if (!(l = g_sscript[g_sline])) { fprintf(g_slog, "script: end\n"); fflush(g_slog); exit(0); }
    g_sline++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%31s %199s %199[^\n]", cmd, a1, a2);
    fprintf(g_slog, "> %s\n", l);
    if (!strcmp(cmd, "show")) {
        GtkWidget *st = gtk_widget_get_parent(S->page);
        if (st && GTK_IS_STACK(st)) gtk_stack_set_visible_child(GTK_STACK(st), S->page);
    } else if (!strcmp(cmd, "dump")) tdump(S);
    else if (!strcmp(cmd, "refresh")) refresh(S);
    else if (!strcmp(cmd, "set")) {
        GtkWidget *w = !strcmp(a1, "seconds") ? S->o_secs : !strcmp(a1, "final") ? S->o_final : !strcmp(a1, "start") ? S->o_start : !strcmp(a1, "to") ? S->o_to :
                       !strcmp(a1, "step") ? S->o_step : !strcmp(a1, "limit") ? S->o_limit : NULL;
        if (!strcmp(a1, "final-seconds")) { S->final_s_override = atoi(a2); nums_update(S); }
        else if (w) gtk_spin_button_set_value(GTK_SPIN_BUTTON(w), atof(a2));
        else fprintf(g_slog, "set: no such option %s\n", a1);
    } else if (!strcmp(cmd, "tick")) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->saved), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->saved)));
    else if (!strcmp(cmd, "tick-lact")) {   /* (owner F7) "Test anyway while LACT runs", as a click: only when it is shown */
        if (!gtk_widget_get_visible(S->lact_box)) fprintf(g_slog, "tick-lact: the box is hidden\n");
        else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->lact_tick), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->lact_tick)));
    }
    else if (!strcmp(cmd, "tick-pulse")) {   /* 4.2.1: "Pulsed load", as a click (the undervolt page only) */
        if (!S->o_pulse) fprintf(g_slog, "tick-pulse: no such option on this page\n");
        else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->o_pulse), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->o_pulse)));
    }
    else if (!strcmp(cmd, "tick-above")) {   /* 3.1.0: "Start at your present limit", as a click: only when it is shown */
        if (!S->above_box || !gtk_widget_get_visible(S->above_box)) fprintf(g_slog, "tick-above: the box is hidden\n");
        else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->above_tick), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->above_tick)));
    }
    else if (!strcmp(cmd, "click")) {
        GtkWidget *b = !strcmp(a1, "start") ? S->b_start : !strcmp(a1, "stop") ? S->b_stop : !strcmp(a1, "forget") ? S->b_forget : !strcmp(a1, "history") ? S->b_hist :
                       !strcmp(a1, "pause") ? S->b_pause : NULL;
        if (!b) fprintf(g_slog, "click: no button %s\n", a1);
        else if (!gtk_widget_is_sensitive(b) || !gtk_widget_get_visible(b)) fprintf(g_slog, "click: %s is greyed or hidden\n", a1);
        else { g_sclick = 1; g_idle_add(idle_click, b); }
    } else if (!strcmp(cmd, "dialog")) { if (g_sdlg) tdump_w(g_sdlg, NULL); else fprintf(g_slog, "dialog: none\n"); }
    else if (!strcmp(cmd, "dialog-press")) {
        if (!g_sdlg) fprintf(g_slog, "dialog-press: no dialog\n");
        else if (!strcmp(a1, "ok") && !gtk_widget_is_sensitive(gtk_dialog_get_widget_for_response(GTK_DIALOG(g_sdlg), GTK_RESPONSE_OK)))
            fprintf(g_slog, "dialog-press: ok is greyed\n");
        else gtk_dialog_response(GTK_DIALOG(g_sdlg), !strcmp(a1, "ok") ? GTK_RESPONSE_OK : !strcmp(a1, "end") ? GTK_RESPONSE_REJECT : GTK_RESPONSE_CANCEL);
    } else if (!strcmp(cmd, "dialog-type")) {   /* the typed number of the pause dialog */
        GtkWidget *e = g_sdlg ? g_object_get_data(G_OBJECT(g_sdlg), "entry") : NULL;
        if (!e) fprintf(g_slog, "dialog-type: no dialog with a box to type in\n");
        else gtk_entry_set_text(GTK_ENTRY(e), a1);
    } else if (!strcmp(cmd, "wait-pause")) g_swait = 3;
    else if (!strcmp(cmd, "dialog-enter")) { if (g_sdlg) gtk_window_activate_default(GTK_WINDOW(g_sdlg)); }
    else if (!strcmp(cmd, "dialog-entry-enter")) {   /* (3.0) Enter in the dialog's typed field (its "activate", as the keyboard's Return) */
        GtkWidget *e = g_sdlg ? g_object_get_data(G_OBJECT(g_sdlg), "entry") : NULL;
        if (!e) fprintf(g_slog, "dialog-entry-enter: no dialog with a box to type in\n");
        else gtk_widget_activate(e);
    }
    else if (!strcmp(cmd, "wait-end")) g_swait = 1;
    else if (!strcmp(cmd, "wait-step")) g_swait = 2;
    else if (!strcmp(cmd, "wait-follow")) { g_swait = 4; g_swait_n = 0; }
    else if (!strcmp(cmd, "shot")) shot(g_sdlg ? g_sdlg : gtk_widget_get_toplevel(S->page), a1);
    else if (!strcmp(cmd, "destroy-window")) {   /* (M7 / M14) the main window goes (as the tray's Quit SRS does it) while a dialog may be up */
        GtkWidget *t = gtk_widget_get_toplevel(S->page);
        fprintf(g_slog, "destroy-window: the window goes\n");
        fflush(g_slog);
        if (GTK_IS_WINDOW(t)) gtk_widget_destroy(t);
        return G_SOURCE_REMOVE;
    }
    else if (!strcmp(cmd, "quit")) { fprintf(g_slog, "script: quit\n"); fflush(g_slog); exit(0); }
    else fprintf(g_slog, "script: unknown command %s\n", cmd);
    fflush(g_slog);
    return G_SOURCE_CONTINUE;
}

static void script_start(sgui *S)
{
    const char *s = getenv("SRS_TEST_SEARCH_SCRIPT"), *lg = getenv("SRS_TEST_SEARCH_LOG"), *t = getenv("SRS_TESTING");
    char *txt = NULL;
    if (!s || !lg || !t || strcmp(t, "1") || !gtd_test_hooks_ok(1)) return;   /* (RTM review L60 / L43: a made-up /sys, not the real socket) */
    if (!g_file_get_contents(s, &txt, NULL, NULL) || !(g_slog = fopen(lg, "w"))) { g_free(txt); return; }
    g_sscript = g_strsplit(txt, "\n", -1);
    g_free(txt);
    g_timeout_add(300, script_tick, S);
}

/* ------------------------------------------------------------------ the page */
static gboolean free_idle(gpointer d) { sgui *S = d; if (S->hold) return G_SOURCE_CONTINUE; g_free(S->st); g_free(S); return G_SOURCE_REMOVE; }
static void on_destroy(GtkWidget *w, gpointer d)
{
    sgui *S = d;
    (void)w;
    S->dead = 1;
    g_sscript = NULL;   /* (tests) the script's timer stops before it could touch the freed page */
    if (S->timer) { g_source_remove(S->timer); S->timer = 0; }
    if (S->watch) { g_source_remove(S->watch); S->watch = 0; }
    g_object_unref(S->steps);
    g_object_unref(S->hist);
    g_timeout_add(200, free_idle, S);   /* (after its last dialog); the search itself goes on: it is its own process */
}

static GtkWidget *tview(GtkListStore *m, const char *const *names, int n)
{
    GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m));
    int i;
    for (i = 0; i < n; i++) {
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(names[i], gtk_cell_renderer_text_new(), "text", i, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    }
    return tv;
}

static GtkWidget *sp(int lo, int hi, int step, int val, const char *tip)
{
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    gtk_widget_set_tooltip_text(s, tip);
    return s;
}

/* which search a run is: its name begins with the search's word (the runner and this page name runs so); else the
   "kind" of its first event line; else the undervolt (the only search of older runs) */
static int run_axis(const char *run)
{
    char p[600], line[2000];
    FILE *f;
    bs_event e;
    int i, ax = -1;   /* (3.0 phase 8 triple check: -1 = not known YET - its event log has no search_start line so far) */
    for (i = 0; i < BS_AX_N; i++) {
        size_t l = strlen(bs_axes[i].id);
        if (!strncmp(run, bs_axes[i].id, l) && run[l] == '-') return i;
    }
    {   /* the running search's lock names its kind from the moment it starts (3.0 phase 8 triple check) */
        char r2[64];
        int pid;
        if (gtr_running(&pid, r2, sizeof r2) && !strcmp(r2, run) && (ax = gtr_running_axis()) >= 0) return ax;
    }
    if ((f = fopen(gtr_events_path(run, p, sizeof p), "r"))) {
        /* (a first line that is not a search_start with a kind - an older runner's, or a search that ended before it began:
           the undervolt page's, as before) */
        if (fgets(line, sizeof line, f) && bs_event_parse(line, &e)) ax = e.kind == BSE_START && bs_axis_find(e.search) >= 0 ? bs_axis_find(e.search) : BS_AX_VOLTAGE;
        fclose(f);
    }
    return ax;
}

GtkWidget *gtune_search_new(GtkWidget *tool, int axis)
{
    sgui *S = g_new0(sgui, 1);
    static const char *const tg[BS_AX_N][7] = {   /* the tab's test dump names buttons by these */
        { "!search-forget", "!search-saved", "!search-start", "!search-stop", "!search-history", "!search-pause", "!search-lact" },
        { "!overclock-forget", "!overclock-saved", "!overclock-start", "!overclock-stop", "!overclock-history", "!overclock-pause", "!overclock-lact" },
        { "!efficiency-forget", "!efficiency-saved", "!efficiency-start", "!efficiency-stop", "!efficiency-history", "!efficiency-pause", "!efficiency-lact" },
        { "!vram-forget", "!vram-saved", "!vram-start", "!vram-stop", "!vram-history", "!vram-pause", "!vram-lact" } };
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *l, *h, *fr, *grid, *ex, *tv, *s2;
    static const char *const scols[SC_N] = { "Value", "Result", "Seconds", "Hottest", "Power", "Speed" };
    static const char *const hcols[HC_N] = { "Started", "Card", "Range", "Result" };
    int run_pid;
    char run[64];
    const char *head, *t;
    int i;
    S->tool = tool;
    S->idx = -1;
    S->final_s_override = -1;
    S->ax = axis >= 0 && axis < BS_AX_N ? axis : BS_AX_VOLTAGE;
    S->A = &bs_axes[S->ax];
    gtk_container_set_border_width(GTK_CONTAINER(v), 12);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), v);
    S->page = sw;
    g_object_set_data(G_OBJECT(sw), "sgui", S);
    /* MNEMONIC-MENU: benchmarks-page (no Alt+letters on this page: the tab bar and the launchers use the free ones) */
    {   /* the page's own name (its tab is one word: "Undervolt", "Overclock", "Efficiency", "VRAM speed") */
        char *mk = g_markup_printf_escaped("<big><b>%s</b></big>", S->A->title);
        l = lbl(NULL, 0);
        gtk_label_set_markup(GTK_LABEL(l), mk);
        g_free(mk);
        gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
    }
    S->card = lbl("", 0);
    cls(S->card, "burner-section", 1);
    gtk_box_pack_start(GTK_BOX(v), S->card, FALSE, FALSE, 0);
    /* the run: status, result, table, plot */
    S->runbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    S->status = lbl("", 1);
    cls(S->status, "burner-section", 1);
    gtk_box_pack_start(GTK_BOX(S->runbox), S->status, FALSE, FALSE, 0);
    S->result = lbl("", 1);
    gtk_box_pack_start(GTK_BOX(S->runbox), S->result, FALSE, FALSE, 0);
    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    S->steps = gtk_list_store_new(SC_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    tv = tview(S->steps, scols, SC_N);
    {   /* 3.0 phase 9 triple check: the Result column gives way (ellipsized at 300 pixels), so a long "ENDS HERE: ..." row
           does not push the Speed (bandwidth) column out of sight; the whole text is in the result and the records */
        GtkTreeViewColumn *rc = gtk_tree_view_get_column(GTK_TREE_VIEW(tv), SC_RESULT);
        GList *cells = rc ? gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(rc)) : NULL;
        if (cells) g_object_set(cells->data, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
        g_list_free(cells);
        if (rc) { gtk_tree_view_column_set_max_width(rc, 300); gtk_tree_view_column_set_expand(rc, TRUE); }
    }
    s2 = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(s2), 220);
    gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(s2), 520);
    gtk_container_add(GTK_CONTAINER(s2), tv);
    gtk_box_pack_start(GTK_BOX(h), s2, TRUE, TRUE, 0);
    S->plot = gtk_drawing_area_new();
    gtk_widget_set_size_request(S->plot, 420, 220);
    gtk_widget_set_tooltip_text(S->plot, S->ax == BS_AX_VRAM ? "The bandwidth at each memory clock tested: it should keep rising. Where it stops "
                                         "rising or falls, the memory re-sends data instead of getting faster, and the search ends." :
                                         "The value under test (orange) and GPU Burnin's speed (blue) over the time of the search.");
    g_signal_connect(S->plot, "draw", G_CALLBACK(on_draw), S);
    gtk_box_pack_start(GTK_BOX(h), S->plot, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(S->runbox), h, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), S->runbox, FALSE, FALSE, 4);   /* right under the card: a running search is seen first */
    if (S->ax == BS_AX_CLOCK)
        l = lbl("SRS raises the card's core clock offset step by step and loads the card with GPU Burnin at every step, until a step fails "
                "(wrong results, a GPU reset, a hang, the card disappearing) or the card gets slower instead of faster (it is past its "
                "useful point). Then it goes back to the last value that passed and suggests that value minus a safety margin. Before the "
                "first value above the suggested cap (+500 MHz) the search pauses and asks you to type a number; without it, it ends "
                "there. Every value goes through SRS's GPU service and all its checks. Only the clock offset is changed: never the power "
                "limit, never the voltage, never the fans. At the end the card is back on the values it had when the search began.", 1);
    else if (S->ax == BS_AX_VRAM)
        l = lbl("SRS raises the card's highest memory clock step by step. At every step GPU Burnin fills most of the free video memory with "
                "changing patterns, reads every value back and compares it, and then measures the bandwidth. A wrong value ends the search. "
                "Graphics memory re-sends data that arrived wrong without saying so: memory clocked too fast often shows no wrong value "
                "at all and only gets slower. So the search also ends when the bandwidth stops rising, and suggests one step below the "
                "step with the best bandwidth. Every value goes through SRS's GPU service and all its checks. Only the memory clock is "
                "changed: never the power limit, the voltage or the core clock, and not the memory timings. At the end the card is back "
                "on the values it had when the search began.", 1);
    else if (S->ax == BS_AX_POWER)
        l = lbl("SRS tries a few LOWER power limits - never one above the limit the card has now, and never one above its factory limit - "
                "and loads the card with GPU Burnin at each. It measures the speed and the power the card draws, and suggests the limit "
                "that did the most work per watt while keeping most of the speed. This is a table, not a hunt for a failure: every row "
                "runs. Every value goes through SRS's GPU service and all its checks; the voltage, the clocks and the fans are never "
                "changed, and SRS never suggests more power. At the end the card is back on the values it had when the search began.", 1);
    else
    l = lbl("SRS lowers the card's voltage offset step by step and loads the card with GPU Burnin at every step, until a step fails "
            "(wrong results, a GPU reset, a hang, the card disappearing). Then it goes back to the last value that passed and suggests "
            "that value plus a safety margin. Every value goes through SRS's GPU service and all its checks; the power limit, the clocks "
            "and the fans are never changed. At the end the card is back on the values it had when the search began.", 1);
    gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
    S->nums = lbl("", 1);
    gtk_box_pack_start(GTK_BOX(v), S->nums, FALSE, FALSE, 0);
    /* 3.1.0: the efficiency page's choice to start above factory (shown only for a card whose limit now is above it) */
    S->above_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    S->above_note = lbl("", 1);
    cls(S->above_note, "burner-orange", 1);
    S->above_tick = gtk_check_button_new_with_label("Start at your present limit (above factory)");
    gtk_widget_set_tooltip_text(S->above_tick, "Only for a card whose power limit now is above its factory limit. The table then starts at that "
                                "limit and goes down; Start asks you to type the first power limit to confirm it. Never above the limit the card has now.");
    g_signal_connect(S->above_tick, "toggled", G_CALLBACK(on_above), S);
    gtk_box_pack_start(GTK_BOX(S->above_box), S->above_note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(S->above_box), S->above_tick, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), S->above_box, FALSE, FALSE, 0);
    S->crash = lbl("", 1);
    cls(S->crash, "burner-red", 1);
    gtk_box_pack_start(GTK_BOX(v), S->crash, FALSE, FALSE, 0);
    S->b_forget = gtk_button_new_with_label("Forget this step...");
    gtk_widget_set_tooltip_text(S->b_forget, "Lets the next search test that value again. It was not proven safe; asks first (Cancel is the default).");
    gtk_widget_set_halign(S->b_forget, GTK_ALIGN_START);
    g_object_set_data(G_OBJECT(S->b_forget), "target", (gpointer)tg[S->ax][0]);   /* the tab's test dump names buttons by this */
    g_signal_connect(S->b_forget, "clicked", G_CALLBACK(on_forget), S);
    gtk_box_pack_start(GTK_BOX(v), S->b_forget, FALSE, FALSE, 0);
    /* the warning, always on the page (and again in the dialog before the start) */
    fr = gtk_frame_new("Before you start");
    grid = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 10);
    for (i = 0; (t = bs_warning_par(S->ax, i, &head)); i++) {
        char *mk = g_markup_printf_escaped("<b>%s</b> %s", head, t);
        l = lbl(NULL, 1);
        gtk_label_set_markup(GTK_LABEL(l), mk);
        if (!i) cls(l, "burner-orange", 1);
        g_free(mk);
        gtk_box_pack_start(GTK_BOX(grid), l, FALSE, FALSE, 0);
    }
    gtk_container_add(GTK_CONTAINER(fr), grid);
    gtk_box_pack_start(GTK_BOX(v), fr, FALSE, FALSE, 4);
    /* Options */
    ex = gtk_expander_new("Options");
    grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 8);
    S->o_secs = sp(1, 600, 10, BS_DEF_SECONDS, "How long GPU Burnin loads the card at every value. Longer is more careful and slower.");
    S->o_final = sp(0, 60, 1, BS_DEF_FINAL_S / 60, "The final check at the suggestion, in minutes of load (60 s load, 15 s pause). 0 = none: the result then says \"not checked\".");
    if (S->ax == BS_AX_CLOCK) {
        S->o_start = sp(0, 1000, 25, 0, "The first value tested: the clock offset the card has now, or 0 (factory).");
        S->o_to = sp(0, 1000, 25, 1000, "The last value the search may reach: at most the clock ceiling of SRS's GPU service. The search pauses at "
                                        "the suggested cap (+500 MHz) and goes past it only when you type this number then.");
    } else if (S->ax == BS_AX_POWER) {
        S->o_start = sp(1, 2000, 5, 1, "The first (highest) power limit tested: never above the limit the card has now, and never above its factory "
                                       "limit unless you tick \"Start at your present limit\" (a card above factory only; Start then asks you to type it).");
        S->o_to = sp(1, 2000, 5, 1, "The last (lowest) power limit tested: not below the card's own lowest power limit.");
    } else if (S->ax == BS_AX_VRAM) {
        S->o_start = sp(1, 5000, 25, 1, "The first memory clock tested: always the one the card has now (the search only goes up from it, and that first step "
                                        "is measured without a change). SRS cannot read the "
                                        "factory memory clock; if another program raised it, go back to factory settings first.");
        S->o_to = sp(1, 5000, 25, 1, "The last memory clock the search may reach: at most the driver's highest.");
        /* (3.0: a step field - on a card above 2500 MHz the 25 MHz default is below the 1 % a step needs) */
        S->o_step = sp(bs_axes[BS_AX_VRAM].min_step, bs_axes[BS_AX_VRAM].max_step, 5, bs_axes[BS_AX_VRAM].def_step,
                       "How far each step raises the memory clock (MHz). Its lowest is the smallest step whose bandwidth rise can be told "
                       "from the probe's noise: 25 MHz, or 1 % of the first memory clock (rounded up to 5 MHz) on a card above 2500 MHz. "
                       "A larger step is coarser and quicker.");
    } else {
    S->o_start = sp(-100, 0, 10, 0, "The first value tested (0 = factory).");
    S->o_to = sp(-110, 0, 10, -110, "The last value tested. Down to SRS's GPU service's floor (-110 mV unless the administrator moved it); past -110 mV, Start asks you to type the value.");
    }
    gtk_grid_attach(GTK_GRID(grid), lbl("Seconds per step", 0), 0, 0, 1, 1); gtk_grid_attach(GTK_GRID(grid), S->o_secs, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), lbl("Final check (minutes)", 0), 0, 1, 1, 1); gtk_grid_attach(GTK_GRID(grid), S->o_final, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), lbl(S->ax == BS_AX_CLOCK ? "First value (MHz)" : S->ax == BS_AX_POWER ? "First power limit (W)" :
                                        S->ax == BS_AX_VRAM ? "First memory clock (MHz)" : "First value (mV)", 0), 0, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), S->o_start, 1, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), lbl(S->ax == BS_AX_CLOCK ? "Last value (MHz)" : S->ax == BS_AX_POWER ? "Last power limit (W)" :
                                        S->ax == BS_AX_VRAM ? "Last memory clock (MHz)" : "Last value (mV)", 0), 0, 3, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), S->o_to, 1, 3, 1, 1);
    if (S->o_step) {
        gtk_grid_attach(GTK_GRID(grid), lbl("Step (MHz)", 0), 0, 4, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), S->o_step, 1, 4, 1, 1);
        g_signal_connect(S->o_step, "value-changed", G_CALLBACK(on_opt), S);
    }
    S->o_limit = sp(70, 100, 1, BS_DEF_LIMIT_C, "GPU Burnin stops a step when the card reaches this temperature (the hotspot / junction when it "
                    "reports one, else the edge). The same limit for every search and Quick tune, remembered for you. Above 100 C you type "
                    "the value to confirm it; never above the card's own critical temperature minus 5 C.");
    {
        AtkObject *a = gtk_widget_get_accessible(S->o_limit);
        if (a) atk_object_set_name(a, "Temperature limit in degrees C");
    }
    S->o_limit_note = lbl("", 1);
    cls(S->o_limit_note, "dim-label", 1);
    gtk_grid_attach(GTK_GRID(grid), lbl("Temperature limit (\u00b0C)", 0), 0, 5, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), S->o_limit, 1, 5, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), S->o_limit_note, 2, 5, 1, 1);
    if (S->ax == BS_AX_VOLTAGE) {   /* 4.2.1: the pulsed load */
        char pt[120], tt[700];
        snprintf(pt, sizeof pt, "Pulsed load (%d s full load, %d s idle, again and again)", BPL_DEF_ON_S, BPL_DEF_OFF_S);
        snprintf(tt, sizeof tt, "Every load of the search - each step and each load of the final check - is switched on and off: %d s of full load, "
                 "then %d s idle. Some cards fail on a sudden change from idle to full load (a hang or a GPU reset), not under a steady "
                 "load, so this finds an undervolt that also survives those changes. Each step still lasts the seconds set above, idle "
                 "parts included; a GPU reset in an idle part fails that step.", BPL_DEF_ON_S, BPL_DEF_OFF_S);
        S->o_pulse = gtk_check_button_new_with_label(pt);
        gtk_widget_set_tooltip_text(S->o_pulse, tt);
        gtk_grid_attach(GTK_GRID(grid), S->o_pulse, 0, 6, 3, 1);
        g_signal_connect(S->o_pulse, "toggled", G_CALLBACK(on_opt), S);
    }
    gtk_container_add(GTK_CONTAINER(ex), grid);
    gtk_box_pack_start(GTK_BOX(v), ex, FALSE, FALSE, 0);
    g_signal_connect(S->o_limit, "value-changed", G_CALLBACK(on_limit), S);
    g_signal_connect(S->o_secs, "value-changed", G_CALLBACK(on_opt), S);
    g_signal_connect(S->o_final, "value-changed", G_CALLBACK(on_opt), S);
    g_signal_connect(S->o_start, "value-changed", G_CALLBACK(on_opt), S);
    g_signal_connect(S->o_to, "value-changed", G_CALLBACK(on_opt), S);
    /* Start / Stop */
    S->why = lbl("", 1);
    cls(S->why, "burner-orange", 1);
    gtk_box_pack_start(GTK_BOX(v), S->why, FALSE, FALSE, 0);
    /* (owner F7) "Test anyway while LACT runs": shown only while LACT runs and the administrator allows tests then */
    S->lact_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    {
        char lw[700];
        bw_lact_words(1, 1, lw, sizeof lw);   /* the one text Try a setting's "Test anyway" uses too */
        S->lact_note = lbl(lw, 1);
    }
    cls(S->lact_note, "burner-orange", 1);
    S->lact_tick = gtk_check_button_new_with_label("Test anyway while LACT runs (this search only; LACT puts its own values back)");
    g_object_set_data(G_OBJECT(S->lact_tick), "target", (gpointer)tg[S->ax][6]);   /* the tab's test dump names buttons by this */
    g_signal_connect(S->lact_tick, "toggled", G_CALLBACK(on_opt), S);
    gtk_box_pack_start(GTK_BOX(S->lact_box), S->lact_note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(S->lact_box), S->lact_tick, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), S->lact_box, FALSE, FALSE, 0);
    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    S->saved = gtk_check_button_new_with_label("I have saved my work and closed other programs");
    g_object_set_data(G_OBJECT(S->saved), "target", (gpointer)tg[S->ax][1]);   /* the tab's test dump names buttons by this */
    g_signal_connect(S->saved, "toggled", G_CALLBACK(on_saved), S);
    S->b_start = gtk_button_new_with_label("Start the search...");
    gtk_widget_set_tooltip_text(S->b_start, "Shows the warning once more; the search starts only when you confirm it (Cancel is the default).");
    g_object_set_data(G_OBJECT(S->b_start), "target", (gpointer)tg[S->ax][2]);   /* the tab's test dump names buttons by this */
    g_signal_connect(S->b_start, "clicked", G_CALLBACK(on_start), S);
    S->b_stop = gtk_button_new_with_label("Stop");
    gtk_widget_set_tooltip_text(S->b_stop, "Ends the step at once. The search's tuning session puts the card back on its start values (after a GPU "
                                           "reset, SRS's GPU service waits for quiet first). No final check; at most a partial suggestion.");
    g_object_set_data(G_OBJECT(S->b_stop), "target", (gpointer)tg[S->ax][3]);   /* the tab's test dump names buttons by this */
    g_signal_connect(S->b_stop, "clicked", G_CALLBACK(on_stop), S);
    gtk_widget_set_sensitive(S->b_stop, FALSE);
    S->b_pause = gtk_button_new_with_label("Answer the pause...");
    gtk_widget_set_tooltip_text(S->b_pause, "The search waits at the suggested cap. This opens its question again: go on past the cap (you type "
                                            "the number it shows), or end the search there. \"Decide later\" is the default.");
    g_object_set_data(G_OBJECT(S->b_pause), "target", (gpointer)tg[S->ax][5]);
    g_signal_connect(S->b_pause, "clicked", G_CALLBACK(on_pause), S);
    gtk_box_pack_start(GTK_BOX(h), S->saved, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), S->b_start, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), S->b_stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), S->b_pause, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), h, FALSE, FALSE, 4);
    /* history */
    fr = gtk_frame_new("History");
    grid = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 6);
    S->hist = gtk_list_store_new(HC_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    tv = tview(S->hist, hcols, HC_N);
    s2 = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(s2), 120);
    gtk_container_add(GTK_CONTAINER(s2), tv);
    gtk_box_pack_start(GTK_BOX(grid), s2, TRUE, TRUE, 0);
    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    S->b_hist = gtk_button_new_with_label("Refresh");
    g_object_set_data(G_OBJECT(S->b_hist), "target", (gpointer)tg[S->ax][4]);   /* the tab's test dump names buttons by this */
    g_signal_connect(S->b_hist, "clicked", G_CALLBACK(on_hist), S);
    gtk_box_pack_start(GTK_BOX(h), S->b_hist, FALSE, FALSE, 0);
    l = lbl("Run records, event logs and messages: ~/.local/state/srs/burner-runs. Results: ~/.local/share/srs/burner-results "
            "(sysreport-search burner history).", 1);
    cls(l, "dim-label", 1);
    gtk_box_pack_start(GTK_BOX(h), l, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(grid), h, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(fr), grid);
    gtk_box_pack_start(GTK_BOX(v), fr, FALSE, FALSE, 4);
    /* MNEMONIC-END */
    g_signal_connect(sw, "destroy", G_CALLBACK(on_destroy), S);
    gtk_widget_show_all(sw);
    gtk_widget_set_no_show_all(S->crash, TRUE);
    gtk_widget_set_no_show_all(S->b_forget, TRUE);
    gtk_widget_set_no_show_all(S->why, TRUE);
    gtk_widget_set_no_show_all(S->lact_box, TRUE);
    gtk_widget_set_visible(S->lact_box, FALSE);
    gtk_widget_set_no_show_all(S->above_box, TRUE);   /* (power_boxes shows it when the card is above factory) */
    gtk_widget_set_visible(S->above_box, FALSE);
    gtk_widget_set_no_show_all(S->runbox, TRUE);
    gtk_widget_set_visible(S->runbox, FALSE);
    gtk_widget_set_no_show_all(S->b_pause, TRUE);
    gtk_widget_set_visible(S->b_pause, FALSE);
    refresh(S);
    hist_fill(S);
    /* a search runs: its own page shows it (from its log's start); refresh above did that already, or named another one */
    if (!S->following && gtr_running(&run_pid, run, sizeof run) && run[0] && run_axis(run) == S->ax) follow(S, run);
    S->watch = g_timeout_add(1000, watch_tick, S);
    {   /* (tests) the script drives ONE page: SRS_TEST_SEARCH_PAGE names it (undervolt when not set) */
        const char *pg = getenv("SRS_TEST_SEARCH_PAGE");
        if (bs_axis_find(pg && *pg ? pg : "undervolt") == S->ax) script_start(S);
    }
    return sw;
}

/* ------------------------------------------------------------------ (owner, Quick tune) the same Start, from another page */
static int search_begin(sgui *S, int start, int to, int seconds, int final_s, int lact, const char *tag, char *run, size_t rn,
                        char *why, size_t wn, int *ltp, int *wasp);
GtkWidget *gtune_search_dialog(void) { return g_sdlg; }

int gtune_search_state(GtkWidget *page, char *status, size_t sn, char *why, size_t wn)
{
    sgui *S = page ? g_object_get_data(G_OBJECT(page), "sgui") : NULL;
    if (sn) status[0] = 0;
    if (wn) why[0] = 0;
    if (!S || S->dead) return 0;
    snprintf(status, sn, "%s", gtk_label_get_text(GTK_LABEL(S->status)));
    if (gtk_widget_get_visible(S->why)) snprintf(why, wn, "%s", gtk_label_get_text(GTK_LABEL(S->why)));
    return S->following;
}

/* one box set as if typed, and read back: a box quietly clamps a number outside its range, so a value it does not take is
   said instead of being changed */
static int box_set(GtkWidget *w, int v, const char *what, char *why, size_t n)
{
    double lo, hi;
    if (!w) return 0;
    gtk_spin_button_get_range(GTK_SPIN_BUTTON(w), &lo, &hi);
    if (v < lo || v > hi) { snprintf(why, n, "the %s (%d) is outside what this search takes now (%.0f to %.0f)", what, v, lo, hi); return -1; }
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(w), v);
    if (spin(w) != v) { snprintf(why, n, "the %s (%d) is not a value this search's box takes", what, v); return -1; }
    return 0;
}

int gtune_search_begin(GtkWidget *page, int start, int to, int seconds, int final_s, int saved, int lact, const char *tag,
                       char *run, size_t rn, char *why, size_t wn)
{
    sgui *S = page ? g_object_get_data(G_OBJECT(page), "sgui") : NULL;
    int was, lt = 0, rc, keep[4], keep_ov;
    if (rn) run[0] = 0;
    if (wn) why[0] = 0;
    if (!S || S->dead) { snprintf(why, wn, "the search page is not there"); return -1; }
    if (S->following) { snprintf(why, wn, "this search is running already: its progress is shown, Stop ends it"); return -1; }
    if (cc_active() || cc_running_anywhere()) {   /* 3.2 (Quick tune's Test / Find); a run in another SRS too */
        snprintf(why, wn, "the Core Cycler is running; wait for it or press Stop on its tab");
        return -1;
    }
    if (lg_blocked(LG_BURNER_SEARCH, why, wn)) return -1;   /* 4.0 (Task 10): the cross-chain gate (a CO search, Memory Test ...) */
    if (g_sdlg) { snprintf(why, wn, "a dialog of a search page is open: close it first"); return -1; }
    if (!saved) { snprintf(why, wn, "tick \"I have saved my work and closed other programs\" first"); return -1; }
    refresh(S);   /* the page's own ranges and reasons, for this card now */
    if (S->following) { snprintf(why, wn, "a search is running already: its progress is shown, Stop ends it"); return -1; }
    /* the page's own boxes are put back afterwards: Quick tune's numbers are for this one Start */
    keep[0] = spin(S->o_secs); keep[1] = spin(S->o_start); keep[2] = spin(S->o_to); keep[3] = spin(S->o_final);
    keep_ov = S->final_s_override;
    rc = search_begin(S, start, to, seconds, final_s, lact, tag, run, rn, why, wn, &lt, &was);
    if (S->dead) return rc;   /* (L9) its boxes are gone: nothing to put back */
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_secs), keep[0]);
    if (!S->following) {   /* (a running search's page shows its own numbers) */
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_start), keep[1]);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_to), keep[2]);
    }
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(S->o_final), keep[3]);
    S->final_s_override = keep_ov;
    S->run_tag[0] = 0;
    nums_update(S);
    return rc;
}
static int search_begin(sgui *S, int start, int to, int seconds, int final_s, int lact, const char *tag, char *run, size_t rn,
                        char *why, size_t wn, int *ltp, int *wasp)
{
    int was, lt = 0, at = 0;
    /* (3.1.0: the tag first - a Quick tune Test of one power limit is a table of one row, and the page's own check must know) */
    snprintf(S->run_tag, sizeof S->run_tag, "%s", tag && *tag ? tag : "");
    /* 3.1.0: Quick tune's power row above factory (a card above factory: at most its limit now) - the page's own tick, for
       this one Start; its Start dialog asks for the typed number */
    if (S->ax == BS_AX_POWER && S->above_offer && S->idx >= 0 && S->st->gpu[S->idx].cap_default_w != GTN_NONE &&
        start > S->st->gpu[S->idx].cap_default_w && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->above_tick))) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->above_tick), TRUE);
        at = 1;
    }
    if (box_set(S->o_secs, seconds, "seconds per step", why, wn) || box_set(S->o_start, start, "first value", why, wn) ||
        box_set(S->o_to, to, "last value", why, wn)) {
        if (at) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->above_tick), FALSE);
        return -1;
    }
    if (final_s % 60 && gtd_test_hooks_ok(1)) S->final_s_override = final_s;   /* (tests: seconds, as the page's own test script sets them) */
    else { S->final_s_override = -1; if (box_set(S->o_final, final_s / 60, "final check (minutes)", why, wn)) return -1; }
    was = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->saved));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->saved), TRUE);   /* (the caller's own tick, with the same words) */
    refresh(S);
    if (lact && S->lact_offer && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->lact_tick))) {
        /* (owner F7) the caller's "Test anyway while LACT runs" - only where this page offers it itself (LACT runs and the
           administrator allows it); on_start passes --override-lact and unticks it after this one search */
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->lact_tick), TRUE);
        lt = 1;
    }
    *ltp = lt;
    *wasp = was;
    if (!gtk_widget_get_sensitive(S->b_start)) {
        if (gtk_widget_get_visible(S->why) && *gtk_label_get_text(GTK_LABEL(S->why))) snprintf(why, wn, "%s", gtk_label_get_text(GTK_LABEL(S->why)));
        else snprintf(why, wn, "%s", gtk_label_get_text(GTK_LABEL(S->nums)));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->saved), was);
        if (lt) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->lact_tick), FALSE);
        if (at) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->above_tick), FALSE);
        return -1;
    }
    on_start(NULL, S);   /* the page's own Start: its dialog (the warning, the typed value), its argv, its follow */
    if (S->dead) {   /* (third Fable check L9) the window went under the Start dialog (the tray's Quit): its widgets are gone */
        snprintf(why, wn, "the window was closed");
        return S->following ? 0 : 1;
    }
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->saved), was);
    if (lt && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->lact_tick)))   /* (cancelled: never remembered) */
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->lact_tick), FALSE);
    if (at && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(S->above_tick)))   /* (3.1.0: for this one Start, never remembered) */
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(S->above_tick), FALSE);
    if (S->following) { snprintf(run, rn, "%s", S->run); return 0; }
    if (gtk_widget_get_visible(S->why) && *gtk_label_get_text(GTK_LABEL(S->why))) { snprintf(why, wn, "%s", gtk_label_get_text(GTK_LABEL(S->why))); return -1; }
    snprintf(why, wn, "cancelled in the Start dialog: nothing was changed");
    return 1;
}
