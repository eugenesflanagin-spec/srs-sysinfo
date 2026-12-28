/* SPDX-License-Identifier: GPL-3.0-or-later */
/* gpu_tune_quick_gui.c - the SRS Burner tab's "Quick tune" page (see gpu_tune_quick_gui.h): the first page of the tab,
 * after the owner's Tux Burner AMD Tuning page - the card now on the left, the plan on the right, the buttons, the output
 * and the history at the bottom.
 *
 * Rules (the owner's, and the same as the pages it fronts):
 *   - no new way to the card: Apply... stages the ticked rows on Try a setting and opens ITS Apply dialog (every warning,
 *     every typed confirmation, the LACT question, its tuning session); the go-back buttons and Limits and LACT... press
 *     Try a setting's own buttons; Test..., Find best... and Stress test the plan... start a search page's own Start
 *     (gtune_search_begin: its warning dialog, its typed value past -110 mV, its argv to the runner with every detector,
 *     its put-back); Save as profile... and Export to LACT... open the Profiles page's own dialogs;
 *   - Preview sends nothing: it shows what SRS's GPU service would write (gtune_plan, its two read questions only);
 *   - one tuning session at a time: while a search or test runs, the page shows its progress and Stop, nothing else starts;
 *   - never a silently greyed button: a Test... or Find best... that cannot start says why next to it, with the one action
 *     that fixes it (a tick, Limits and LACT..., Unlock GPU tuning...) as a button beside the reason;
 *   - "Apply through LACT..." (lact_api.c): SRS's own checks first (as Save for LACT: the card's ranges, SRS's floor and
 *     ceiling, no raised voltage, no power limit above factory, no clock offset above the suggested cap), then LACT's
 *     values now -> new in the profile LACT has in force, then LACT applies them and waits; SRS asks "Keep these
 *     settings?" and confirms ONLY on the user's click (Cancel, closing the dialog or the time running out reverts);
 *     then SRS reads LACT and the card back. Not while a search runs; Try a setting's session ends first ("keep").
 * AMD cards only (NVIDIA: Try a setting).
 *
 * Tests (tests/burner-quick-test.sh): SRS_TEST_QUICK_SCRIPT=FILE drives the page and the dialogs it opens (its own, Try a
 * setting's, the search pages', the Profiles page's) and SRS_TEST_QUICK_LOG=FILE gets what they show; only with
 * SRS_TESTING=1, a made-up /sys and a test socket (gpu_tune_gui_dlg.h), never on the real system.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "gpu_tune_quick_gui.h"
#include "gpu_tune_gui.h"
#include "burner_agree.h"
#include "burner_profile.h"
#include "burner_search.h"
#include "burner_warn.h"
#include "gpu_tune.h"
#include "gpu_tune_gui_dlg.h"
#include "gpu_tune_run.h"
#include "lact_api.h"
#include "load_gate.h"   /* 4.0: lg_blocked(LG_BURNER_SEARCH) */

#include <ctype.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { Q_VO, Q_SCLK, Q_MCLK, Q_POWER, Q_N };
static const int q_axis[Q_N] = { BS_AX_VOLTAGE, BS_AX_CLOCK, BS_AX_VRAM, BS_AX_POWER };
static const char *const q_key[Q_N] = { "vo", "sclk", "mclk", "power" };
/* what a fix button next to a reason does */
enum { FX_NONE, FX_TICK_LACT, FX_TICK_DEEP, FX_TICK_SAVED, FX_LIMITS, FX_UNLOCK, FX_PAGE, FX_LOAD };
enum { HQ_STARTED, HQ_SEARCH, HQ_RANGE, HQ_RESULT, HQ_RUN, HQ_N };

typedef struct qgui qgui;
typedef struct {
    qgui *Q;
    int i;
    const char *title, *unit;
    int sign;
    GtkWidget *titlel, *spin, *tick, *b_test, *b_find, *note, *fix, *range;
    int ok, lo, hi, now;
    int fx;                         /* FX_*: what the fix button does */
    int filled;                     /* the box got the card's value once */
} qrow;

struct qgui {
    GtkWidget *page, *tool, *search[BS_AX_N], *profiles;
    GtkWidget *l_card, *l_vo, *l_sclk, *l_mclk, *l_power, *l_fan, *l_temp, *l_live, *l_svc, *l_lact, *l_cc, *l_confl, *l_lim, *l_amd;
    qrow row[Q_N];
    GtkWidget *deep, *deep_note, *lact_box, *lact, *lact_note, *saved, *b_limits;
    GtkWidget *blk_note, *blk_fix;  /* what keeps every test and search from starting now, and its one fix */
    int blk_fx;
    GtkWidget *d_stress, *d_step, *d_final;
    GtkWidget *d_limit, *d_limit_unit;  /* 3.1: the searches' shared temperature limit (gtune_search_limit_get) */
    int limit_asking;
    GtkWidget *b_preview, *b_apply, *b_stress, *b_save, *b_export, *b_lact, *b_load, *b_start, *b_factory, *plan_note;
    GtkWidget *runbox, *prog, *prog2, *b_stop;
    GtkWidget *resbox, *res, *b_use, *b_applynow, *b_lactsave, *b_saveprof;
    GtkTextBuffer *out;
    GtkWidget *outv;
    GtkListStore *hist;
    GtkWidget *histv;
    gtune_status *st;
    int idx;
    char pci[16];
    int deep_ok;                    /* the floor value was typed for the deep tick */
    int setting;                    /* the page sets a control itself (no reaction) */
    /* the run followed */
    int following, kind, ax, ri;    /* kind: 0 Find best, 1 Test, 2 Stress test the plan */
    char run[64], evp[600];
    long off;
    guint timer, tick_t;
    int total, index, value, seconds, final_s, passes, fails, final_on, hot, power;
    int fc_on, fc_off, fc_pass, fc_pausing;   /* 3.1.0 (owner): the final check's load / pause, its loads that passed, its pause */
    int live_read;                  /* 3.1.0 (owner: a header said the start value was "now"): the card's values were read
                                       while the run goes on (refresh); 0 = they are still those read before it began */
    double step_t;
    time_t began;
    /* its end */
    int ended, have_sugg, sugg, checked, returned, res_ax, res_ri, res_value;
    char res_run[64];
    int dead, hold;
    int lact_busy;                  /* a LACT request (or the wait for LACT's timer) runs: the test script waits */
    guint out_t;                    /* (third Fable check L11) waiting for the outcome of Try a setting's Apply... */
    unsigned out_seq;
    time_t out_until;
};

static GtkWidget *g_qdlg;           /* the page's own dialog that is open now (tests read it) */
static FILE *g_qlog;
static char **g_qscript;
static int g_qline, g_qclick, g_qwait;

static void refresh(qgui *Q);
static void rows_check(qgui *Q);
static void on_lact_apply(GtkButton *b, gpointer d);

/* ------------------------------------------------------------------ small helpers */
static GtkWidget *lbl(const char *text, int wrap)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (wrap) { gtk_label_set_line_wrap(GTK_LABEL(l), TRUE); gtk_label_set_max_width_chars(GTK_LABEL(l), 70); }
    return l;
}
static void cls(GtkWidget *w, const char *c, int on)
{
    GtkStyleContext *sc = gtk_widget_get_style_context(w);
    if (on) gtk_style_context_add_class(sc, c); else gtk_style_context_remove_class(sc, c);
}
static void aname(GtkWidget *w, const char *name)   /* the accessible name a screen reader says */
{
    AtkObject *a = gtk_widget_get_accessible(w);
    if (a) atk_object_set_name(a, name);
}
static GtkWidget *qbtn(const char *label, const char *tip, GCallback cb, gpointer d)
{
    GtkWidget *b = strchr(label, '_') ? gtk_button_new_with_mnemonic(label) : gtk_button_new_with_label(label);
    gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, d);
    return b;
}
static const char *fv(char *b, size_t n, int v, const char *unit, int sign)
{
    if (v == GTN_NONE) snprintf(b, n, "-");
    else if (sign && v) snprintf(b, n, "%+d %s", v, unit);
    else snprintf(b, n, "%d %s", v, unit);
    return b;
}
static GtkWindow *top(qgui *Q) { GtkWidget *t = gtk_widget_get_toplevel(Q->page); return GTK_IS_WINDOW(t) ? GTK_WINDOW(t) : NULL; }
static const gtune_gpu *gpu(qgui *Q) { return Q->st && Q->idx >= 0 ? &Q->st->gpu[Q->idx] : NULL; }
static int spinv(GtkWidget *s) { return gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(s)); }
/* LACT runs, as the search pages see it (owner F7): its socket, or the service's automatic-return answer "test-anyway" */
static int lact_test(qgui *Q)
{
    const gtune_gpu *g = gpu(Q);
    return Q->st && (Q->st->lact.running || (g && !strcmp(g->svc_auto_return, "test-anyway")));
}
static int ticked(GtkWidget *t) { return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(t)); }

/* a plain message in the output box (with the time); orange ones are also the page's last warning */
static void say(qgui *Q, const char *fmt, ...)
{
    char b[2400], t[16];
    GtkTextIter e;
    va_list ap;
    time_t now = time(NULL);
    struct tm tm;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (g_qlog) { fprintf(g_qlog, "output: %s\n", b); fflush(g_qlog); }
    if (Q->dead) return;
    localtime_r(&now, &tm);
    strftime(t, sizeof t, "%H:%M:%S  ", &tm);
    gtk_text_buffer_get_end_iter(Q->out, &e);
    gtk_text_buffer_insert(Q->out, &e, t, -1);
    gtk_text_buffer_insert(Q->out, &e, b, -1);
    gtk_text_buffer_insert(Q->out, &e, "\n", -1);
    gtk_text_buffer_get_end_iter(Q->out, &e);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(Q->outv), &e, 0, FALSE, 0, 1);
}

/* dialogs (default button: Cancel, as on every SRS Burner page) */
static GtkWidget *dlg_new(qgui *Q, const char *title, const char *ok, GtkWidget **box)
{
    GtkWidget *d = gtk_dialog_new_with_buttons(title, top(Q), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, NULL, NULL);
    GtkWidget *c = gtk_dialog_add_button(GTK_DIALOG(d), ok ? "_Cancel" : "_Close", GTK_RESPONSE_CANCEL);
    if (ok) g_object_set_data(G_OBJECT(d), "ok", gtk_dialog_add_button(GTK_DIALOG(d), ok, GTK_RESPONSE_OK));
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    gtk_widget_set_can_default(c, TRUE);
    gtk_widget_grab_default(c);
    gtk_window_set_default_size(GTK_WINDOW(d), 720, -1);
    g_object_set_data(G_OBJECT(d), "cancel", c);
    *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(*box), 14);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), *box, TRUE, TRUE, 0);
    return d;
}
static int dlg_run(qgui *Q, GtkWidget **dl)
{
    int r = gtd_run(dl, &Q->hold, &g_qdlg);
    return Q->dead ? GTK_RESPONSE_CANCEL : r;
}
static void dpar(GtkWidget *box, const char *head, const char *text, int orange)
{
    GtkWidget *l = lbl(NULL, 1);
    char *mk = head && *head ? g_markup_printf_escaped("<b>%s</b> %s", head, text) : g_markup_escape_text(text, -1);
    gtk_label_set_markup(GTK_LABEL(l), mk);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 90);
    if (orange) cls(l, "burner-orange", 1);
    g_free(mk);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 2);
}

/* ------------------------------------------------------------------ the card now */
static void card_now(qgui *Q)
{
    const gtune_gpu *g = gpu(Q);
    const gtune_status *st = Q->st;
    char t[1600], a[32], b[32], c[32];
    if (!g) {
        gtk_label_set_text(GTK_LABEL(Q->l_card), st && st->testmode ? "Test mode: the real graphics card is not read" : "No graphics card found");
        return;
    }
    snprintf(t, sizeof t, "%s  (%s, PCI %s)%s", g->name, g->card, g->pci, Q->following && !Q->live_read ?
             "  -  the values below were read before this run began (it changes them; SRS reads them again at its end)" : "");
    gtk_label_set_text(GTK_LABEL(Q->l_card), t);
    snprintf(t, sizeof t, "Voltage offset: %s", fv(a, sizeof a, g->vo_mv, "mV", 1));
    gtk_label_set_text(GTK_LABEL(Q->l_vo), t);
    snprintf(t, sizeof t, "Core clock offset: %s", fv(a, sizeof a, g->sclk_off_mhz, "MHz", 1));
    gtk_label_set_text(GTK_LABEL(Q->l_sclk), t);
    snprintf(t, sizeof t, "Memory clock (highest): %s", fv(a, sizeof a, g->mclk_max_mhz, "MHz", 0));
    gtk_label_set_text(GTK_LABEL(Q->l_mclk), t);
    snprintf(t, sizeof t, "Power limit: %s (factory %s, the card's maximum %s)", fv(a, sizeof a, g->cap_w, "W", 0),
             fv(b, sizeof b, g->cap_default_w, "W", 0), fv(c, sizeof c, g->cap_max_w, "W", 0));
    gtk_label_set_text(GTK_LABEL(Q->l_power), t);
    {
        gtune_fan f;
        char fw[600];
        if (!gtune_fan_read(st, Q->idx, &f)) { gtune_fan_words(&f, fw, sizeof fw); snprintf(t, sizeof t, "Fan: %s", fw); }
        else snprintf(t, sizeof t, "Fan: -");
        gtk_label_set_text(GTK_LABEL(Q->l_fan), t);
    }
    if (g->edge_c < 0 && g->junction_c < 0) snprintf(t, sizeof t, "Temperatures: the card reports none");
    else snprintf(t, sizeof t, "Temperatures: edge %s, hotspot %s", g->edge_c < 0 ? "-" : (snprintf(a, sizeof a, "%.0f C", g->edge_c), a),
                  g->junction_c < 0 ? "-" : (snprintf(b, sizeof b, "%.0f C", g->junction_c), b));
    gtk_label_set_text(GTK_LABEL(Q->l_temp), t);
    snprintf(t, sizeof t, "Now: %s clock, %s voltage, %s power", g->clock_mhz < 0 ? "-" : (snprintf(a, sizeof a, "%.0f MHz", g->clock_mhz), a),
             g->vddgfx_mv < 0 ? "-" : (snprintf(b, sizeof b, "%.0f mV", g->vddgfx_mv), b), g->power_w < 0 ? "-" : (snprintf(c, sizeof c, "%.0f W", g->power_w), c));
    gtk_label_set_text(GTK_LABEL(Q->l_live), t);
    /* the status lines: the GPU service, LACT, CoolerControl, conflicting programs, SRS's limits */
    if (st->svc.state == GSD_RUNNING)
        snprintf(t, sizeof t, "GPU service: running%s%s", st->svc.locked[0] ? " - changes locked: " : !strcmp(st->svc.mode, "read-only") ? " (read only)" : "",
                 st->svc.locked[0] ? st->svc.locked : "");
    else snprintf(t, sizeof t, "GPU service: %s", st->svc.msg[0] ? st->svc.msg : st->svc.state == GSD_ABSENT ? "not set up or not running" : "not answering");
    gtk_label_set_text(GTK_LABEL(Q->l_svc), t);
    if (st->lact.running)
        snprintf(t, sizeof t, "LACT: running%s%s%s - %s", st->lact.has_profile ? ", profile \"" : "", st->lact.has_profile ? st->lact.profile : "",
                 st->lact.has_profile ? "\"" : "", g->svc_allow_lact ? "your administrator allows \"Test anyway\"" : "\"Test anyway\" is not allowed");
    else snprintf(t, sizeof t, "LACT: not running");
    gtk_label_set_text(GTK_LABEL(Q->l_lact), t);
    if (st->svc.cc_state[0] && strcmp(st->svc.cc_state, "none")) snprintf(t, sizeof t, "CoolerControl: %s", st->svc.cc_text[0] ? st->svc.cc_text : st->svc.cc_state);
    else snprintf(t, sizeof t, "CoolerControl: %s", st->svc.cc_state[0] ? "not running" : "-");
    gtk_label_set_text(GTK_LABEL(Q->l_cc), t);
    {
        gtune_conflicts cf;
        gtune_conflicts_read(st, &cf);
        if (!cf.n) snprintf(t, sizeof t, "Conflicting programs: none");
        else {
            char *nl;
            snprintf(t, sizeof t, "Conflicting programs: %s", cf.list[0] == '-' ? cf.list + 2 : cf.list);
            if ((nl = strchr(t, '\n'))) *nl = 0;
            if (cf.n > 1) snprintf(t + strlen(t), sizeof t - strlen(t), " (and %d more: Try a setting, Switch them off...)", cf.n - 1);
        }
        gtk_label_set_text(GTK_LABEL(Q->l_confl), t);
        cls(Q->l_confl, "burner-orange", cf.n > 0);
    }
    snprintf(t, sizeof t, "SRS's limits: undervolt floor %s (suggested %+d mV), clock ceiling %s (suggested %s)%s%s",
             fv(a, sizeof a, g->svc_floor_mv, "mV", 1), BS_DEEP_CONFIRM_MV, fv(b, sizeof b, g->svc_ceiling_mhz, "MHz", 1),
             fv(c, sizeof c, g->svc_suggest_cap_mhz, "MHz", 1), g->svc_limits_error[0] ? " - " : "", g->svc_limits_error);
    gtk_label_set_text(GTK_LABEL(Q->l_lim), t);
}

/* ------------------------------------------------------------------ the plan's rows */
static void row_range(qgui *Q, qrow *r)
{
    const gtune_gpu *g = gpu(Q);
    int floor, ceil;
    char t[200], a[32], b[32], c[32];
    r->ok = 0;
    r->lo = r->hi = r->now = GTN_NONE;
    if (g && g->od == 1 && !gtune_is_nvidia(g)) {
        floor = g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : BP_DEFAULT_FLOOR_MV;
        ceil = g->svc_ceiling_mhz != GTN_NONE ? g->svc_ceiling_mhz : BP_DEFAULT_CEILING_MHZ;
        switch (r->i) {
        case Q_VO:   /* to SRS's floor - past the suggested -110 mV only with the deep tick and its typed value */
            if (g->r_vo[0] == GTN_NONE || g->vo_mv == GTN_NONE) break;
            if (!(Q->deep_ok && ticked(Q->deep)) && floor < BS_DEEP_CONFIRM_MV) floor = BS_DEEP_CONFIRM_MV;
            r->lo = g->r_vo[0] > floor ? g->r_vo[0] : floor; r->hi = 0; r->now = g->vo_mv; r->ok = r->lo <= 0;
            break;
        case Q_SCLK:
            if (g->sclk_off_mhz == GTN_NONE || g->r_sclk[0] == GTN_NONE || g->r_sclk[1] == GTN_NONE) break;
            r->lo = g->r_sclk[0]; r->hi = g->r_sclk[1] < ceil ? g->r_sclk[1] : ceil; r->now = g->sclk_off_mhz; r->ok = r->lo <= r->hi;
            break;
        case Q_MCLK:
            if (g->mclk_max_mhz == GTN_NONE || g->r_mclk[0] == GTN_NONE || g->r_mclk[1] == GTN_NONE) break;
            r->lo = g->mclk_min_mhz != GTN_NONE && g->mclk_min_mhz > g->r_mclk[0] ? g->mclk_min_mhz : g->r_mclk[0];
            r->hi = g->r_mclk[1]; r->now = g->mclk_max_mhz; r->ok = r->lo <= r->hi;
            break;
        default:
            if (g->cap_w == GTN_NONE || g->cap_min_w == GTN_NONE || g->cap_max_w == GTN_NONE) break;
            r->lo = g->cap_min_w; r->hi = g->cap_max_w; r->now = g->cap_w; r->ok = r->lo <= r->hi;
        }
    }
    Q->setting++;
    if (r->ok) {
        int v = spinv(r->spin);
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(r->spin), r->lo, r->hi);
        /* the card's value the first time (and Load current values); afterwards what the user typed stays */
        if (!r->filled || v < r->lo || v > r->hi) gtk_spin_button_set_value(GTK_SPIN_BUTTON(r->spin), r->now < r->lo ? r->lo : r->now > r->hi ? r->hi : r->now);
        r->filled = 1;
        snprintf(t, sizeof t, "%s to %s, %s %s.  ", fv(a, sizeof a, r->lo, r->unit, r->sign), fv(b, sizeof b, r->hi, r->unit, r->sign),
                 Q->following && !Q->live_read ? "at the start" : "now", fv(c, sizeof c, r->now, r->unit, r->sign));
    } else snprintf(t, sizeof t, "SRS cannot change this on this card");
    Q->setting--;
    gtk_label_set_text(GTK_LABEL(r->range), t);
    gtk_widget_set_sensitive(r->spin, r->ok);
    gtk_widget_set_sensitive(r->tick, r->ok);
}

/* the numbers of a search or test from a row: start, last value. 0 = fine; -1 = not (why, *fx the one action that fixes it) */
static int row_plan(qgui *Q, qrow *r, int test, int *start, int *to, char *why, size_t n, int *fx)
{
    const gtune_gpu *g = gpu(Q);
    int v = spinv(r->spin), floor, cap, origin, step;
    char a[32], b[32];
    *fx = FX_NONE;
    if (!g) { snprintf(why, n, "No graphics card that SRS can tune was found."); return -1; }
    if (!r->ok) { snprintf(why, n, "SRS cannot change this setting on this card."); return -1; }
    switch (r->i) {
    case Q_VO:
        floor = g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : BP_DEFAULT_FLOOR_MV;
        if (g->r_vo[0] != GTN_NONE && g->r_vo[0] > floor) floor = g->r_vo[0];
        if (test) { *start = *to = v; return 0; }
        *start = v;
        *to = floor < BS_DEEP_CONFIRM_MV && !(Q->deep_ok && ticked(Q->deep)) ? BS_DEEP_CONFIRM_MV : floor;
        if (*start <= *to) {
            if (floor < BS_DEEP_CONFIRM_MV && *to == BS_DEEP_CONFIRM_MV) {
                snprintf(why, n, "The search would start at %s, already at the suggested floor (%d mV). Your administrator moved the floor to %+d mV: "
                         "tick \"Allow values past the suggested floor\" to search deeper.", fv(a, sizeof a, v, "mV", 1), BS_DEEP_CONFIRM_MV, floor);
                *fx = FX_TICK_DEEP;
            } else {
                snprintf(why, n, "The search would start at %s, already at SRS's undervolt floor (%s): there is nothing deeper to search. Start from a "
                         "higher value (type it in the box), or ask the administrator to move the floor (Limits and LACT...).",
                         fv(a, sizeof a, v, "mV", 1), fv(b, sizeof b, *to, "mV", 1));
                *fx = FX_LIMITS;
            }
            return -1;
        }
        return 0;
    case Q_SCLK:
        if (v < 0) { snprintf(why, n, "A search or test of the core clock starts at 0 MHz or higher (the box shows %+d MHz).", v); return -1; }
        cap = g->svc_suggest_cap_mhz != GTN_NONE ? g->svc_suggest_cap_mhz : BP_SUGGESTED_CAP_MHZ;
        if (cap > BP_SUGGESTED_CAP_MHZ) cap = BP_SUGGESTED_CAP_MHZ;
        if (r->hi != GTN_NONE && cap > r->hi) cap = r->hi;
        if (test) { *start = *to = v; return 0; }
        *start = v;
        *to = cap;   /* (one click: up to the suggested cap; past it the Find a safe overclock page asks at its pause) */
        if (*start >= *to) {
            snprintf(why, n, "The search would start at %+d MHz, already at the suggested cap (%+d MHz). To go past it, use the Find a safe "
                     "overclock page: it pauses at the cap and asks you to type the number.", v, cap);
            *fx = FX_PAGE;
            return -1;
        }
        return 0;
    case Q_MCLK:
        step = bs_vram_def_step(g->mclk_max_mhz);
        if (test) {   /* the VRAM search needs at least 3 memory clocks, from the one the card has now up */
            *start = g->mclk_max_mhz;
            *to = v;
            if (v < *start + (BS_VRAM_MIN_VALUES - 1) * step) {
                snprintf(why, n, "A memory clock test runs from the card's memory clock now (%d MHz) up to this value in %d MHz steps, and needs at "
                         "least %d of them: type %d MHz or more.", *start, step, BS_VRAM_MIN_VALUES, *start + (BS_VRAM_MIN_VALUES - 1) * step);
                return -1;
            }
            return 0;
        }
        /* 3.1.0 (the owner's hands-on test, 2026-12-01): Find best VRAM speed always starts at the card's memory clock now
           and only goes up, whatever the box says - 3.0.99 started from a lower value in the box (1259 MHz on a card at 1375
           MHz), its first write lowered the memory clock, and the PC froze. The row's note shows "from .. to" before Start */
        *start = g->mclk_max_mhz;
        *to = r->hi;
        if (*to < *start + (BS_VRAM_MIN_VALUES - 1) * step) {
            snprintf(why, n, "From the card's memory clock now (%d MHz) to the driver's highest (%d MHz) there is no room for a search (%d steps of "
                     "%d MHz). The search only goes up from the card's memory clock now.", *start, *to, BS_VRAM_MIN_VALUES, step);
            return -1;
        }
        return 0;
    default:
        origin = g->cap_w == GTN_NONE || g->cap_default_w == GTN_NONE ? GTN_NONE : g->cap_w < g->cap_default_w ? g->cap_w : g->cap_default_w;
        if (origin == GTN_NONE) { snprintf(why, n, "The card does not report its power limit and its factory limit."); return -1; }
        /* 3.1.0 (the owner's hands-on test): a card whose limit now is ABOVE factory (374 W of 304 W) may be tested and searched
           from above factory too - never above the limit it has now; the search page's Start dialog asks for the number typed */
        if (v > origin && !(g->cap_w > g->cap_default_w && v <= g->cap_w && (g->cap_max_w == GTN_NONE || v <= g->cap_max_w))) {
            if (g->cap_w > g->cap_default_w)
                snprintf(why, n, "Tests and searches of the power limit run only at or below the limit the card has now, %d W: they never raise "
                         "it. Type %d W or less (above the factory %d W the Start dialog asks you to type the number). To run the card "
                         "higher, use Apply... (it asks you to type the number too).", g->cap_w, g->cap_w, g->cap_default_w);
            else
                snprintf(why, n, "Tests and searches of the power limit run only at or below %d W (the lower of the limit now and factory): they "
                         "never raise the power limit. Type %d W or less. To run the card higher, use Apply... (above the factory %d W it asks "
                         "you to type the number).", origin, origin, g->cap_default_w);
            return -1;
        }
        if (test) { *start = *to = v; return 0; }
        *start = v;
        *to = g->cap_min_w == GTN_NONE ? v : bs_eff_floor(g->cap_min_w, g->cap_default_w);
        if (*to >= *start) *to = g->cap_min_w;
        if (*to >= *start) { snprintf(why, n, "%d W is already the card's lowest power limit: there is nothing lower to try.", v); return -1; }
        return 0;
    }
}

/* the common reasons before any test or search: 0 = none */
static int run_blocked(qgui *Q, char *why, size_t n, int *fx)
{
    const gtune_gpu *g = gpu(Q);
    char w[600];
    *fx = FX_NONE;
    if (!g) { snprintf(why, n, "No graphics card that SRS can tune was found."); return -1; }
    if (gtune_is_nvidia(g)) { snprintf(why, n, "Quick tune is for AMD cards in this version: use Try a setting."); return -1; }
    if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) { snprintf(why, n, "Accept the GPU tuning agreement first."); *fx = FX_UNLOCK; return -1; }
    if (Q->following || gtr_running(NULL, NULL, 0)) { snprintf(why, n, "A search or test is running (one at a time): its progress is shown below; Stop ends it."); return -1; }
    if (lg_blocked(LG_BURNER_SEARCH, why, n)) {   /* 4.0 (Task 10): a CO search, Memory Test, a CPU check, the Core Cycler (any SRS) */
        if (n) why[0] = (char)toupper((unsigned char)why[0]);
        return -1;
    }
    if (!gtune_can_write(Q->st, Q->idx, w, sizeof w)) { snprintf(why, n, "Nothing can be changed now: %s", w); return -1; }
    if (lact_test(Q) && !g->svc_allow_lact) {
        snprintf(why, n, "LACT is running, and your administrator does not allow \"Test anyway\" while it runs. Use Apply through LACT..., or "
                 "allow it in Limits and LACT... (administrator password).");
        *fx = FX_LIMITS;
        return -1;
    }
    if (lact_test(Q) && !ticked(Q->lact)) { snprintf(why, n, "LACT is running: tick \"Test anyway while LACT runs\" first."); *fx = FX_TICK_LACT; return -1; }
    if (!ticked(Q->saved)) { snprintf(why, n, "Tick \"I have saved my work and closed other programs\" first."); *fx = FX_TICK_SAVED; return -1; }
    return 0;
}

static const char *fx_label(int fx)
{
    switch (fx) {   /* (third Fable check: the coordinator's call, queued for the owner) each says exactly which box it ticks */
    case FX_TICK_LACT: return "Tick \"Test anyway while LACT runs\"";
    case FX_TICK_DEEP: return "Tick \"Allow values past the suggested floor\"...";
    case FX_TICK_SAVED: return "Tick \"I have saved my work\"";
    case FX_LIMITS: return "Limits and LACT...";
    case FX_UNLOCK: return "Unlock GPU tuning...";
    case FX_PAGE: return "Open the search page";
    case FX_LOAD: return "Load current values";
    default: return "";
    }
}

static void row_note(qgui *Q, qrow *r, const char *text, int orange, int fx)
{
    gtk_label_set_text(GTK_LABEL(r->note), text);
    cls(r->note, "burner-orange", orange);
    r->fx = fx;
    gtk_button_set_label(GTK_BUTTON(r->fix), fx_label(fx));
    gtk_widget_set_visible(r->fix, fx != FX_NONE);
    (void)Q;
}

/* what keeps every test and search from starting (one line above the rows, with its fix), and every row's note: what
   Find best... would do, or why that row cannot start (and the fix) */
static void rows_check(qgui *Q)
{
    int i, fx, s, t, bl = 0;
    char why[700], a[32], b[32];
    if (!Q->following) bl = run_blocked(Q, why, sizeof why, &fx) != 0;
    else { bl = 1; fx = FX_NONE; snprintf(why, sizeof why, "A test or search is running (one at a time): its progress is below, and Stop ends it."); }
    gtk_label_set_text(GTK_LABEL(Q->blk_note), bl ? why : "");
    gtk_widget_set_visible(Q->blk_note, bl);
    Q->blk_fx = bl ? fx : FX_NONE;
    gtk_button_set_label(GTK_BUTTON(Q->blk_fix), fx_label(Q->blk_fx));
    gtk_widget_set_visible(Q->blk_fix, Q->blk_fx != FX_NONE);
    for (i = 0; i < Q_N; i++) {
        qrow *r = &Q->row[i];
        int busy = Q->following;
        gtk_widget_set_sensitive(r->b_test, !busy);
        gtk_widget_set_sensitive(r->b_find, !busy);
        if (busy) { row_note(Q, r, i == Q->ri ? "Running: see the progress below." : "Waits until the run below has ended.", 0, FX_NONE); continue; }
        if (row_plan(Q, r, 0, &s, &t, why, sizeof why, &fx)) { row_note(Q, r, why, 1, fx); continue; }
        snprintf(why, sizeof why, "Find best: %s to %s, %d s per step, %d min final check.", fv(a, sizeof a, s, r->unit, r->sign),
                 fv(b, sizeof b, t, r->unit, r->sign), spinv(Q->d_step), spinv(Q->d_final));
        row_note(Q, r, why, 0, FX_NONE);
    }
}

static void do_fix(qgui *Q, int fx, int ri)
{
    char why[600];
    switch (fx) {
    case FX_TICK_LACT: gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Q->lact), TRUE); break;
    case FX_TICK_SAVED: gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Q->saved), TRUE); break;
    case FX_TICK_DEEP: gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Q->deep), TRUE); break;
    case FX_LIMITS: if (gtune_tool_press(Q->tool, "limits", why, sizeof why)) say(Q, "Limits and LACT... cannot open: %s.", why); break;
    case FX_UNLOCK: if (gtune_tool_press(Q->tool, "unlock", why, sizeof why)) say(Q, "Unlock GPU tuning... cannot open: %s.", why); break;
    case FX_PAGE: {
        GtkWidget *st = gtk_widget_get_parent(Q->page);
        if (st && GTK_IS_STACK(st) && Q->search[q_axis[ri]]) gtk_stack_set_visible_child(GTK_STACK(st), Q->search[q_axis[ri]]);
        break; }
    case FX_LOAD: break;
    default: break;
    }
    refresh(Q);
}
static void on_fix(GtkButton *b, gpointer d) { qrow *r = d; (void)b; do_fix(r->Q, r->fx, r->i); }
static void on_blk_fix(GtkButton *b, gpointer d) { qgui *Q = d; (void)b; do_fix(Q, Q->blk_fx, 0); }

/* ------------------------------------------------------------------ following a run (the search page runs it) */
/* the kind of a run from its id: 1 = a Test, 2 = the plan's stress test (Quick tune's tags), 0 = a search */
static int run_kind(const char *run)
{
    return gtr_run_is_test(run);   /* (gpu_tune_run.c: the one rule) */
}
static void hist_fill(qgui *Q)
{
    bs_record *rec = g_new0(bs_record, 100);
    int n = gtr_history_list(rec, 100), i;
    gtk_list_store_clear(Q->hist);
    for (i = 0; i < n; i++) {
        GtkTreeIter it;
        char st[24], range[80], a[24], b[24];
        int ax = bs_axis_find(rec[i].kind);
        const bs_axis *A = &bs_axes[ax >= 0 ? ax : 0];
        snprintf(st, sizeof st, "%.16s", rec[i].started);
        if (strlen(st) > 10) st[10] = ' ';
        snprintf(range, sizeof range, "%s to %s, %d s", fv(a, sizeof a, rec[i].start, A->unit, A->sign),
                 fv(b, sizeof b, rec[i].last_value != BS_NONE ? rec[i].last_value : rec[i].stop, A->unit, A->sign), rec[i].seconds);
        gtk_list_store_append(Q->hist, &it);
        {
            int kind = run_kind(rec[i].run);
            char title[80], res[1100];
            if (kind) snprintf(title, sizeof title, "%s (%s)", kind == 1 ? "Test" : "Stress test of the plan", A->what);
            else snprintf(title, sizeof title, "%s", A->title);
            if (kind && ax != BS_AX_VRAM)   /* one value: passed or not (its record's "suggestion" is a search's, not a test's) */
                snprintf(res, sizeof res, "%s %s", fv(a, sizeof a, rec[i].start, A->unit, A->sign),
                         rec[i].have_good && rec[i].last_good == rec[i].start ? "passed" : rec[i].failure[0] ? "FAILED" : "no verdict");
            else snprintf(res, sizeof res, "%s", rec[i].summary);
            gtk_list_store_set(Q->hist, &it, HQ_STARTED, st, HQ_SEARCH, title, HQ_RANGE, range, HQ_RESULT, res, HQ_RUN, rec[i].run, -1);
        }
    }
    g_free(rec);
}

static void progress_text(qgui *Q)
{
    char t[600], a[32], hot[24] = "";
    const bs_axis *A = &bs_axes[Q->ax];
    long left = 0;
    if (!Q->following) return;
    if (Q->total > 0 && Q->index > 0) {
        left = (long)(Q->total - Q->index) * Q->seconds + (long)(Q->seconds - (Q->step_t > 0 ? Q->step_t : 0)) + (Q->final_on ? 0 : Q->final_s);
        if (left < 0) left = 0;
        if (Q->hot > 0) snprintf(hot, sizeof hot, " Hottest: %d C.", Q->hot);
        snprintf(t, sizeof t, "Step %d of %d: %s - about %ld min %02ld s left. Passed so far: %d, failed: %d.%s",
                 Q->index, Q->total, fv(a, sizeof a, Q->value, A->unit, A->sign), left / 60, left % 60, Q->passes, Q->fails, hot);
        if (Q->final_on) {   /* 3.1.0 (owner: it looked endless): the search page's own line - passed, the pause, the time left */
            size_t l;
            bs_final_progress(t, sizeof t, fv(a, sizeof a, Q->value, A->unit, A->sign), Q->index, Q->total, Q->fc_pass, Q->fc_on, Q->fc_off,
                              Q->fc_pausing ? -1 : Q->step_t, Q->fc_pausing);
            l = strlen(t);
            if (!(Q->fc_pausing && Q->index >= Q->total)) snprintf(t + l, sizeof t - l, " Its length: Durations, Final check.");
        }
    } else snprintf(t, sizeof t, "%s: starting...", Q->kind == 1 ? "Test" : Q->kind == 2 ? "Stress test of the plan" : A->title);
    gtk_label_set_text(GTK_LABEL(Q->prog), t);
}

/* the one plain sentence at the end */
static void run_end(qgui *Q, const bs_event *e)
{
    const bs_axis *A = &bs_axes[Q->ax];
    char t[1400], a[32];
    /* the runner's summary (e->text) begins with the safe text when a start value had crashed the card (3.1.0, so no
       reader cuts it): left out here, as the sentence below says it once, at its end */
    const char *tx = e->text[0] ? e->text : e->ending;
    size_t sl = strlen(e->safe_text);
    if (sl && !strncmp(tx, e->safe_text, sl)) {
        tx += sl;
        while (*tx == ' ') tx++;
        if (!*tx) tx = e->ending;
    }
    Q->ended = 1;
    Q->have_sugg = e->have_suggestion;
    Q->sugg = e->suggestion;
    Q->checked = e->checked;
    Q->returned = e->returned;
    Q->res_ax = Q->ax;
    Q->res_ri = Q->ri;
    Q->res_value = Q->kind == 1 && Q->ax != BS_AX_VRAM ? Q->value : e->suggestion;
    snprintf(Q->res_run, sizeof Q->res_run, "%s", Q->run);
    if (Q->kind == 1 && Q->ax == BS_AX_VRAM)   /* (several memory clocks: the search's own words) */
        snprintf(t, sizeof t, "Memory clock test up to %s: %s%s", fv(a, sizeof a, Q->value, A->unit, A->sign), tx,
                 e->returned && !e->safe_text[0] ? " The card is back on the values it had before." : "");
    else if (Q->kind == 1 || Q->kind == 2)
        snprintf(t, sizeof t, "%s %s: %s.%s%s", Q->kind == 2 ? "The plan's stress test at" : "Test of", fv(a, sizeof a, Q->value, A->unit, A->sign),
                 Q->fails ? "FAILED" : Q->passes ? "passed" : "no verdict", e->safe_text[0] ? " " : "",
                 e->safe_text[0] ? e->safe_text : e->returned ? " The card is back on the values it had before." :
                 " SRS could not confirm that the card is back on the values it had before: check the card now.");
    else if (e->have_suggestion)
        snprintf(t, sizeof t, "%s suggests %s (%s).%s", A->title, fv(a, sizeof a, e->suggestion, A->unit, A->sign),
                 e->checked ? "it passed the final check" : "NOT checked: no final check passed",
                 e->safe_text[0] ? "" : e->returned ? " The card is back on the values it had before." : "");
    else snprintf(t, sizeof t, "%s found no suggestion: %s", A->title, tx);
    /* 3.1.0: a start value had crashed the card - what was put back instead, said in full (after the sentence above; a
       Test's / stress test's sentence already carries it) */
    if (e->safe_text[0] && !(Q->kind == 1 && Q->ax != BS_AX_VRAM) && Q->kind != 2) {
        size_t l = strlen(t);
        snprintf(t + l, sizeof t - l, " %s", e->safe_text);
    }
    gtk_label_set_text(GTK_LABEL(Q->res), t);
    cls(Q->res, "burner-orange", Q->fails > 0 || (!e->have_suggestion && Q->kind == 0) || !e->returned || e->safe_text[0]);
    say(Q, "%s", t);
    {   /* the result buttons: a value to use (a test that passed, a search's suggestion) */
        int have = (Q->kind == 1 && Q->ax != BS_AX_VRAM && Q->passes && !Q->fails) || ((Q->kind == 0 || Q->ax == BS_AX_VRAM) && Q->kind != 2 && e->have_suggestion);
        gtk_widget_set_visible(Q->resbox, TRUE);
        gtk_widget_set_visible(Q->b_use, have);
        gtk_widget_set_visible(Q->b_applynow, have);
        gtk_widget_set_visible(Q->b_lactsave, have && Q->st->lact.running);
        gtk_widget_set_visible(Q->b_saveprof, have);
    }
}

static void on_event(qgui *Q, const bs_event *e)
{
    switch (e->kind) {
    case BSE_START: Q->total = e->total; Q->passes = Q->fails = 0; Q->index = 0;
        Q->fc_on = e->final_load_s > 0 ? e->final_load_s : 0; Q->fc_off = e->final_pause_s > 0 ? e->final_pause_s : 0; Q->fc_pass = Q->fc_pausing = 0; break;
    case BSE_STEP: Q->final_on = 0; Q->index = e->index; Q->total = e->total; Q->value = e->value; Q->seconds = e->seconds; Q->step_t = 0; break;
    case BSE_FINAL: Q->final_on = 1; Q->fc_pausing = 0; Q->index = e->index; Q->total = e->total; Q->value = e->value; Q->seconds = e->seconds; Q->step_t = 0; break;
    case BSE_SAMPLE: Q->step_t = e->step_t_s; if (e->hot_c != BS_NONE && e->hot_c > Q->hot) Q->hot = e->hot_c; break;
    case BSE_RESULT: case BSE_FINAL_RESULT:
        if (e->verdict == BSV_PASS) Q->passes++; else if (e->verdict == BSV_FAIL) Q->fails++;
        if (e->kind == BSE_FINAL_RESULT && e->verdict == BSV_PASS && e->index > 0) { Q->fc_pass++; Q->fc_pausing = 1; }
        if (e->hot_c != BS_NONE && e->hot_c > Q->hot) Q->hot = e->hot_c;
        break;
    case BSE_END: run_end(Q, e); break;
    default: break;
    }
}

static void follow_stop(qgui *Q)
{
    Q->following = 0;
    snprintf(Q->res_run, sizeof Q->res_run, "%s", Q->run);   /* (its lock is held a moment longer: never followed again) */
    if (Q->timer) { g_source_remove(Q->timer); Q->timer = 0; }
    gtk_widget_set_sensitive(Q->b_stop, FALSE);
    if (!Q->ended) {   /* the search page's last words (it did not start, it was killed, ...) */
        char st[700], why[700];
        gtune_search_state(Q->search[Q->ax], st, sizeof st, why, sizeof why);
        gtk_label_set_text(GTK_LABEL(Q->res), why[0] ? why : st);
        cls(Q->res, "burner-orange", 1);
        gtk_widget_set_visible(Q->resbox, TRUE);
        gtk_widget_set_visible(Q->b_use, FALSE);
        gtk_widget_set_visible(Q->b_applynow, FALSE);
        gtk_widget_set_visible(Q->b_lactsave, FALSE);
        gtk_widget_set_visible(Q->b_saveprof, FALSE);
        say(Q, "%s", why[0] ? why : st);
    }
    gtk_label_set_text(GTK_LABEL(Q->prog), "");
    gtk_widget_set_visible(Q->runbox, FALSE);
    hist_fill(Q);
    refresh(Q);
}

static gboolean follow_tick(gpointer d)
{
    qgui *Q = d;
    FILE *f;
    char *line = NULL, st[700], why[700];
    size_t cap = 0;
    ssize_t got;
    if (Q->dead) { Q->timer = 0; return G_SOURCE_REMOVE; }
    if ((f = fopen(Q->evp, "r"))) {
        if (Q->off) fseek(f, Q->off, SEEK_SET);
        while ((got = getline(&line, &cap, f)) > 0) {
            bs_event e;
            if (line[got - 1] != '\n') break;
            Q->off = ftell(f);
            if (bs_event_parse(line, &e)) on_event(Q, &e);
        }
        free(line);
        fclose(f);
    }
    progress_text(Q);
    {   /* the search page follows the same run; when it stops (the end, or a run that died) so does this page */
        int pf = gtune_search_state(Q->search[Q->ax], st, sizeof st, why, sizeof why);
        gtk_label_set_text(GTK_LABEL(Q->prog2), st);
        if (!pf && (Q->ended || !gtr_running(NULL, NULL, 0))) { follow_stop(Q); Q->timer = 0; return G_SOURCE_REMOVE; }
    }
    return G_SOURCE_CONTINUE;
}

static void follow(qgui *Q, int ax, int ri, int kind, const char *run)
{
    Q->ax = ax;
    Q->ri = ri;
    Q->kind = kind;
    snprintf(Q->run, sizeof Q->run, "%s", run);
    gtr_events_path(run, Q->evp, sizeof Q->evp);
    Q->off = 0;
    Q->ended = 0;
    Q->total = Q->index = Q->passes = Q->fails = Q->final_on = Q->hot = 0;
    Q->final_s = kind == 0 ? spinv(Q->d_final) * 60 : 0;
    Q->following = 1;
    Q->live_read = 0;   /* 3.1.0: the card's values shown are from before the run: said so (the header and the rows) */
    card_now(Q);
    {
        int i;
        for (i = 0; i < Q_N; i++) row_range(Q, &Q->row[i]);
    }
    Q->began = time(NULL);
    gtk_widget_set_visible(Q->resbox, FALSE);
    gtk_widget_set_visible(Q->runbox, TRUE);
    gtk_widget_set_sensitive(Q->b_stop, TRUE);
    progress_text(Q);
    rows_check(Q);
    if (!Q->timer) Q->timer = g_timeout_add(500, follow_tick, Q);
}

/* Test... / Find best... / Stress test the plan...: the search page's own Start with these numbers */
static void start_run(qgui *Q, int ri, int kind)
{
    qrow *r = &Q->row[ri];
    int fx, s, t, ax = q_axis[ri], rc, secs, fin;
    char why[900], run[64];
    if (run_blocked(Q, why, sizeof why, &fx) || (kind != 2 && row_plan(Q, r, kind == 1, &s, &t, why, sizeof why, &fx))) {
        row_note(Q, r, why, 1, fx);
        say(Q, "%s", why);
        return;
    }
    if (kind == 2) { s = t = gpu(Q)->vo_mv; }   /* the plan's stress test: the card as it is, one step at its own voltage offset */
    secs = kind == 0 ? spinv(Q->d_step) : spinv(Q->d_stress);
    fin = kind == 0 ? spinv(Q->d_final) * 60 : 0;
    if (g_qlog && getenv("SRS_TEST_QUICK_FINAL_S")) fin = kind == 0 ? atoi(getenv("SRS_TEST_QUICK_FINAL_S")) : 0;   /* (tests: seconds) */
    say(Q, "%s: %s %d to %d, %d s per step%s. The search page's own Start dialog asks first.", kind == 1 ? "Test" : kind == 2 ? "Stress test of the plan" :
        bs_axes[ax].title, bs_axes[ax].what, s, t, secs, fin ? ", then the final check" : "");
    rc = gtune_search_begin(Q->search[ax], s, t, secs, fin, ticked(Q->saved), lact_test(Q) && ticked(Q->lact), kind == 1 ? "test" : kind == 2 ? "plan" : NULL,
                            run, sizeof run, why, sizeof why);
    if (Q->dead) return;   /* (third Fable check L9) the window went under the search page's Start dialog: its widgets are gone */
    if (ticked(Q->lact)) {   /* (M3) "Test anyway while LACT runs" counts for this one run, as on the search pages: never remembered */
        Q->setting++;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Q->lact), FALSE);
        Q->setting--;
        rows_check(Q);
    }
    if (rc == 0) { follow(Q, ax, ri, kind, run); say(Q, "Started (%s). Stop ends it at once; the card then goes back to the values it had.", run); }
    else if (rc == 1) say(Q, "Cancelled. Nothing was changed.");
    else {
        row_note(Q, r, why, 1, FX_PAGE);
        say(Q, "Not started: %s", why);
    }
}
static void on_test(GtkButton *b, gpointer d) { qrow *r = d; (void)b; start_run(r->Q, r->i, 1); }
static void on_find(GtkButton *b, gpointer d) { qrow *r = d; (void)b; start_run(r->Q, r->i, 0); }
static void on_stop(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    (void)b;
    if (gtr_stop()) say(Q, "No search is running.");
    else say(Q, "Stopping: the search ends its step at once; its tuning session puts the card back on the values it had.");
}

/* ------------------------------------------------------------------ the plan: Preview, Apply..., Stress test, profile, LACT */
static int plan_values(qgui *Q, int v[4])
{
    int i, n = 0;
    for (i = 0; i < Q_N; i++) {
        v[i] = Q->row[i].ok && ticked(Q->row[i].tick) ? spinv(Q->row[i].spin) : GTN_NONE;
        n += v[i] != GTN_NONE;
    }
    return n;
}
static void want_of(const int v[4], bp_want *w)
{
    memset(w, 0, sizeof *w);
    if (v[Q_VO] != GTN_NONE) { w->has_vo = 1; w->vo_mv = v[Q_VO]; }
    if (v[Q_SCLK] != GTN_NONE) { w->has_sclk = 1; w->sclk_off_mhz = v[Q_SCLK]; }
    if (v[Q_MCLK] != GTN_NONE) { w->has_mclk = 1; w->mclk_max_mhz = v[Q_MCLK]; }
    if (v[Q_POWER] != GTN_NONE) { w->has_power = 1; w->power_w = v[Q_POWER]; }
}

static void on_preview(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    int v[4];
    bp_want w;
    FILE *f;
    char *t = NULL;
    size_t l = 0;
    GtkWidget *dl, *box, *tv, *sw;
    (void)b;
    if (!gpu(Q)) { say(Q, "No graphics card that SRS can tune was found."); return; }
    if (!plan_values(Q, v)) { say(Q, "Preview: no row is ticked. Tick \"change\" on the rows you want, then Preview shows what would be written."); return; }
    want_of(v, &w);
    if ((f = open_memstream(&t, &l))) { gtune_plan(f, 0, Q->pci, &w, 0); fclose(f); }   /* the service's own checks; nothing is sent */
    dl = dlg_new(Q, "Preview (nothing is written)", NULL, &box);
    dpar(box, "", "What SRS's GPU service would write for the ticked rows, in its own order and by its own checks. Nothing was sent: Apply... "
                  "does the change, with every warning.", 0);
    tv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(tv), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    {   /* without the report's first line (it names the program and the computer) */
        const char *body = t ? strstr(t, "\n\n") : NULL;
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), body ? body + 2 : t ? t : "", -1);
    }
    free(t);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(sw, 700, 340);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 4);
    say(Q, "Preview: SRS showed what would be written. Nothing was sent.");
    dlg_run(Q, &dl);
    gtd_end(&dl);
}

/* (third Fable check L11) the outcome of Try a setting's Apply... (done, not made, cancelled), said here too */
static gboolean outcome_tick(gpointer d)
{
    qgui *Q = d;
    char t[900];
    if (Q->dead) { Q->out_t = 0; return G_SOURCE_REMOVE; }
    if (gtune_tool_outcome(t, sizeof t) != Q->out_seq) {
        say(Q, "Try a setting's Apply: %s.", t);
        Q->out_t = 0;
        refresh(Q);
        return G_SOURCE_REMOVE;
    }
    if (time(NULL) > Q->out_until) { Q->out_t = 0; return G_SOURCE_REMOVE; }   /* (its dialog never opened, or was left open for long) */
    return G_SOURCE_CONTINUE;
}
/* values on Try a setting, and ITS Apply dialog */
static void apply_values(qgui *Q, const int v[4], const char *what)
{
    char why[600];
    unsigned seq = gtune_tool_outcome(NULL, 0);
    if (gtune_tool_stage(Q->tool, Q->pci, v, 1, NULL, why, sizeof why)) { say(Q, "%s cannot be applied now: %s.", what, why); return; }
    say(Q, "%s: Try a setting's Apply dialog shows every warning and asks; nothing is sent before Apply there.", what);
    Q->out_seq = seq;
    Q->out_until = time(NULL) + 30 * 60;
    if (!Q->out_t) Q->out_t = g_timeout_add(500, outcome_tick, Q);
}
static void on_apply(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    int v[4];
    (void)b;
    if (!plan_values(Q, v)) { say(Q, "Apply: no row is ticked. Tick \"change\" on the rows to apply."); return; }
    apply_values(Q, v, "The plan");
}
static void on_stress(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    const gtune_gpu *g = gpu(Q);
    int v[4], i;
    (void)b;
    if (!g) return;
    if (g->vo_mv == GTN_NONE) {   /* (third Fable check L11) it runs at the card's own voltage offset */
        say(Q, "Stress test the plan... cannot run: this card has no voltage offset SRS can use (the plan's stress test runs at the card's own "
               "voltage offset).");
        return;
    }
    plan_values(Q, v);
    for (i = 0; i < Q_N; i++)
        if (v[i] != GTN_NONE && v[i] != Q->row[i].now) {
            char t[400];
            snprintf(t, sizeof t, "The card does not run the plan yet: press Apply... first (with its warnings). Stress test the plan then loads the card "
                     "as it is, with all of its values, for %d s of GPU Burnin.", spinv(Q->d_stress));
            gtk_label_set_text(GTK_LABEL(Q->plan_note), t);
            gtk_widget_set_visible(Q->plan_note, TRUE);
            say(Q, "%s", t);
            return;
        }
    gtk_widget_set_visible(Q->plan_note, FALSE);
    start_run(Q, Q_VO, 2);
}

static void prof_of(qgui *Q, const int v[4], bpf_profile *p)
{
    const gtune_gpu *g = gpu(Q);
    int i;
    memset(p, 0, sizeof *p);
    for (i = 0; i < BPV_N; i++) { p->v[i] = v[i] == GTN_NONE ? BPF_NONE : v[i]; p->with[i] = BPF_NONE; }
    snprintf(p->pci, sizeof p->pci, "%s", g->pci);
    p->vid = g->vendor_id; p->did = g->device_id; p->svid = g->sub_vendor; p->sdid = g->sub_device;
    snprintf(p->card_name, sizeof p->card_name, "%s", g->name);
    snprintf(p->source, sizeof p->source, "typed");
    snprintf(p->checked_by, sizeof p->checked_by, "not checked (Quick tune's plan)");
}
static void offer(qgui *Q, const char *what, const bpf_profile *p)
{
    char msg[2000];
    gtune_profiles_offer(Q->profiles, what, p, msg, sizeof msg);
    say(Q, "%s", msg);
}
static void on_save(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    int v[4];
    bpf_profile p;
    (void)b;
    if (!gpu(Q)) return;
    if (!plan_values(Q, v)) { say(Q, "Save as profile: no row is ticked."); return; }
    prof_of(Q, v, &p);
    offer(Q, "save", &p);
}
static void on_export(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    int v[4];
    bpf_profile p;
    (void)b;
    if (!gpu(Q)) return;
    if (!plan_values(Q, v)) { say(Q, "Export to LACT: no row is ticked."); return; }
    prof_of(Q, v, &p);
    offer(Q, "lact", &p);
}
static void on_load(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    int i;
    (void)b;
    refresh(Q);
    Q->setting++;
    for (i = 0; i < Q_N; i++) {
        qrow *r = &Q->row[i];
        r->filled = 0;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(r->tick), FALSE);
        if (r->ok) gtk_spin_button_set_value(GTK_SPIN_BUTTON(r->spin), r->now < r->lo ? r->lo : r->now > r->hi ? r->hi : r->now);
    }
    Q->setting--;
    rows_check(Q);
    say(Q, "Loaded the card's values now into the plan (nothing ticked).");
}
static void on_goback(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    char why[600];
    const char *w = b == GTK_BUTTON(Q->b_start) ? "start" : "factory";
    if (gtune_tool_press(Q->tool, w, why, sizeof why)) say(Q, "%s cannot be used now: %s.", gtk_button_get_label(b), why);
}
static void on_limits(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    char why[600];
    (void)b;
    if (gtune_tool_press(Q->tool, "limits", why, sizeof why)) say(Q, "Limits and LACT... cannot open now: %s.", why);
}

/* ------------------------------------------------------------------ the result: Use in plan, Apply now, profile, LACT */
/* 0 = the value is in the plan (ticked); -1 = refused (said) */
static int use_value(qgui *Q, int ri, int value)
{
    qrow *r = &Q->row[ri];
    char a[32];
    if (!r->ok || value < r->lo || value > r->hi) { say(Q, "%s is outside what the plan allows for this row now.", fv(a, sizeof a, value, r->unit, r->sign)); return -1; }
    Q->setting++;
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(r->spin), value);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(r->tick), TRUE);
    Q->setting--;
    rows_check(Q);
    say(Q, "%s is in the plan (row \"%s\", ticked). Nothing was sent.", fv(a, sizeof a, value, r->unit, r->sign), r->title);
    return 0;
}
static void on_use(GtkButton *b, gpointer d) { qgui *Q = d; (void)b; (void)use_value(Q, Q->res_ri, Q->res_value); }
static void on_applynow(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    int v[4] = { GTN_NONE, GTN_NONE, GTN_NONE, GTN_NONE };
    (void)b;
    v[Q->res_ri] = Q->res_value;
    apply_values(Q, v, "The result");
}
static void on_saveprof(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    bpf_profile p;
    char path[700], dir[400], why[300], *t;
    int v[4] = { GTN_NONE, GTN_NONE, GTN_NONE, GTN_NONE };
    (void)b;
    snprintf(path, sizeof path, "%s/%s.json", gtr_results_dir(dir, sizeof dir), Q->res_run);
    if ((Q->kind == 0 || Q->ax == BS_AX_VRAM) && (t = bpf_slurp(path, BPF_MAX_FILE, NULL))) {   /* the search's own result record: checked when its final check passed */
        int ok = !bpf_from_result(t, NULL, &p, why, sizeof why);
        free(t);
        if (ok) { offer(Q, "save", &p); return; }
    }
    v[Q->res_ri] = Q->res_value;
    prof_of(Q, v, &p);
    offer(Q, "save", &p);
}
static void on_lactsave(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    (void)b;
    if (use_value(Q, Q->res_ri, Q->res_value)) {   /* (third Fable check L8) never on with what was ticked before */
        say(Q, "Save into LACT: nothing was sent (the value could not be put into the plan).");
        return;
    }
    on_lact_apply(NULL, Q);
}

/* the history: a finished search's suggestion can go into the plan */
static void on_hist_row(GtkTreeView *tv, GtkTreePath *path, GtkTreeViewColumn *col, gpointer d)
{
    qgui *Q = d;
    GtkTreeIter it;
    char *run = NULL, rp[700], dir[400], *t;
    bs_record rec;
    int ax, i;
    (void)col;
    if (!gtk_tree_model_get_iter(gtk_tree_view_get_model(tv), &it, path)) return;
    gtk_tree_model_get(gtk_tree_view_get_model(tv), &it, HQ_RUN, &run, -1);
    snprintf(rp, sizeof rp, "%s/%s.json", gtr_runs_dir(dir, sizeof dir), run ? run : "");
    g_free(run);
    t = bpf_slurp(rp, BPF_MAX_FILE, NULL);
    memset(&rec, 0, sizeof rec);
    if (t && bs_record_parse(t, &rec) && run_kind(rec.run) == 1 && bs_axis_find(rec.kind) != BS_AX_VRAM) {   /* a Test: its own value, if it passed */
        rec.have_suggestion = rec.have_good && rec.last_good == rec.start;
        rec.suggestion = rec.start;
        rec.checked = 0;
    } else if (run_kind(rec.run) == 2) rec.have_suggestion = 0;   /* (the plan's stress test suggests nothing) */
    if (!t || !rec.have_suggestion || (ax = bs_axis_find(rec.kind)) < 0) {
        free(t);
        say(Q, "This run has no suggestion to use.");
        return;
    }
    free(t);
    for (i = 0; i < Q_N && q_axis[i] != ax; i++) continue;
    {
        GtkWidget *dl, *box;
        char q[400], a[32];
        const bs_axis *A = &bs_axes[ax];
        dl = dlg_new(Q, "Use in plan", "_Use in plan", &box);
        if (run_kind(rec.run) == 1)
            snprintf(q, sizeof q, "Put %s - the value that passed its test - into the plan? Nothing is sent: Apply... does that, with every warning.",
                     fv(a, sizeof a, rec.suggestion, A->unit, A->sign));
        else snprintf(q, sizeof q, "Put %s - the suggestion of %s (%s) - into the plan? Nothing is sent: Apply... does that, with every warning.",
                      fv(a, sizeof a, rec.suggestion, A->unit, A->sign), A->title, rec.checked ? "checked" : "not checked");
        dpar(box, "", q, 0);
        if (dlg_run(Q, &dl) == GTK_RESPONSE_OK && i < Q_N) (void)use_value(Q, i, rec.suggestion);
        else say(Q, "Cancelled. The plan is as it was.");
        gtd_end(&dl);
    }
}

/* ------------------------------------------------------------------ the ticks */
typedef struct { GtkWidget *d, *ok, *entry; int to; } deep_t;
static void deep_typed(GtkEditable *e, gpointer p)
{
    deep_t *u = p;
    (void)e;
    gtk_widget_set_sensitive(u->ok, bs_typed_is(gtk_entry_get_text(GTK_ENTRY(u->entry)), u->to));
}
static void on_deep(GtkToggleButton *t, gpointer d)
{
    qgui *Q = d;
    const gtune_gpu *g = gpu(Q);
    if (Q->setting) return;
    if (!gtk_toggle_button_get_active(t)) { Q->deep_ok = 0; refresh(Q); return; }
    if (!g || g->svc_floor_mv == GTN_NONE || g->svc_floor_mv >= BS_DEEP_CONFIRM_MV) { Q->deep_ok = 0; refresh(Q); return; }
    {   /* the typed floor, as the search's own --confirm to= */
        GtkWidget *dl, *box, *row;
        deep_t u;
        char tx[700];
        dl = dlg_new(Q, "Values past the suggested floor", "_Allow them", &box);
        snprintf(tx, sizeof tx, "Your administrator moved SRS's undervolt floor to %+d mV, past the suggested %d mV. Values that deep make the screen "
                 "freeze, programs crash and the PC restart more often, and results can be silently wrong. Each search or Apply past %d mV still "
                 "asks again.", g->svc_floor_mv, BS_DEEP_CONFIRM_MV, BS_DEEP_CONFIRM_MV);
        dpar(box, "Past the suggested floor.", tx, 1);
        row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        snprintf(tx, sizeof tx, "Type %d to allow values down to it:", g->svc_floor_mv);
        gtk_box_pack_start(GTK_BOX(row), lbl(tx, 0), FALSE, FALSE, 0);
        u.d = dl;
        u.to = g->svc_floor_mv;
        u.ok = g_object_get_data(G_OBJECT(dl), "ok");
        u.entry = gtk_entry_new();
        gtk_entry_set_width_chars(GTK_ENTRY(u.entry), 8);
        aname(u.entry, "The floor, typed to confirm");
        gtk_box_pack_start(GTK_BOX(row), u.entry, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 6);
        g_object_set_data(G_OBJECT(dl), "entry", u.entry);
        g_signal_connect(u.entry, "changed", G_CALLBACK(deep_typed), &u);
        gtk_widget_set_sensitive(u.ok, FALSE);
        Q->deep_ok = dlg_run(Q, &dl) == GTK_RESPONSE_OK && dl && bs_typed_is(gtk_entry_get_text(GTK_ENTRY(u.entry)), u.to);
        gtd_end(&dl);
    }
    if (!Q->deep_ok) {
        Q->setting++;
        gtk_toggle_button_set_active(t, FALSE);
        Q->setting--;
        say(Q, "Not allowed: the value was not typed. The plan stays at or above %d mV.", BS_DEEP_CONFIRM_MV);
    } else say(Q, "Values down to %+d mV are allowed in the plan (each search or Apply past %d mV still asks).", g->svc_floor_mv, BS_DEEP_CONFIRM_MV);
    refresh(Q);
}
static void on_opt(GtkWidget *w, gpointer d) { qgui *Q = d; (void)w; if (!Q->setting) rows_check(Q); }

/* ------------------------------------------------------------------ Apply through LACT (lact_api.c) */
/* (third Fable check L7) every request to LACT runs in a worker thread while the window goes on (the tuning session's
   heartbeat, the tray, redrawing): the page waits in a nested main loop, insensitive, and its memory is held */
typedef struct {
    int op;                         /* 0 la_read, 1 la_set, 2 la_confirm, 3 only wait */
    const char *id, *cfg;
    la_card *c;
    int keep, timer, rc, wait_ms;
    char why[1200];
    GMainLoop *ml;
} la_job;
static gboolean la_job_end(gpointer p) { la_job *j = p; g_main_loop_quit(j->ml); return G_SOURCE_REMOVE; }
static gpointer la_job_run(gpointer p)
{
    la_job *j = p;
    j->why[0] = 0;
    if (j->op == 0) j->rc = la_read(j->id, j->c, j->why, sizeof j->why);
    else if (j->op == 1) j->rc = la_set(j->id, j->cfg, &j->timer, j->why, sizeof j->why);
    else j->rc = la_confirm(j->keep, j->why, sizeof j->why);
    g_idle_add(la_job_end, j);
    return NULL;
}
static void lact_job(qgui *Q, la_job *j)
{
    GThread *t = NULL;
    j->ml = g_main_loop_new(NULL, FALSE);
    Q->hold++;
    Q->lact_busy = 1;
    if (!Q->dead) gtk_widget_set_sensitive(Q->page, FALSE);
    if (j->op == 3) g_timeout_add(j->wait_ms, la_job_end, j);
    else t = g_thread_new("srs-lact", la_job_run, j);
    g_main_loop_run(j->ml);
    if (t) g_thread_join(t);
    g_main_loop_unref(j->ml);
    Q->lact_busy = 0;
    Q->hold--;
    if (!Q->dead) gtk_widget_set_sensitive(Q->page, TRUE);
}
static int q_la_read(qgui *Q, const char *id, la_card *c, char *why, size_t n)
{
    la_job j = { .op = 0, .id = id, .c = c };
    lact_job(Q, &j);
    snprintf(why, n, "%s", j.why);
    return j.rc;
}
static int q_la_set(qgui *Q, const char *id, const char *cfg, int *timer, char *why, size_t n)
{
    la_job j = { .op = 1, .id = id, .cfg = cfg };
    lact_job(Q, &j);
    *timer = j.timer;
    snprintf(why, n, "%s", j.why);
    return j.rc;
}
static int q_la_confirm(qgui *Q, int keep, char *why, size_t n)
{
    la_job j = { .op = 2, .keep = keep };
    lact_job(Q, &j);
    snprintf(why, n, "%s", j.why);
    return j.rc;
}
/* (third Fable check M1) wait until LACT's own timer has certainly ended: its seconds from base_us, plus a margin; the
   window goes on meanwhile. base_us: when SRS's change came back from LACT (fourth Fable check L1: LACT starts its timer
   only after its apply has ended, at the latest then), or from just before the send when LACT answered at once */
#define LA_MARGIN_MS 2000
static void q_wait_timer(qgui *Q, int timer_s, gint64 base_us)
{
    la_job j = { .op = 3 };
    gint64 left = (gint64)timer_s * 1000 + LA_MARGIN_MS - (g_get_monotonic_time() - base_us) / 1000;
    j.wait_ms = left < 500 ? 500 : left > 3600 * 1000 ? 3600 * 1000 : (int)left;
    say(Q, "SRS waits %d s for LACT's own timer to end, then reads LACT and the card back.", (j.wait_ms + 999) / 1000);
    lact_job(Q, &j);
}

typedef struct { GtkWidget *d, *lbl; int left; guint t; } keep_t;
static gboolean keep_tick(gpointer p)
{
    keep_t *k = p;
    char t[200];
    if (--k->left <= 0) { k->t = 0; if (k->d) gtk_dialog_response(GTK_DIALOG(k->d), GTK_RESPONSE_DELETE_EVENT); return G_SOURCE_REMOVE; }
    snprintf(t, sizeof t, "LACT puts the old values back in %d s unless you keep these.", k->left);
    gtk_label_set_text(GTK_LABEL(k->lbl), t);
    return G_SOURCE_CONTINUE;
}
static void tick_req(GtkToggleButton *t, gpointer ok)
{
    GtkWidget *box = gtk_widget_get_parent(GTK_WIDGET(t));
    GList *l, *c = gtk_container_get_children(GTK_CONTAINER(box));
    int all = 1;
    for (l = c; l; l = l->next) if (GTK_IS_CHECK_BUTTON(l->data) && !gtk_toggle_button_get_active(l->data)) all = 0;
    g_list_free(c);
    gtk_widget_set_sensitive(GTK_WIDGET(ok), all);
}
/* (third Fable check L5) Apply through LACT refuses with the same plain reasons as SRS's GPU service: another user's
   tuning session on the card, a pending automatic return ("returning": it would write old values over what LACT
   takes), the wait after a GPU reset, and a change of Try a setting still running. 1 = refused (said) */
static int lact_blocked(qgui *Q, const gtune_status *st, int idx)
{
    char w[700];
    if (gtune_session_block(st, idx, w, sizeof w)) { say(Q, "Apply through LACT: nothing can be changed now: %s. Nothing was changed.", w); return 1; }
    if (gtune_tool_busy(Q->tool)) {
        say(Q, "Apply through LACT: a change on Try a setting is still running: wait until it is done. Nothing was changed.");
        return 1;
    }
    return 0;
}
static void card_vals(const gtune_gpu *g, int cv[Q_N]) { cv[Q_VO] = g->vo_mv; cv[Q_SCLK] = g->sclk_off_mhz; cv[Q_MCLK] = g->mclk_max_mhz; cv[Q_POWER] = g->cap_w; }
static const char *lv_words(char *b, size_t n, int v, const char *unit, int sign) { return fv(b, n, v == LA_NONE ? GTN_NONE : v, unit, sign); }
static void on_lact_apply(GtkButton *b, gpointer d)
{
    qgui *Q = d;
    const gtune_gpu *g = gpu(Q);
    int v[4], lv[LA_N], nv[LA_N], i, timer, ntick = 0, rc, confirmed = 0, asked_keep = -1, waited = 0, lact_timer;
    int pw_card, pw_differs, pw_tick, pw_ok;
    gint64 sent_us, back_us;
    char id[96], why[1200], code[32], t[1600], a[32], c[32], e[32], f[32];
    la_card L, L2;
    bp_want w;
    bw_list bl;
    char *cfg = NULL;
    GtkWidget *dl, *box, *tb, *ok, *pwck = NULL;
    static const char *const words[Q_N] = { "Voltage offset", "Core clock offset", "Memory clock (highest)", "Power limit" };
    static const char *const lwords[Q_N] = { "voltage offset", "core clock offset", "memory clock (highest)", "power limit" };
    static const char *const units[Q_N] = { "mV", "MHz", "MHz", "W" };
    int cv[Q_N];
    (void)b;
    if (!g) { say(Q, "Apply through LACT: no graphics card that SRS can tune was found."); return; }
    if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) { say(Q, "Apply through LACT: accept the GPU tuning agreement first (Unlock GPU tuning...)."); return; }
    if (!Q->st->lact.running) { say(Q, "Apply through LACT: LACT is not running. Use Apply... (SRS's own path) instead."); return; }
    if (Q->following || gtr_running(NULL, NULL, 0)) { say(Q, "Apply through LACT: a search or test is running. Wait for it, or Stop it."); return; }
    if (lact_blocked(Q, Q->st, Q->idx)) return;
    if (Q->st->lact.config_read && Q->st->lact.apply_timer == 0) {   /* (third Fable check L1) LACT 0.10.1 reverts at once then */
        say(Q, "Apply through LACT: LACT's confirmation timer is off (apply_settings_timer: 0), so LACT would put the old values back at once; "
               "set it in LACT's settings. Nothing was changed.");
        return;
    }
    lact_timer = Q->st->lact.apply_timer;
    if (!plan_values(Q, v)) { say(Q, "Apply through LACT: no row is ticked. Tick \"change\" on the rows to apply."); return; }
    want_of(v, &w);
    /* (owner, "Keep LACT's own power") SRS never RAISES a power limit above factory: a ticked power row goes at most to the
       factory limit - also when that is lower than LACT's own value; unticked, LACT's own power limit stays as LACT has it */
    if (v[Q_POWER] != GTN_NONE && g->cap_default_w != GTN_NONE && v[Q_POWER] > g->cap_default_w) {
        char lw[80] = "power limit";
        if (g->lact_have && g->lact_cap_w != GTN_NONE) snprintf(lw, sizeof lw, "%d W", g->lact_cap_w);
        say(Q, "Apply through LACT: SRS only sets a power limit up to the factory %d W (the power row says %d W); leave the power row unticked "
               "to keep LACT's own %s. Nothing was changed.", g->cap_default_w, v[Q_POWER], lw);
        return;
    }
    /* SRS's own limits first, as for Save for LACT: the card's ranges, the floor and ceiling, no raised voltage, no power
       above factory, no clock offset above the suggested cap */
    if (gtune_export_check(Q->st, Q->idx, &w, code, sizeof code, why, sizeof why)) {
        say(Q, "Apply through LACT: SRS does not hand these values to LACT (%s): %s. Nothing was changed.", code, why);
        return;
    }
    la_card_id(g->vendor_id, g->device_id, g->sub_vendor, g->sub_device, g->pci, id, sizeof id);
    if (q_la_read(Q, id, &L, why, sizeof why)) { la_free(&L); if (!Q->dead) say(Q, "Apply through LACT: %s. Nothing was changed.", why); return; }
    if (Q->dead) { la_free(&L); return; }
    if (L.auto_switch) {
        say(Q, "Apply through LACT: LACT switches its profiles by itself (automatic switching is on), so SRS cannot tell which profile would keep "
               "the values. Turn it off in LACT first. Nothing was changed.");
        la_free(&L);
        return;
    }
    for (i = 0; i < LA_N; i++) { lv[i] = v[i] == GTN_NONE ? LA_NONE : v[i]; nv[i] = v[i] == GTN_NONE ? L.v[i] : v[i]; }
    card_vals(g, cv);
    {   /* (third Fable check M2, the owner's default) set_gpu_config makes LACT apply its WHOLE block again (handler.rs:
           the new config, all of it), so ALL FOUR values LACT would apply - the ticked rows' new ones and LACT's own for
           the others - must be inside SRS's limits (the floor and ceiling, ...), or nothing is sent. The owner's decision
           ("Keep LACT's own power"): LACT's own power limit, when the power row is not ticked, is LACT's setting re-applied,
           not SRS raising it, so it is kept as it is (also above factory) and not checked; the voltage offset, core clock
           offset and memory clock (the crash-risk values) are checked, LACT's own ones too */
        int all[4], k, bad = -1;
        bp_want mw;
        for (k = 0; k < Q_N; k++) all[k] = nv[k] == LA_NONE || (k == Q_POWER && v[k] == GTN_NONE) ? GTN_NONE : nv[k];
        want_of(all, &mw);
        if (gtune_export_check(Q->st, Q->idx, &mw, code, sizeof code, why, sizeof why)) {
            for (k = 0; k < Q_N && bad < 0; k++) {   /* which of LACT's own values (the ticked ones passed above) */
                int one[4];
                bp_want ow;
                char c2[32], w2[1200];
                if (v[k] != GTN_NONE || L.v[k] == LA_NONE || k == Q_POWER) continue;
                memcpy(one, v, sizeof one);
                one[k] = L.v[k];
                want_of(one, &ow);
                if (gtune_export_check(Q->st, Q->idx, &ow, c2, sizeof c2, w2, sizeof w2)) { bad = k; snprintf(code, sizeof code, "%s", c2); snprintf(why, sizeof why, "%s", w2); }
            }
            if (bad >= 0)
                say(Q, "Apply through LACT: LACT would apply its own %s again (%s, a row you did not tick), and SRS does not hand that to LACT "
                       "(%s): %s. Nothing was sent. Tick that row with a value inside SRS's limits, or change it in LACT first.", lwords[bad],
                    fv(a, sizeof a, L.v[bad], units[bad], bad < 2), code, why);
            else say(Q, "Apply through LACT: the four values LACT would apply together are outside SRS's limits (%s): %s. Nothing was sent.", code, why);
            la_free(&L);
            return;
        }
    }
    if (la_config_with(L.config, lv, &cfg)) { say(Q, "Apply through LACT: LACT's settings for this card are not in a form SRS can change. Nothing was changed."); la_free(&L); return; }
    dl = dlg_new(Q, "Apply through LACT", "_Apply through LACT", &box);
    snprintf(t, sizeof t, "LACT %s keeps these values in %s for %s. LACT owns them afterwards: no conflict with LACT, no \"Test anyway\". "
             "SRS changes only the ticked fields in LACT's settings; the fan and every other setting of LACT stay as they are. LACT then "
             "applies all four values below to the card again, also the ones you did not tick. LACT's own voltage offset, core clock offset "
             "and memory clock must be inside SRS's limits too; LACT's own power limit stays as LACT has it (SRS sets one only up to "
             "factory, when you tick the power row).", L.version,
             L.profile[0] ? (snprintf(why, sizeof why, "its profile \"%s\" (the one in force)", L.profile), why) : "its main settings (no profile chosen)",
             L.name[0] ? L.name : g->name);
    dpar(box, "", t, 0);
    /* (fourth Fable check M1) the power row unticked, LACT's own power limit is not the card's now: LACT sets the CARD to
       it. Said plainly on the power line; when that raises the card above factory, one more tick (never pre-ticked, one
       dialog only); LACT's revert puts LACT's old block back, which has the same power limit, so the card's earlier
       power does not come back by it (said after the read-back) */
    pw_card = cv[Q_POWER];
    pw_differs = v[Q_POWER] == GTN_NONE && L.v[Q_POWER] != LA_NONE && pw_card != GTN_NONE && pw_card != L.v[Q_POWER];
    pw_tick = pw_differs && L.v[Q_POWER] > pw_card && (g->cap_default_w == GTN_NONE || L.v[Q_POWER] > g->cap_default_w);
    for (i = 0; i < Q_N; i++) {   /* (M2) all four, current -> new; a mark where the card differs now */
        char mark[80] = "";
        if (nv[i] != LA_NONE && cv[i] != GTN_NONE && cv[i] != nv[i]) snprintf(mark, sizeof mark, " (the card has %s now)", fv(e, sizeof e, cv[i], units[i], i < 2));
        if (v[i] != GTN_NONE)
            snprintf(t, sizeof t, "%s: %s -> %s%s", words[i], lv_words(a, sizeof a, L.v[i], units[i], i < 2), fv(c, sizeof c, v[i], units[i], i < 2), mark);
        else if (i == Q_POWER && pw_differs) {
            char fw[60];
            if (g->cap_default_w != GTN_NONE) snprintf(fw, sizeof fw, "factory %d W", g->cap_default_w);
            else snprintf(fw, sizeof fw, "the card does not report its factory limit");
            snprintf(t, sizeof t, "%s: LACT will set the power limit to %d W (the card has %d W now; %s). This is LACT's own setting, not SRS's.",
                     words[i], L.v[i], pw_card, fw);
        } else if (i == Q_POWER && L.v[i] != LA_NONE && g->cap_default_w != GTN_NONE && L.v[i] > g->cap_default_w)
            snprintf(t, sizeof t, "%s: %s (unchanged: LACT's own setting, above the factory %d W; SRS does not change it)%s", words[i],
                     lv_words(a, sizeof a, L.v[i], units[i], 0), g->cap_default_w, mark);
        else if (L.v[i] != LA_NONE)
            snprintf(t, sizeof t, "%s: %s -> %s (unchanged, LACT re-applies it)%s", words[i], lv_words(a, sizeof a, L.v[i], units[i], i < 2),
                     lv_words(c, sizeof c, L.v[i], units[i], i < 2), mark);
        else snprintf(t, sizeof t, "%s: not in LACT's settings (LACT leaves the card's value, %s now)", words[i], fv(c, sizeof c, cv[i], units[i], i < 2));
        dpar(box, "", t, mark[0] != 0);
    }
    {   /* the same warnings as Apply... for what changes on the card: the ticked rows, and LACT's own values where the card
           differs from them now */
        int k, ch[4];
        for (k = 0; k < Q_N; k++) ch[k] = v[k] != GTN_NONE ? v[k] : k != Q_POWER && L.v[k] != LA_NONE && cv[k] != GTN_NONE && cv[k] != L.v[k] ? L.v[k] : GTN_NONE;
        /* (LACT's own power limit, unticked: LACT's setting, not SRS's change - not SRS's power warning; when it raises the
           card above factory, its own tick below: fourth Fable check M1) */
        want_of(ch, &w);
    }
    bw_drop_equal_power(g, &w);
    tb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);   /* every tick of this dialog: OK only when all are ticked (tick_req) */
    ok = g_object_get_data(G_OBJECT(dl), "ok");
    if (bw_build(g, &w, 0, &bl)) {   /* the same warnings as Apply..., each with its own tick */
        for (i = 0; i < bl.n; i++) {
            const bw_item *it = &bl.it[i];
            char *body = g_strdup(it->body);
            dpar(box, it->title, it->sub, it->danger);
            dpar(box, "", body, 0);
            g_free(body);
            if (it->foot[0]) dpar(box, "", it->foot, 1);
            if (it->tick[0]) {
                GtkWidget *ck = gtk_check_button_new_with_label(it->tick);
                aname(ck, it->tick);
                gtk_box_pack_start(GTK_BOX(tb), ck, FALSE, FALSE, 0);
                g_signal_connect(ck, "toggled", G_CALLBACK(tick_req), ok);
                ntick++;
            }
        }
    }
    if (pw_tick) {   /* (fourth Fable check M1) LACT raises the card above factory: its own tick */
        char fw[80] = "", sub[240];
        if (g->cap_default_w != GTN_NONE)
            snprintf(fw, sizeof fw, ", %d W above the factory %d W", L.v[Q_POWER] - g->cap_default_w, g->cap_default_w);
        snprintf(sub, sizeof sub, "(the card has %d W now; LACT's own setting is %d W%s)", pw_card, L.v[Q_POWER], fw);
        dpar(box, "LACT raises the card's power limit above factory", sub, 1);
        snprintf(t, sizeof t, "LACT applies its whole settings block again, so it also sets the card's power limit from %d W to its own %d W. SRS does "
                 "not set this value, but this click makes LACT do it now. The card will be allowed to draw more power and will run hotter: "
                 "this can overheat or damage the graphics card, its power cables and connectors, and the power supply.\n\n"
                 "\"Put the old ones back\" asks LACT to put its old values back, and they have %d W too: the card does not go back to "
                 "%d W by it. To keep %d W, cancel here and tick the power row (at most the factory limit), or change the power limit in LACT first.",
                 pw_card, L.v[Q_POWER], L.v[Q_POWER], pw_card, pw_card);
        dpar(box, "", t, 0);
        pwck = gtk_check_button_new_with_label("I know LACT raises the power limit above factory");
        aname(pwck, "I know LACT raises the power limit above factory");
        gtk_box_pack_start(GTK_BOX(tb), pwck, FALSE, FALSE, 0);
        g_signal_connect(pwck, "toggled", G_CALLBACK(tick_req), ok);
        ntick++;
    }
    gtk_box_pack_start(GTK_BOX(box), tb, FALSE, FALSE, 4);
    if (ntick) gtk_widget_set_sensitive(ok, FALSE);
    dpar(box, "", "LACT applies them at once and puts its old values back by itself after a few seconds unless you keep them: SRS then asks "
                  "\"Keep these settings?\" and keeps them only when you click Keep.", 0);
    rc = dlg_run(Q, &dl);
    pw_ok = !pw_tick || (dl && pwck && ticked(pwck));   /* (read while the dialog is there; never taken from an earlier dialog) */
    if (rc != GTK_RESPONSE_OK) { gtd_end(&dl); say(Q, "Apply through LACT: cancelled. Nothing was changed."); la_free(&L); free(cfg); return; }
    gtd_end(&dl);
    if (!pw_ok) {
        say(Q, "Apply through LACT: the box \"I know LACT raises the power limit above factory\" was not ticked. Nothing was changed.");
        la_free(&L);
        free(cfg);
        return;
    }
    {   /* LACT once more, now: what is sent is exactly what was shown (another profile chosen, or LACT's settings changed while
           the dialog was open, would otherwise get the old profile's whole block, fan included) */
        la_card N;
        rc = q_la_read(Q, id, &N, why, sizeof why);
        if (Q->dead) { la_free(&N); la_free(&L); free(cfg); return; }
        if (rc) { la_free(&N); say(Q, "Apply through LACT: %s. Nothing was changed.", why); la_free(&L); free(cfg); return; }
        rc = strcmp(N.profile, L.profile) || strcmp(N.config, L.config) || N.auto_switch;
        la_free(&N);
        if (rc) {
            say(Q, "Apply through LACT: LACT's profile or settings changed while the dialog was open. Nothing was changed: press Apply through "
                   "LACT... again to see the values now.");
            la_free(&L);
            free(cfg);
            return;
        }
    }
    {   /* (L5) once more right before the change, from a fresh read: the page's own status is held while its dialogs run */
        gtune_status *fs = g_new0(gtune_status, 1);
        int fi, blocked;
        gtune_read(fs, 0);
        fi = gtune_find_pci(fs, Q->pci);
        if (fi < 0) {   /* (fourth Fable check L4) the card is not in the fresh reading (asleep, removed): nothing goes */
            g_free(fs);
            say(Q, "Apply through LACT: SRS does not find the card in its reading now (asleep or removed?). Nothing was changed.");
            la_free(&L);
            free(cfg);
            return;
        }
        blocked = lact_blocked(Q, fs, fi);
        /* (fourth Fable check M1) the dialog's power line and its tick were for the card's power limit then */
        if (!blocked && v[Q_POWER] == GTN_NONE && L.v[Q_POWER] != LA_NONE && fs->gpu[fi].cap_w != pw_card) {
            say(Q, "Apply through LACT: the card's power limit changed while the dialog was open (%s now, %s in the dialog). Nothing was changed: "
                   "press Apply through LACT... again to see the values now.", fv(a, sizeof a, fs->gpu[fi].cap_w, "W", 0), fv(c, sizeof c, pw_card, "W", 0));
            blocked = 1;
        }
        g_free(fs);
        if (blocked) { la_free(&L); free(cfg); return; }
    }
    if (gtune_tool_end_session(Q->tool)) say(Q, "Try a setting's tuning session ended (the card keeps its values) so that LACT alone sets the card.");
    sent_us = g_get_monotonic_time();
    rc = q_la_set(Q, L.id, cfg, &timer, why, sizeof why);
    back_us = g_get_monotonic_time();   /* (fourth Fable check L1) LACT's timer starts when its apply ends: at the latest now */
    free(cfg);
    if (rc == -1) {   /* LACT refused: nothing of SRS's waits in LACT, nothing more is sent (L2) */
        if (!Q->dead) say(Q, "Apply through LACT: %s. Nothing was changed.", why);
        la_free(&L);
        return;
    }
    if (timer < 0) timer = lact_timer >= 0 ? lact_timer : 5;   /* (not said: LACT's settings file, else LACT's own default, 5 s) */
    if (rc == -2 || rc == -3) {   /* not known whether LACT took it: its own timer puts it back; the read-back tells */
        if (!Q->dead) say(Q, "Apply through LACT: %s. %s", why, rc == -3 ? "SRS asked LACT to put its old values back." :
                          "SRS sends nothing more: if LACT took the change, its own timer puts the old values back.");
        /* (no answer: LACT's timer may have started only when its apply ended, after SRS gave up - counted from now) */
        if (!Q->dead) { q_wait_timer(Q, timer, rc == -2 ? back_us : sent_us); waited = 1; }
    } else if (timer == 0) {   /* (L1) LACT 0.10.1 has no "kept at once": a 0 s timer puts the old values back at once */
        if (!Q->dead) say(Q, "LACT's confirmation timer is off (apply_settings_timer: 0), so LACT put the old values back at once: nothing was "
                             "kept. Set the timer (5 s or more) in LACT's settings.");
        if (!Q->dead) { q_wait_timer(Q, 0, sent_us); waited = 1; }
    } else if (!Q->dead) {   /* Keep these settings? - confirmed ONLY by the click, and kept only when LACT says so */
        keep_t k;
        GtkWidget *kb;
        int r;
        dl = dlg_new(Q, "Keep these settings?", "_Keep these settings", &box);
        dpar(box, "", "LACT applied the new values. Check the card (the screen, a game) and keep them only if all is well.", 0);
        k.d = dl;
        k.left = timer > 1 ? timer - 1 : 1;   /* (a second before LACT's own timer, so the click never comes too late) */
        snprintf(t, sizeof t, "LACT puts the old values back in %d s unless you keep these.", k.left);
        k.lbl = lbl(t, 1);
        cls(k.lbl, "burner-orange", 1);
        gtk_box_pack_start(GTK_BOX(box), k.lbl, FALSE, FALSE, 4);
        kb = g_object_get_data(G_OBJECT(dl), "cancel");
        gtk_button_set_label(GTK_BUTTON(kb), "_Put the old ones back");
        g_object_add_weak_pointer(G_OBJECT(dl), (gpointer *)&k.d);
        k.t = g_timeout_add(1000, keep_tick, &k);
        r = dlg_run(Q, &dl);
        if (k.t) { g_source_remove(k.t); k.t = 0; }
        if (k.d) g_object_remove_weak_pointer(G_OBJECT(k.d), (gpointer *)&k.d);
        gtd_end(&dl);
        asked_keep = r == GTK_RESPONSE_OK;
        rc = q_la_confirm(Q, asked_keep, why, sizeof why);   /* (also when the window went meanwhile: then revert) */
        if (Q->dead) { la_free(&L); return; }
        if (asked_keep) {
            if (rc == 0) confirmed = 1;
            else if (rc == 1) say(Q, "LACT did NOT keep them: its own timer had already put the old values back (LACT: %s).", why);
            else { say(Q, "LACT did NOT confirm (%s): its timer puts the old values back.", why); q_wait_timer(Q, timer, back_us); waited = 1; }
        } else {
            say(Q, "%s SRS asked LACT to put the old values back.", r == GTK_RESPONSE_DELETE_EVENT ? "Not kept in time." : "Not kept.");
            if (rc == 1) say(Q, "LACT's own timer had already put them back (LACT: %s).", why);
            else if (rc < 0) { say(Q, "LACT did not take the request (%s): its own timer puts them back.", why); q_wait_timer(Q, timer, back_us); waited = 1; }
        }
    }
    if (Q->dead) { la_free(&L); return; }
    (void)waited;
    /* read back: LACT and the card - the outcome follows what they show, not what was sent or clicked */
    rc = q_la_read(Q, id, &L2, why, sizeof why);
    if (Q->dead) { la_free(&L2); la_free(&L); return; }
    {
        int same_new = 1, same_old = 1, now_new = 0;
        if (!rc) {
            for (i = 0; i < LA_N; i++) {
                if (L2.v[i] != nv[i]) same_new = 0;
                if (L2.v[i] != L.v[i]) same_old = 0;
            }
            say(Q, "LACT now: voltage offset %s, core clock offset %s, memory clock %s, power limit %s.", lv_words(a, sizeof a, L2.v[LA_VO], "mV", 1),
                lv_words(c, sizeof c, L2.v[LA_SCLK], "MHz", 1), lv_words(e, sizeof e, L2.v[LA_MCLK], "MHz", 0), lv_words(f, sizeof f, L2.v[LA_POWER], "W", 0));
            if (confirmed && same_new) { now_new = 1; say(Q, "Kept: LACT keeps the new values%s%s%s.", L.profile[0] ? " in its profile \"" : " in its main settings", L.profile, L.profile[0] ? "\"" : ""); }
            else if (confirmed) say(Q, "LACT confirmed, but it does NOT show the new values: check LACT and the card.");
            else if (same_old) say(Q, "Not kept: LACT put the old values back.");
            else if (same_new) { now_new = 1; say(Q, "LACT still shows the new values although SRS did not keep them: check LACT (it may have kept them after all)."); }
            else say(Q, "LACT shows neither its old values nor the new ones: check LACT and the card.");
        } else say(Q, "SRS could not read LACT back (%s): check LACT and the card.", why);
        la_free(&L2);
        refresh(Q);
        if ((g = gpu(Q))) {
            int diff = 0;
            card_vals(g, cv);
            for (i = 0; i < Q_N; i++) {
                int want = now_new ? nv[i] : L.v[i];
                if (want != LA_NONE && cv[i] != GTN_NONE && cv[i] != want) diff = 1;
            }
            say(Q, "The card now: voltage offset %s, core clock offset %s, memory clock %s, power limit %s.%s", fv(a, sizeof a, g->vo_mv, "mV", 1),
                fv(c, sizeof c, g->sclk_off_mhz, "MHz", 1), fv(e, sizeof e, g->mclk_max_mhz, "MHz", 0), fv(f, sizeof f, g->cap_w, "W", 0),
                diff ? (now_new ? " The card does NOT show the new values yet: check LACT." : " The card does NOT show LACT's old values: check LACT.") : "");
            /* (fourth Fable check M1) LACT set the card's power limit to its own: LACT's old values have it too, so it stays */
            if (pw_differs && g->cap_w != GTN_NONE && g->cap_w != pw_card) {
                if (now_new) say(Q, "The card's power limit went from %d W to %d W: LACT's own setting.", pw_card, g->cap_w);
                else say(Q, "The card's power limit is now %d W, not the %d W it had before: LACT's old values have the same power limit as its new ones, "
                            "so putting them back does not bring %d W back. To set it back: tick the power row and Apply (at most the factory limit), "
                            "or Go back to factory settings.", g->cap_w, pw_card, pw_card);
            }
        }
    }
    la_free(&L);
    (void)asked_keep;
}

/* ------------------------------------------------------------------ refresh */
/* 3.1: the temperature limit row: 70 .. the card's highest (gtr_limit_max), set to the remembered value without asking */
static void limit_row(qgui *Q, const gtune_gpu *g)
{
    int crit = -1, mx = 100, v = gtune_search_limit_get();
    char t[160];
    if (!Q->d_limit) return;
    if (g) mx = gtr_limit_max(g, &crit, NULL);
    if (v > mx) v = mx;
    Q->limit_asking++;
    gtk_spin_button_set_range(GTK_SPIN_BUTTON(Q->d_limit), 70, mx);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(Q->d_limit), v);
    Q->limit_asking--;
    snprintf(t, sizeof t, "\u00b0C, 70 to %d (Test..., Find best...)", mx);
    gtk_label_set_text(GTK_LABEL(Q->d_limit_unit), t);
}
static gboolean limit_idle(gpointer d)
{
    qgui *Q = d;
    int v;
    if (Q->dead) return G_SOURCE_REMOVE;
    v = spinv(Q->d_limit);
    if (v != gtune_search_limit_get() && (v <= 100 || gtune_search_limit_confirm(Q->search[0], v)) && !Q->dead) {
        if (gtune_search_limit_set(v)) say(Q, "The temperature limit could not be saved (SRSDEF.ini).");
    }
    if (!Q->dead) { Q->limit_asking = 0; limit_row(Q, gpu(Q)); }
    return G_SOURCE_REMOVE;
}
static void on_limit(GtkSpinButton *s, gpointer d)
{
    qgui *Q = d;
    (void)s;
    if (Q->limit_asking || Q->setting) return;
    Q->limit_asking = 1;
    g_idle_add(limit_idle, Q);
}

static void refresh(qgui *Q)
{
    gtune_status *st;
    const gtune_gpu *g;
    int i, deep_show, lact_show;
    char t[700];
    if (Q->dead || Q->hold) return;
    st = g_new0(gtune_status, 1);
    gtune_read(st, 0);
    g_free(Q->st);
    Q->st = st;
    Q->idx = Q->pci[0] ? gtune_find_pci(st, Q->pci) : -1;
    if (Q->idx < 0) Q->idx = gtune_pick(st);
    g = gpu(Q);
    if (g) snprintf(Q->pci, sizeof Q->pci, "%s", g->pci);
    Q->live_read = 1;   /* (read just now: "now" is true, also while a run goes on) */
    card_now(Q);
    limit_row(Q, g);
    gtk_widget_set_visible(Q->l_amd, g && gtune_is_nvidia(g));
    for (i = 0; i < Q_N; i++) row_range(Q, &Q->row[i]);
    /* the deep tick: only when the administrator moved the floor past -110 mV */
    deep_show = g && g->svc_floor_mv != GTN_NONE && g->svc_floor_mv < BS_DEEP_CONFIRM_MV;
    if (deep_show) snprintf(t, sizeof t, "Allow values past the suggested floor (your floor: %+d mV)", g->svc_floor_mv);
    else snprintf(t, sizeof t, "Allow values past the suggested floor (your floor: %+d mV - nothing past it)", g && g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : BP_DEFAULT_FLOOR_MV);
    gtk_button_set_label(GTK_BUTTON(Q->deep), t);
    gtk_widget_set_sensitive(Q->deep, deep_show);
    if (!deep_show && ticked(Q->deep)) { Q->setting++; gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Q->deep), FALSE); Q->setting--; Q->deep_ok = 0; }
    gtk_label_set_text(GTK_LABEL(Q->deep_note), deep_show ? "Below the suggested -110 mV you type the floor once here; each search and Apply asks again." :
                       "Your floor is the suggested one: the administrator can move it (Limits and LACT...).");
    /* the LACT tick: only while LACT runs AND the administrator allows "Test anyway" */
    lact_show = g && lact_test(Q) && g->svc_allow_lact;
    gtk_widget_set_visible(Q->lact_box, lact_show);
    if (!lact_show && ticked(Q->lact)) { Q->setting++; gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Q->lact), FALSE); Q->setting--; }
    gtk_widget_set_visible(Q->b_lact, st->lact.running);
    rows_check(Q);
    if (!Q->following) {   /* a search or test started elsewhere (a search page, the command line): its progress here too */
        char run[64];
        int pid, ax;
        if (gtr_running(&pid, run, sizeof run) && run[0] && (ax = gtr_running_axis()) >= 0 && strcmp(run, Q->res_run)) {
            int ri;
            for (ri = 0; ri < Q_N && q_axis[ri] != ax; ri++) continue;
            follow(Q, ax, ri < Q_N ? ri : 0, run_kind(run), run);
        }
    }
}
static gboolean refresh_tick(gpointer d)
{
    qgui *Q = d;
    if (Q->dead) { Q->tick_t = 0; return G_SOURCE_REMOVE; }
    if (gtk_widget_get_mapped(Q->page) && !Q->hold && !g_qclick) refresh(Q);
    return G_SOURCE_CONTINUE;
}
static void on_map(GtkWidget *w, gpointer d) { (void)w; refresh(d); }

/* ------------------------------------------------------------------ tests: the script */
static void tdump_w(GtkWidget *w, gpointer d)
{
    if (!gtk_widget_get_visible(w)) return;
    if (GTK_IS_LABEL(w)) { const char *t = gtk_label_get_text(GTK_LABEL(w)); if (t && *t) fprintf(g_qlog, "  text: %s\n", t); }
    else if (GTK_IS_CHECK_BUTTON(w)) fprintf(g_qlog, "  tick: %s [%s]%s\n", gtk_button_get_label(GTK_BUTTON(w)) ? gtk_button_get_label(GTK_BUTTON(w)) : "",
                                             ticked(w) ? "x" : " ", gtk_widget_is_sensitive(w) ? "" : " (greyed)");
    else if (GTK_IS_BUTTON(w)) fprintf(g_qlog, "  button: %s%s%s\n", gtk_button_get_label(GTK_BUTTON(w)) ? gtk_button_get_label(GTK_BUTTON(w)) : "",
                                       gtk_widget_has_default(w) ? " (default)" : "", gtk_widget_is_sensitive(w) ? "" : " (greyed)");
    else if (GTK_IS_ENTRY(w)) fprintf(g_qlog, "  entry: '%s'\n", gtk_entry_get_text(GTK_ENTRY(w)));
    else if (GTK_IS_TEXT_VIEW(w)) {   /* (Preview's text) */
        GtkTextIter a, e;
        char *t;
        gtk_text_buffer_get_bounds(gtk_text_view_get_buffer(GTK_TEXT_VIEW(w)), &a, &e);
        t = gtk_text_buffer_get_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(w)), &a, &e, FALSE);
        fprintf(g_qlog, "  textview: %s\n", t);
        g_free(t);
    }
    if (GTK_IS_CHECK_BUTTON(w) || GTK_IS_BUTTON(w)) return;
    if (GTK_IS_CONTAINER(w)) gtk_container_foreach(GTK_CONTAINER(w), tdump_w, d);
}
static GtkWidget *any_dialog(void)
{
    return g_qdlg ? g_qdlg : gtune_tool_dialog() ? gtune_tool_dialog() : gtune_search_dialog() ? gtune_search_dialog() : gtune_profiles_dialog();
}
static void tdump(qgui *Q)
{
    int i, n = 0;
    GtkTreeIter it;
    gboolean more;
    fprintf(g_qlog, "card: %s\n", gtk_label_get_text(GTK_LABEL(Q->l_card)));
    {
        GtkWidget *now[] = { Q->l_vo, Q->l_sclk, Q->l_mclk, Q->l_power, Q->l_fan, Q->l_temp, Q->l_live, Q->l_svc, Q->l_lact, Q->l_cc, Q->l_confl, Q->l_lim };
        for (i = 0; i < (int)(sizeof now / sizeof now[0]); i++) fprintf(g_qlog, "now: %s\n", gtk_label_get_text(GTK_LABEL(now[i])));
    }
    for (i = 0; i < Q_N; i++) {
        qrow *r = &Q->row[i];
        double lo, hi;
        gtk_spin_button_get_range(GTK_SPIN_BUTTON(r->spin), &lo, &hi);
        fprintf(g_qlog, "row %s: %d (%.0f .. %.0f) change [%s]%s test %s, find %s; note: %s%s%s", q_key[i], spinv(r->spin), lo, hi,
                ticked(r->tick) ? "x" : " ", r->ok ? "" : " (greyed)", gtk_widget_is_sensitive(r->b_test) ? "on" : "greyed",
                gtk_widget_is_sensitive(r->b_find) ? "on" : "greyed", gtk_label_get_text(GTK_LABEL(r->note)),
                gtk_widget_get_visible(r->fix) ? " [fix: " : "", gtk_widget_get_visible(r->fix) ? fx_label(r->fx) : "");
        if (gtk_widget_get_visible(r->fix)) fprintf(g_qlog, "]\n"); else fprintf(g_qlog, "\n");
    }
    fprintf(g_qlog, "block: %s%s%s%s\n", gtk_widget_get_visible(Q->blk_note) ? gtk_label_get_text(GTK_LABEL(Q->blk_note)) : "(none)",
            gtk_widget_get_visible(Q->blk_fix) ? " [fix: " : "", gtk_widget_get_visible(Q->blk_fix) ? fx_label(Q->blk_fx) : "", gtk_widget_get_visible(Q->blk_fix) ? "]" : "");
    fprintf(g_qlog, "deep: %s [%s]%s\n", gtk_button_get_label(GTK_BUTTON(Q->deep)), ticked(Q->deep) ? "x" : " ", gtk_widget_is_sensitive(Q->deep) ? "" : " (greyed)");
    fprintf(g_qlog, "lact tick: %s\n", gtk_widget_get_visible(Q->lact_box) ? (ticked(Q->lact) ? "shown, ticked" : "shown, not ticked") : "hidden");
    fprintf(g_qlog, "saved: [%s]\n", ticked(Q->saved) ? "x" : " ");
    fprintf(g_qlog, "durations: stress %d s, step %d s, final %d min\n", spinv(Q->d_stress), spinv(Q->d_step), spinv(Q->d_final));
    {   /* 3.1 */
        double lo = 0, hi = 0;
        gtk_spin_button_get_range(GTK_SPIN_BUTTON(Q->d_limit), &lo, &hi);
        fprintf(g_qlog, "limit: box %d, remembered %d, range %.0f..%.0f\n", spinv(Q->d_limit), gtune_search_limit_get(), lo, hi);
    }
    fprintf(g_qlog, "apply through lact: %s\n", gtk_widget_get_visible(Q->b_lact) ? "shown" : "hidden");
    fprintf(g_qlog, "progress: %s%s\n", Q->following ? "running: " : "", gtk_label_get_text(GTK_LABEL(Q->prog)));
    fprintf(g_qlog, "result: %s%s\n", gtk_widget_get_visible(Q->resbox) ? gtk_label_get_text(GTK_LABEL(Q->res)) : "",
            gtk_widget_get_visible(Q->resbox) ? (gtk_widget_get_visible(Q->b_use) ? " [use: on]" : " [use: hidden]") : "");
    for (more = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(Q->hist), &it); more; more = gtk_tree_model_iter_next(GTK_TREE_MODEL(Q->hist), &it)) {
        char *se = NULL, *re = NULL;
        gtk_tree_model_get(GTK_TREE_MODEL(Q->hist), &it, HQ_SEARCH, &se, HQ_RESULT, &re, -1);
        fprintf(g_qlog, "history %d: %s | %s\n", n, se ? se : "", re ? re : "");
        g_free(se);
        g_free(re);
        n++;
    }
    fprintf(g_qlog, "history rows: %d\n", n);
    {
        GtkWidget *t = gtk_widget_get_toplevel(Q->page);
        int w = 0, h = 0, mn = 0, nat = 0;
        if (GTK_IS_WINDOW(t)) { gtk_widget_get_preferred_width(t, &mn, &nat); gtk_window_get_size(GTK_WINDOW(t), &w, &h); }
        fprintf(g_qlog, "window width: %d (smallest %d, natural %d)\n", w, mn, nat);
    }
}
static void shot(GtkWidget *w, const char *path)
{
    GdkWindow *gw = gtk_widget_get_window(w);
    GdkPixbuf *pb;
    if (!gw) { fprintf(g_qlog, "shot: no window\n"); return; }
    while (gtk_events_pending()) gtk_main_iteration();
    pb = gdk_pixbuf_get_from_window(gw, 0, 0, gdk_window_get_width(gw), gdk_window_get_height(gw));
    if (pb) { gdk_pixbuf_save(pb, path, "png", NULL, NULL); g_object_unref(pb); fprintf(g_qlog, "shot: %s\n", path); }
}
static gboolean idle_click(gpointer b) { g_qclick = 0; gtk_button_clicked(GTK_BUTTON(b)); return G_SOURCE_REMOVE; }
static gboolean idle_hist(gpointer d)
{
    qgui *Q = d;
    GtkTreePath *p = NULL;
    g_qclick = 0;
    gtk_tree_view_get_cursor(GTK_TREE_VIEW(Q->histv), &p, NULL);
    if (p) { gtk_tree_view_row_activated(GTK_TREE_VIEW(Q->histv), p, NULL); gtk_tree_path_free(p); }
    return G_SOURCE_REMOVE;
}
static gboolean idle_toggle(gpointer b) { g_qclick = 0; gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(b), !ticked(b)); return G_SOURCE_REMOVE; }
static GtkWidget *nth_check(GtkWidget *w, int *n)
{
    if (GTK_IS_CHECK_BUTTON(w) && gtk_widget_get_visible(w) && (*n)-- == 0) return w;
    if (GTK_IS_CONTAINER(w) && !GTK_IS_BUTTON(w)) {
        GList *l, *c = gtk_container_get_children(GTK_CONTAINER(w));
        GtkWidget *r = NULL;
        for (l = c; l && !r; l = l->next) r = nth_check(l->data, n);
        g_list_free(c);
        return r;
    }
    return NULL;
}
static GtkWidget *find_entry(GtkWidget *w)
{
    if (GTK_IS_ENTRY(w) && gtk_widget_get_visible(w) && !GTK_IS_SPIN_BUTTON(w)) return w;
    if (GTK_IS_CONTAINER(w)) {
        GList *l, *c = gtk_container_get_children(GTK_CONTAINER(w));
        GtkWidget *r = NULL;
        for (l = c; l && !r; l = l->next) r = find_entry(l->data);
        g_list_free(c);
        return r;
    }
    return NULL;
}
static int row_of(const char *k) { int i; for (i = 0; i < Q_N; i++) if (!strcmp(k, q_key[i])) return i; return -1; }

static gboolean script_tick(gpointer d)
{
    qgui *Q = d;
    char *l, cmd[32] = "", a1[200] = "", a2[200] = "";
    GtkWidget *dl = any_dialog();
    if (!g_qscript || Q->dead) return G_SOURCE_REMOVE;
    if (g_qclick || Q->lact_busy || !gtk_widget_get_mapped(Q->page)) return G_SOURCE_CONTINUE;
    if (g_qwait == 1 && Q->following) return G_SOURCE_CONTINUE;          /* wait-end */
    if (g_qwait == 2 && !dl) return G_SOURCE_CONTINUE;                   /* wait-dialog */
    if (g_qwait == 3 && dl) return G_SOURCE_CONTINUE;                    /* wait-no-dialog */
    if (g_qwait == 4 && !Q->following) return G_SOURCE_CONTINUE;         /* wait-run */
    g_qwait = 0;
    if (!(l = g_qscript[g_qline])) { fprintf(g_qlog, "script: end\n"); fflush(g_qlog); exit(0); }
    {   /* a screenshot waits about a second, so the window has its size and its first drawing */
        static int shot_wait;
        if (!strncmp(l, "shot", 4) && shot_wait++ < 4) return G_SOURCE_CONTINUE;
        shot_wait = 0;
    }
    g_qline++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%31s %199s %199[^\n]", cmd, a1, a2);
    fprintf(g_qlog, "> %s\n", l);
    if (!strcmp(cmd, "dump")) tdump(Q);
    else if (!strcmp(cmd, "refresh")) refresh(Q);
    else if (!strcmp(cmd, "set")) {
        int i = row_of(a1);
        GtkWidget *w = i >= 0 ? Q->row[i].spin : !strcmp(a1, "stress") ? Q->d_stress : !strcmp(a1, "step") ? Q->d_step : !strcmp(a1, "final") ? Q->d_final : NULL;
        if (w) gtk_spin_button_set_value(GTK_SPIN_BUTTON(w), atof(a2)); else fprintf(g_qlog, "set: no such box %s\n", a1);
    } else if (!strcmp(cmd, "tick")) {
        int i = row_of(a1);
        GtkWidget *w = i >= 0 ? Q->row[i].tick : !strcmp(a1, "deep") ? Q->deep : !strcmp(a1, "lact") ? Q->lact : !strcmp(a1, "saved") ? Q->saved : NULL;
        if (!w) fprintf(g_qlog, "tick: no such box %s\n", a1);
        else if (!gtk_widget_is_sensitive(w) || !gtk_widget_get_mapped(w)) fprintf(g_qlog, "tick: %s is greyed or hidden\n", a1);
        else { g_qclick = 1; g_idle_add(idle_toggle, w); }
    } else if (!strcmp(cmd, "click")) {
        GtkWidget *b = NULL;
        int i;
        char k[40];
        for (i = 0; i < Q_N && !b; i++) {
            snprintf(k, sizeof k, "test-%s", q_key[i]); if (!strcmp(a1, k)) b = Q->row[i].b_test;
            snprintf(k, sizeof k, "find-%s", q_key[i]); if (!strcmp(a1, k)) b = Q->row[i].b_find;
            snprintf(k, sizeof k, "fix-%s", q_key[i]); if (!strcmp(a1, k)) b = Q->row[i].fix;
        }
        if (!b && !strcmp(a1, "fix")) b = Q->blk_fix;
        if (!b) b = !strcmp(a1, "preview") ? Q->b_preview : !strcmp(a1, "apply") ? Q->b_apply : !strcmp(a1, "stress") ? Q->b_stress :
                    !strcmp(a1, "save") ? Q->b_save : !strcmp(a1, "export") ? Q->b_export : !strcmp(a1, "lact") ? Q->b_lact :
                    !strcmp(a1, "load") ? Q->b_load : !strcmp(a1, "start") ? Q->b_start : !strcmp(a1, "factory") ? Q->b_factory :
                    !strcmp(a1, "limits") ? Q->b_limits : !strcmp(a1, "stop") ? Q->b_stop : !strcmp(a1, "use") ? Q->b_use :
                    !strcmp(a1, "applynow") ? Q->b_applynow : !strcmp(a1, "lactsave") ? Q->b_lactsave : !strcmp(a1, "saveprof") ? Q->b_saveprof : NULL;
        if (!b) fprintf(g_qlog, "click: no button %s\n", a1);
        else if (!gtk_widget_is_sensitive(b) || !gtk_widget_get_mapped(b)) fprintf(g_qlog, "click: %s is greyed or hidden\n", a1);
        else { g_qclick = 1; g_idle_add(idle_click, b); }
    } else if (!strcmp(cmd, "history-use")) {   /* (as a double-click: its dialog runs outside the script's own tick) */
        GtkTreePath *p = gtk_tree_path_new_from_indices(atoi(a1), -1);
        g_qclick = 1;
        gtk_tree_view_set_cursor(GTK_TREE_VIEW(Q->histv), p, NULL, FALSE);
        gtk_tree_path_free(p);
        g_idle_add(idle_hist, Q);
    } else if (!strcmp(cmd, "dialog")) {
        if (dl) { fprintf(g_qlog, "dialog: %s\n", gtk_window_get_title(GTK_WINDOW(dl))); tdump_w(dl, NULL); } else fprintf(g_qlog, "dialog: none\n");
    } else if (!strcmp(cmd, "dialog-press")) {
        if (!dl) fprintf(g_qlog, "dialog-press: no dialog\n");
        else {
            int resp = !strcmp(a1, "ok") ? GTK_RESPONSE_OK : !strcmp(a1, "end") ? GTK_RESPONSE_REJECT : GTK_RESPONSE_CANCEL;
            GtkWidget *bw = gtk_dialog_get_widget_for_response(GTK_DIALOG(dl), resp);
            if (resp == GTK_RESPONSE_OK && bw && !gtk_widget_is_sensitive(bw)) fprintf(g_qlog, "dialog-press: ok is greyed\n");
            else gtk_dialog_response(GTK_DIALOG(dl), resp);
        }
    } else if (!strcmp(cmd, "dialog-type")) {
        GtkWidget *e = dl ? g_object_get_data(G_OBJECT(dl), "entry") : NULL;
        if (!e && dl) e = find_entry(dl);
        if (!e) fprintf(g_qlog, "dialog-type: no box to type in\n"); else gtk_entry_set_text(GTK_ENTRY(e), a1);
    } else if (!strcmp(cmd, "dialog-tick")) {   /* the Nth tick box of the dialog (0 = the first) */
        int n = atoi(a1);
        GtkWidget *c = dl ? nth_check(dl, &n) : NULL;
        if (!c) fprintf(g_qlog, "dialog-tick: no such tick box\n"); else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c), !ticked(c));
    } else if (!strcmp(cmd, "wait-end")) g_qwait = 1;
    else if (!strcmp(cmd, "wait-dialog")) g_qwait = 2;
    else if (!strcmp(cmd, "wait-no-dialog")) g_qwait = 3;
    else if (!strcmp(cmd, "wait-run")) g_qwait = 4;
    else if (!strcmp(cmd, "sleep")) { /* one tick */ }
    else if (!strcmp(cmd, "shot")) shot(dl ? dl : gtk_widget_get_toplevel(Q->page), a1);
    else if (!strcmp(cmd, "shot-page")) {   /* the whole page, also the part below the fold (the guide's picture) */
        GtkWidget *vp = gtk_bin_get_child(GTK_BIN(Q->page)), *c = vp && GTK_IS_BIN(vp) ? gtk_bin_get_child(GTK_BIN(vp)) : NULL;
        GtkWidget *top = gtk_widget_get_toplevel(Q->page);
        int w, h;
        /* a layout still pending is done first (as the other shot hooks): drawing a widget whose size is not given out yet is a GTK CRITICAL */
        if (gtk_widget_is_toplevel(top) && GTK_IS_CONTAINER(top)) gtk_container_check_resize(GTK_CONTAINER(top));
        w = c ? gtk_widget_get_allocated_width(c) : 0;
        h = c ? gtk_widget_get_allocated_height(c) : 0;
        if (w > 1 && h > 1) {
            cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
            cairo_t *cr = cairo_create(sf);
            GtkStyleContext *sc = gtk_widget_get_style_context(gtk_widget_get_toplevel(Q->page));
            gtk_render_background(sc, cr, 0, 0, w, h);
            gtk_widget_draw(c, cr);
            cairo_destroy(cr);
            cairo_surface_write_to_png(sf, a1);
            cairo_surface_destroy(sf);
            fprintf(g_qlog, "shot: %s\n", a1);
        } else fprintf(g_qlog, "shot: nothing to draw\n");
    }
    else if (!strcmp(cmd, "destroy")) {   /* the window goes under an open dialog, as the tray's Quit can (third Fable check L9) */
        GtkWidget *tw = gtk_widget_get_toplevel(Q->page);
        fprintf(g_qlog, "script: quit (the window destroyed under %s)\n", dl ? gtk_window_get_title(GTK_WINDOW(dl)) : "no dialog");
        fflush(g_qlog);
        if (GTK_IS_WINDOW(tw)) gtk_widget_destroy(tw);
        return G_SOURCE_REMOVE;
    }
    else if (!strcmp(cmd, "quit")) { fprintf(g_qlog, "script: quit\n"); fflush(g_qlog); exit(0); }
    else fprintf(g_qlog, "script: unknown command %s\n", cmd);
    fflush(g_qlog);
    return G_SOURCE_CONTINUE;
}
static void script_start(qgui *Q)
{
    const char *s = getenv("SRS_TEST_QUICK_SCRIPT"), *lg = getenv("SRS_TEST_QUICK_LOG"), *t = getenv("SRS_TESTING");
    char *txt = NULL;
    if (!s || !lg || !t || strcmp(t, "1") || !gtd_test_hooks_ok(1)) return;
    if (!g_file_get_contents(s, &txt, NULL, NULL) || !(g_qlog = fopen(lg, "w"))) { g_free(txt); return; }
    g_qscript = g_strsplit(txt, "\n", -1);
    g_free(txt);
    g_timeout_add(300, script_tick, Q);
}

/* ------------------------------------------------------------------ the page */
static gboolean free_idle(gpointer d) { qgui *Q = d; if (Q->hold) return G_SOURCE_CONTINUE; g_free(Q->st); g_free(Q); return G_SOURCE_REMOVE; }
static void on_destroy(GtkWidget *w, gpointer d)
{
    qgui *Q = d;
    (void)w;
    Q->dead = 1;
    g_qscript = NULL;
    if (Q->timer) { g_source_remove(Q->timer); Q->timer = 0; }
    if (Q->tick_t) { g_source_remove(Q->tick_t); Q->tick_t = 0; }
    if (Q->out_t) { g_source_remove(Q->out_t); Q->out_t = 0; }
    g_object_unref(Q->hist);
    g_timeout_add(200, free_idle, Q);   /* (after its last dialog); a search goes on: it is its own process */
}

static GtkWidget *frame(const char *title, GtkWidget *child)
{
    GtkWidget *f = gtk_frame_new(NULL), *l = gtk_label_new(NULL);
    char *mk = g_markup_printf_escaped("<b>%s</b>", title);
    gtk_label_set_markup(GTK_LABEL(l), mk);
    g_free(mk);
    gtk_frame_set_label_widget(GTK_FRAME(f), l);
    gtk_container_set_border_width(GTK_CONTAINER(child), 8);
    gtk_container_add(GTK_CONTAINER(f), child);
    return f;
}
static GtkWidget *dur(GtkWidget *grid, int y, const char *label, const char *unit, int lo, int hi, int step, int val, const char *tip, qgui *Q)
{
    GtkWidget *l = lbl(label, 0), *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    gtk_widget_set_tooltip_text(s, tip);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), s);
    aname(s, label);
    gtk_grid_attach(GTK_GRID(grid), l, 0, y, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), s, 1, y, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), lbl(unit, 0), 2, y, 1, 1);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_opt), Q);
    return s;
}

int gtune_quick_for_nvidia(GtkWidget *quick)
{
    qgui *Q = quick ? g_object_get_data(G_OBJECT(quick), "qgui") : NULL;
    const gtune_gpu *g = Q && !Q->dead ? gpu(Q) : NULL;
    return g && gtune_is_nvidia(g);
}

GtkWidget *gtune_quick_new(GtkWidget *tool, GtkWidget *const search[4], GtkWidget *profiles)
{
    qgui *Q = g_new0(qgui, 1);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *h, *left, *right, *grid, *bb, *l, *tsw;
    static const char *const titles[Q_N] = { "Voltage offset", "Core clock offset", "VRAM speed", "Power limit" };
    static const char *const units[Q_N] = { "mV", "MHz", "MHz", "W" };
    static const char *const plain[Q_N] = { "Lower = less heat and power; too low is unstable.", "Higher = more speed; too high freezes or crashes.",
                                            "The highest memory clock. Faster memory; too fast gets slower, not faster.", "How much power the card may draw." };
    static const char *const hcols[HQ_N - 1] = { "Started", "Search", "Values", "Result and suggestion" };
    int i;
    Q->page = sw;
    Q->tool = tool;
    for (i = 0; i < BS_AX_N; i++) Q->search[i] = search[i];
    Q->profiles = profiles;
    Q->idx = -1;
    Q->res_ri = 0;
    g_object_set_data(G_OBJECT(sw), "qgui", Q);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_set_border_width(GTK_CONTAINER(v), 10);
    gtk_container_add(GTK_CONTAINER(sw), v);
    l = lbl("Quick tune: the card now on the left, your plan on the right. Tick \"change\" on the rows you want, then Preview, Apply..., or "
            "test one value (Test...) or let SRS find the best one (Find best...). Every change and every test asks first, with its warning.", 1);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 150);
    gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
    Q->l_amd = lbl("Quick tune is for AMD cards in this version: use Try a setting for this card.", 1);
    cls(Q->l_amd, "burner-orange", 1);
    gtk_box_pack_start(GTK_BOX(v), Q->l_amd, FALSE, FALSE, 0);

    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_pack_start(GTK_BOX(v), h, FALSE, FALSE, 0);
    /* the card now (read only) */
    left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    Q->l_card = lbl("", 1);
    cls(Q->l_card, "burner-bold", 1);
    gtk_box_pack_start(GTK_BOX(left), Q->l_card, FALSE, FALSE, 0);
    {
        GtkWidget **now[] = { &Q->l_vo, &Q->l_sclk, &Q->l_mclk, &Q->l_power, &Q->l_fan, &Q->l_temp, &Q->l_live, &Q->l_svc, &Q->l_lact, &Q->l_cc, &Q->l_confl, &Q->l_lim };
        for (i = 0; i < (int)(sizeof now / sizeof now[0]); i++) {
            *now[i] = lbl("", 1);
            gtk_label_set_max_width_chars(GTK_LABEL(*now[i]), 52);
            gtk_label_set_selectable(GTK_LABEL(*now[i]), TRUE);
            gtk_box_pack_start(GTK_BOX(left), *now[i], FALSE, FALSE, 0);
            if (i == 6) gtk_box_pack_start(GTK_BOX(left), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 3);
        }
    }
    gtk_widget_set_size_request(left, 300, -1);   /* (the card's lines readable; the plan takes the rest) */
    gtk_box_pack_start(GTK_BOX(h), frame("Card now", left), FALSE, FALSE, 0);

    /* the plan */
    right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 2);
    for (i = 0; i < Q_N; i++) {
        qrow *r = &Q->row[i];
        GtkWidget *nb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        char an[120];
        r->Q = Q;
        r->i = i;
        r->title = titles[i];
        r->unit = units[i];
        r->sign = i < 2;
        r->titlel = lbl(NULL, 0);
        {
            char *mk = g_markup_printf_escaped("<b>%s</b> (%s)", titles[i], units[i]);
            gtk_label_set_markup(GTK_LABEL(r->titlel), mk);
            g_free(mk);
        }
        gtk_widget_set_tooltip_text(r->titlel, plain[i]);
        r->spin = gtk_spin_button_new_with_range(-1, 1, 1);
        gtk_spin_button_set_increments(GTK_SPIN_BUTTON(r->spin), i == Q_POWER ? 5 : i == Q_VO ? 5 : 25, i == Q_POWER ? 25 : 50);
        gtk_label_set_mnemonic_widget(GTK_LABEL(r->titlel), r->spin);
        snprintf(an, sizeof an, "%s in %s", titles[i], units[i]);
        aname(r->spin, an);
        g_signal_connect(r->spin, "value-changed", G_CALLBACK(on_opt), Q);
        r->tick = gtk_check_button_new_with_label("change");
        snprintf(an, sizeof an, "Change the %s (part of the plan)", titles[i]);
        aname(r->tick, an);
        gtk_widget_set_tooltip_text(r->tick, "Ticked = this row is part of the plan: Preview, Apply..., Save as profile... and Export to LACT... use it.");
        g_signal_connect(r->tick, "toggled", G_CALLBACK(on_opt), Q);
        r->b_test = qbtn("Test...", "Try this one value and load the card with GPU Burnin for the stress test time, with every detector of the searches. "
                         "Afterwards the card goes back to the values it had; Apply now keeps a value that passed.", G_CALLBACK(on_test), r);
        snprintf(an, sizeof an, "Test the %s value", titles[i]);
        aname(r->b_test, an);
        r->b_find = qbtn("Find best...", "Start the matching search from this value: Find a safe undervolt, Find a safe overclock, Find best VRAM speed or "
                         "Find best efficiency, with the durations below (the VRAM speed search always starts at the card's memory clock now and "
                         "only goes up; the line under the row shows it). One confirmation, then it runs.", G_CALLBACK(on_find), r);
        snprintf(an, sizeof an, "Find the best %s", titles[i]);
        aname(r->b_find, an);
        r->range = lbl("", 0);
        cls(r->range, "dim-label", 1);
        r->note = lbl("", 1);
        gtk_label_set_max_width_chars(GTK_LABEL(r->note), 70);
        r->fix = gtk_button_new_with_label("");
        g_signal_connect(r->fix, "clicked", G_CALLBACK(on_fix), r);
        snprintf(an, sizeof an, "Fix what keeps the %s search from starting", titles[i]);
        aname(r->fix, an);
        gtk_grid_attach(GTK_GRID(grid), r->titlel, 0, i * 2, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), r->spin, 1, i * 2, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), r->tick, 2, i * 2, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), r->b_test, 3, i * 2, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), r->b_find, 4, i * 2, 1, 1);
        gtk_box_pack_start(GTK_BOX(nb), r->range, FALSE, FALSE, 0);   /* (under the row: the window stays narrow enough) */
        gtk_box_pack_start(GTK_BOX(nb), r->note, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(nb), r->fix, FALSE, FALSE, 0);
        gtk_widget_set_margin_bottom(nb, 4);
        gtk_grid_attach(GTK_GRID(grid), nb, 0, i * 2 + 1, 5, 1);
    }
    {
        GtkWidget *bh = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        Q->blk_note = lbl("", 1);
        cls(Q->blk_note, "burner-orange", 1);
        Q->blk_fix = gtk_button_new_with_label("");
        aname(Q->blk_fix, "Fix what keeps tests and searches from starting");
        g_signal_connect(Q->blk_fix, "clicked", G_CALLBACK(on_blk_fix), Q);
        gtk_box_pack_start(GTK_BOX(bh), Q->blk_note, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(bh), Q->blk_fix, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(right), bh, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(right), grid, FALSE, FALSE, 0);
    /* the ticks */
    Q->deep = gtk_check_button_new_with_label("Allow values past the suggested floor");
    aname(Q->deep, "Allow values past the suggested floor");
    {   /* (its words wrap: the window stays narrow enough) */
        GtkWidget *dw = gtk_bin_get_child(GTK_BIN(Q->deep));
        if (GTK_IS_LABEL(dw)) { gtk_label_set_line_wrap(GTK_LABEL(dw), TRUE); gtk_label_set_max_width_chars(GTK_LABEL(dw), 60); gtk_label_set_width_chars(GTK_LABEL(dw), 30); }
    }
    g_signal_connect(Q->deep, "toggled", G_CALLBACK(on_deep), Q);
    gtk_box_pack_start(GTK_BOX(right), Q->deep, FALSE, FALSE, 0);
    Q->deep_note = lbl("", 1);
    cls(Q->deep_note, "dim-label", 1);
    gtk_widget_set_margin_start(Q->deep_note, 26);
    gtk_box_pack_start(GTK_BOX(right), Q->deep_note, FALSE, FALSE, 0);
    Q->lact_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    Q->lact = gtk_check_button_new_with_label("Test anyway while LACT runs");
    aname(Q->lact, "Test anyway while LACT runs");
    g_signal_connect(Q->lact, "toggled", G_CALLBACK(on_opt), Q);
    gtk_box_pack_start(GTK_BOX(Q->lact_box), Q->lact, FALSE, FALSE, 0);
    Q->lact_note = lbl("A test only: LACT puts its own values back at its next apply. To keep values while LACT runs, use Apply through LACT...", 1);
    cls(Q->lact_note, "dim-label", 1);
    gtk_widget_set_margin_start(Q->lact_note, 26);
    gtk_box_pack_start(GTK_BOX(Q->lact_box), Q->lact_note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), Q->lact_box, FALSE, FALSE, 0);
    Q->saved = gtk_check_button_new_with_label("I have saved my work and closed other programs");
    aname(Q->saved, "I have saved my work and closed other programs");
    gtk_widget_set_tooltip_text(Q->saved, "A test or search can freeze or restart the PC. Needed for Test..., Find best... and Stress test the plan...");
    g_signal_connect(Q->saved, "toggled", G_CALLBACK(on_opt), Q);
    gtk_box_pack_start(GTK_BOX(right), Q->saved, FALSE, FALSE, 0);
    Q->b_limits = qbtn("Limits and LACT...", "srs-burnerd's limits (the undervolt floor, the core clock ceiling) and whether Test anyway may be used while "
                       "LACT runs. Needs the administrator password (Try a setting's own dialog).", G_CALLBACK(on_limits), Q);
    gtk_widget_set_halign(Q->b_limits, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(right), Q->b_limits, FALSE, FALSE, 0);
    /* the durations (the search pages' defaults) */
    grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    Q->d_stress = dur(grid, 0, "Stress test", "s (Test..., Stress test the plan...)", 5, 3600, 5, BS_DEF_SECONDS,
                      "How long Test... and Stress test the plan... load the card.", Q);
    Q->d_step = dur(grid, 1, "Search", "s per step (Find best...)", 1, 600, 10, BS_DEF_SECONDS, "How long a search loads the card at every value.", Q);
    Q->d_final = dur(grid, 2, "Final check", "min at the suggestion (0 = none)", 0, 60, 1, BS_DEF_FINAL_S / 60,
                     "The final check at a search's suggestion, in minutes of load.", Q);
    {   /* 3.1: the temperature limit, the same one the search pages use (remembered; above 100 C typed to confirm) */
        GtkWidget *l = lbl("Temperature limit", 0);
        Q->d_limit = gtk_spin_button_new_with_range(70, 100, 1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(Q->d_limit), BS_DEF_LIMIT_C);
        gtk_widget_set_tooltip_text(Q->d_limit, "GPU Burnin stops a test or a search step when the card reaches this temperature. The same limit as "
                                    "the search pages, remembered for you; above 100 C you type the value to confirm it; never above the card's own "
                                    "critical temperature minus 5 C.");
        gtk_label_set_mnemonic_widget(GTK_LABEL(l), Q->d_limit);
        aname(Q->d_limit, "Temperature limit in degrees C");
        Q->d_limit_unit = lbl("\u00b0C (Test..., Find best...)", 0);
        gtk_grid_attach(GTK_GRID(grid), l, 0, 3, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), Q->d_limit, 1, 3, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), Q->d_limit_unit, 2, 3, 1, 1);
        g_signal_connect(Q->d_limit, "value-changed", G_CALLBACK(on_limit), Q);
    }
    gtk_box_pack_start(GTK_BOX(right), frame("Durations", grid), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), frame("Your plan", right), TRUE, TRUE, 0);

    /* the buttons */
    /* MNEMONIC-MENU: quick-tune (the tab bar and the launchers share the window: only S and X are free for this page) */
    bb = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(bb), GTK_SELECTION_NONE);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(bb), 9);
    Q->b_preview = qbtn("Preview", "Show exactly what SRS's GPU service would write for the ticked rows. Nothing is sent.", G_CALLBACK(on_preview), Q);
    Q->b_apply = qbtn("Apply...", "Apply the ticked rows through Try a setting's Apply dialog: every warning, every typed confirmation, Cancel the default.",
                      G_CALLBACK(on_apply), Q);
    Q->b_stress = qbtn("_Stress test the plan...", "Load the card as it is now (after Apply...) with GPU Burnin for the stress test time, with every detector; "
                       "afterwards it is back on these values.", G_CALLBACK(on_stress), Q);
    Q->b_save = qbtn("Save as profile...", "Save the ticked rows as a profile of yours (the Profiles page's dialog). Nothing on the card changes.", G_CALLBACK(on_save), Q);
    Q->b_export = qbtn("E_xport to LACT...", "Write a NEW file with a LACT profile of the ticked rows (Save for LACT). LACT's own file is never written.",
                       G_CALLBACK(on_export), Q);
    Q->b_lact = qbtn("Apply through LACT...", "While LACT runs: LACT takes the ticked rows into the profile it has in force and keeps them. SRS's own limits "
                     "apply; LACT puts the old values back unless you click Keep.", G_CALLBACK(on_lact_apply), Q);
    Q->b_load = qbtn("Load current values", "Put the card's values now into the plan (nothing ticked).", G_CALLBACK(on_load), Q);
    Q->b_start = qbtn("Go back to how it was...", "Try a setting's own button: the values the card had before SRS's first change since the PC started.",
                      G_CALLBACK(on_goback), Q);
    Q->b_factory = qbtn("Go back to factory settings...", "Try a setting's own button: the driver's reset, then the factory power limit.", G_CALLBACK(on_goback), Q);
    /* MNEMONIC-END */
    {
        GtkWidget *bs[] = { Q->b_preview, Q->b_apply, Q->b_stress, Q->b_save, Q->b_export, Q->b_lact, Q->b_load, Q->b_start, Q->b_factory };
        for (i = 0; i < (int)(sizeof bs / sizeof bs[0]); i++) gtk_container_add(GTK_CONTAINER(bb), bs[i]);
    }
    gtk_box_pack_start(GTK_BOX(v), bb, FALSE, FALSE, 0);
    Q->plan_note = lbl("", 1);
    cls(Q->plan_note, "burner-orange", 1);
    gtk_box_pack_start(GTK_BOX(v), Q->plan_note, FALSE, FALSE, 0);

    /* the run: progress and Stop; then the result with its buttons */
    Q->runbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    {
        GtkWidget *pv = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        Q->prog = lbl("", 1);
        cls(Q->prog, "burner-bold", 1);
        Q->prog2 = lbl("", 1);
        cls(Q->prog2, "dim-label", 1);
        gtk_box_pack_start(GTK_BOX(pv), Q->prog, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(pv), Q->prog2, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(Q->runbox), pv, TRUE, TRUE, 0);
    }
    Q->b_stop = qbtn("Stop", "Stop the search or test at once: its tuning session puts the card back on the values it had.", G_CALLBACK(on_stop), Q);
    cls(Q->b_stop, "destructive-action", 1);
    gtk_box_pack_start(GTK_BOX(Q->runbox), Q->b_stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), Q->runbox, FALSE, FALSE, 0);
    Q->resbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    Q->res = lbl("", 1);
    gtk_label_set_max_width_chars(GTK_LABEL(Q->res), 150);
    gtk_box_pack_start(GTK_BOX(Q->resbox), Q->res, FALSE, FALSE, 0);
    {
        GtkWidget *rb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        Q->b_use = qbtn("Use in plan", "Put this value into its row of the plan (ticked). Nothing is sent.", G_CALLBACK(on_use), Q);
        Q->b_applynow = qbtn("Apply now...", "Apply this value through Try a setting's Apply dialog (every warning).", G_CALLBACK(on_applynow), Q);
        Q->b_lactsave = qbtn("Save into LACT...", "Put this value into the plan (its row ticked) and apply the plan's ticked rows through LACT, as Apply "
                             "through LACT... does (LACT keeps them). Nothing is sent if the value does not fit its row now.", G_CALLBACK(on_lactsave), Q);
        Q->b_saveprof = qbtn("Save as profile...", "Save this result as a profile (checked when its final check passed).", G_CALLBACK(on_saveprof), Q);
        gtk_box_pack_start(GTK_BOX(rb), Q->b_use, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(rb), Q->b_applynow, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(rb), Q->b_lactsave, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(rb), Q->b_saveprof, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(Q->resbox), rb, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(v), Q->resbox, FALSE, FALSE, 0);

    /* the output and the history */
    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    Q->outv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(Q->outv), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(Q->outv), GTK_WRAP_WORD_CHAR);
    aname(Q->outv, "Quick tune messages");
    Q->out = gtk_text_view_get_buffer(GTK_TEXT_VIEW(Q->outv));
    tsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(tsw), 130);
    gtk_widget_set_size_request(tsw, 330, -1);
    gtk_container_add(GTK_CONTAINER(tsw), Q->outv);
    gtk_box_pack_start(GTK_BOX(h), frame("Output", tsw), TRUE, TRUE, 0);
    Q->hist = gtk_list_store_new(HQ_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    Q->histv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(Q->hist));
    for (i = 0; i < HQ_N - 1; i++) {
        GtkCellRenderer *cr = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(hcols[i], cr, "text", i, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        if (i == HQ_RESULT) { g_object_set(cr, "ellipsize", PANGO_ELLIPSIZE_END, NULL); gtk_tree_view_column_set_expand(c, TRUE); }
        gtk_tree_view_append_column(GTK_TREE_VIEW(Q->histv), c);
    }
    aname(Q->histv, "History of tests and searches");
    gtk_widget_set_tooltip_text(Q->histv, "Every test and search, newest first. Double-click (or Enter) a search with a suggestion to put it into the plan.");
    g_signal_connect(Q->histv, "row-activated", G_CALLBACK(on_hist_row), Q);
    tsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(tsw), 130);
    gtk_widget_set_size_request(tsw, 400, -1);
    gtk_container_add(GTK_CONTAINER(tsw), Q->histv);
    gtk_box_pack_start(GTK_BOX(h), frame("History", tsw), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(v), h, TRUE, TRUE, 0);

    {   /* the tab's test dump names buttons by this (tests/gpu-tune-test.sh) */
        static const char *const rk[Q_N] = { "vo", "sclk", "mclk", "power" };
        struct { GtkWidget *w; const char *t; } tg[] = {
            { Q->blk_fix, "!quick-fix" }, { Q->deep, "!quick-deep" }, { Q->lact, "!quick-lact" }, { Q->saved, "!quick-saved" },
            { Q->b_limits, "!quick-limits" }, { Q->b_preview, "!quick-preview" }, { Q->b_apply, "!quick-apply" }, { Q->b_stress, "!quick-stress" },
            { Q->b_save, "!quick-save" }, { Q->b_export, "!quick-export" }, { Q->b_lact, "!quick-lact-apply" }, { Q->b_load, "!quick-load" },
            { Q->b_start, "!quick-start" }, { Q->b_factory, "!quick-factory" }, { Q->b_stop, "!quick-stop" }, { Q->b_use, "!quick-use" },
            { Q->b_applynow, "!quick-apply-now" }, { Q->b_lactsave, "!quick-lact-save" }, { Q->b_saveprof, "!quick-save-result" } };
        static char rt[Q_N][4][24];
        for (i = 0; i < (int)(sizeof tg / sizeof tg[0]); i++) g_object_set_data(G_OBJECT(tg[i].w), "target", (gpointer)tg[i].t);
        for (i = 0; i < Q_N; i++) {
            GtkWidget *rw[4] = { Q->row[i].tick, Q->row[i].b_test, Q->row[i].b_find, Q->row[i].fix };
            static const char *const what[4] = { "change", "test", "find", "fix" };
            int k;
            for (k = 0; k < 4; k++) {
                snprintf(rt[i][k], sizeof rt[i][k], "!quick-%s-%s", what[k], rk[i]);
                g_object_set_data(G_OBJECT(rw[k]), "target", rt[i][k]);
            }
        }
    }
    g_signal_connect(sw, "destroy", G_CALLBACK(on_destroy), Q);
    g_signal_connect(sw, "map", G_CALLBACK(on_map), Q);
    gtk_widget_show_all(sw);
    for (i = 0; i < Q_N; i++) { gtk_widget_set_no_show_all(Q->row[i].fix, TRUE); gtk_widget_hide(Q->row[i].fix); }
    {
        GtkWidget *hide[] = { Q->runbox, Q->resbox, Q->plan_note, Q->lact_box, Q->l_amd, Q->b_lact, Q->blk_note, Q->blk_fix };
        for (i = 0; i < (int)(sizeof hide / sizeof hide[0]); i++) { gtk_widget_set_no_show_all(hide[i], TRUE); gtk_widget_hide(hide[i]); }
    }
    refresh(Q);
    hist_fill(Q);
    say(Q, "Quick tune is ready. Nothing changes until you press a button and confirm.");
    Q->tick_t = g_timeout_add(5000, refresh_tick, Q);
    script_start(Q);
    return sw;
}
