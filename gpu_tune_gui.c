/* gpu_tune_gui.c - the SRS Burner (GPU Tuning) tab's "Try a setting" page (see gpu_tune_gui.h; design 4.2 - 4.5).
 *
 * Rules this page keeps (design 4.3 / 4.4 and the owner's phase 4 rules):
 *   - until this user accepted the one-time agreement, the page shows only the status, the badge and Unlock GPU tuning...
 *   - a row starts as "no change"; a value is staged when the user moves its control, or ticks the row's "Apply this
 *     value" box to stage the value it shows (the card's file shows the driver's STAGED table, so a value it shows may
 *     never have been committed: Apply then sends and commits it). Every staged OverDrive value is sent, also one equal
 *     to what the file shows; only a power limit equal to the card's is left out (it has no "Apply this value" box). A
 *     card that runs a value outside SRS's limits (LACT's -121 mV below the -110 mV floor, for example) shows it as it is
 *     and stages nothing;
 *   - the sliders end at the limits: the undervolt floor, the clock ceiling, the driver's memory range, and for the
 *     power limit the card's own maximum (power1_cap_max) - there is nothing above it, and nothing suggests more power;
 *   - nothing is sent before Apply: Show what would change asks the service's two read questions only, Cancel in any
 *     dialog sends nothing, and every dialog's default button is Cancel (Enter cancels);
 *   - every change shows its warning (burner_warn.c) each time, never "do not show again"; past a rated limit the user
 *     types the new number, below the suggested floor a box must be ticked, while LACT runs "Test anyway" is ticked
 *     each time (and only when the administrator allows it);
 *   - the service's refusals are shown in plain words (bw_refusal_words) with the service's own sentence under them.
 * The request itself goes from a worker thread (the service may wait for another change first), so the window stays
 * responsive; the page is kept until that thread is done.
 *
 * Tests (tests/burner-try-test.sh): SRS_TEST_BURNER_SCRIPT=FILE drives the page and its dialogs line by line and
 * SRS_TEST_BURNER_LOG=FILE gets what they show (texts, buttons, the default button, staged values); it works only with
 * SRS_TESTING=1, a made-up /sys (an absolute SRS_TEST_SYSFS_ROOT) and a test socket (SRS_BURNERD_SOCKET, not the real
 * service's), never on the real system (gpu_tune_gui_dlg.h).
 * RTM review M13: the page's status (the card, its values) is read again only while none of its dialogs runs; a re-read
 * asked for meanwhile (the session's heartbeat, a search that ended, the window's Refresh) waits until the dialog - and
 * the change it confirmed - is done, so a confirmed change always goes to the card it was confirmed for.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "gpu_tune_gui.h"
#include "burner_agree.h"
#include "burner_nvplan.h"
#include "burner_profile.h"
#include "burner_warn.h"
#include "gpu_tune.h"
#include "gpu_tune_gui_dlg.h"
#include "gpu_tune_run.h"
#include "runenv.h"
#include "perf_autostart.h"   /* srs_spawn_pumped (owner F1: the limit changes through pkexec; owner F4: the one pkexec systemctl call) */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

enum { R_VO, R_SCLK, R_MCLK, R_POWER, R_N };

typedef struct {
    const char *key, *title, *plain, *unit;
    int sign;
    GtkWidget *titlel, *plainl, *lo_l, *hi_l, *scale, *spin, *now, *newl, *note, *fix, *inc;
    GtkAdjustment *adj;
    int ok, lo, hi, nowv, staged, val;
    int pin;                  /* "Apply this value" ticked by hand: staged even at the value the card's file shows */
} brow;

typedef struct {
    GtkWidget *page, *card, *svc, *lact, *badge, *badge_lbl, *locked, *tune, *why, *pending, *msg, *agreed;
    GtkWidget *b_unlock, *b_show, *b_cancel, *b_apply, *b_start, *b_factory, *b_lact, *lact_why;
    GtkWidget *locked_lbl;     /* the locked view's text (inside a sandbox: why nothing can be changed, Unlock greyed) */
    GtkWidget *lim[7];
    GtkWidget *b_limits;       /* (owner F1) Limits and LACT...: the administrator moves srs-burnerd's limits from the window */
    GtkWidget *sessl, *lactl;  /* 3.0 phase 5: the tuning session / reset watch / last return line; LACT's file changed (red) */
    GtkWidget *fan_lbl, *fan_why, *b_fan_curve, *b_fan_zero, *b_fan_auto;   /* 3.0: the fan */
    GtkWidget *nvl, *nvbox, *nv_lock_lbl, *b_nv_lock, *b_nv_unlock, *b_nv_curve, *fanbox;   /* 3.0: NVIDIA (untested on real cards) */
    GtkWidget *amd_only;      /* the AMD-only "greyed" line under the settings (hidden for an NVIDIA card: 3.0 phase 11 triple check) */
    gtune_fan fan;
    GtkWidget *confl_box, *confl_lbl, *b_confl;   /* 3.0, owner F4: programs that conflict with SRS's GPU service, Switch them off... */
    brow row[R_N];
    gtune_status *st;
    gtune_session S;          /* this window's tuning session: begun before its first change, a heartbeat every 5 s */
    guint hb;                 /* the heartbeat's timer (0 = none) */
    char ended[1800];         /* how the service ended this window's session ("" = it did not) */
    char pci[16];
    int idx, setting, busy, dead, last_mod;
    char prof_checked[320];   /* the values staged last came from a checked profile: how it was checked ("" = not) */
    int prof_v[4];            /* ... and those values (GTN_NONE = not set) */
    bpf_profile prof;         /* ... and that profile ("checked with": 3.0 phase 8 triple check) */
    int hold, freeing;        /* dialogs running now (the page is kept until they are closed); freeing is scheduled */
    int refresh_pending;      /* a re-read was asked for while a dialog ran: it is done when the last one is closed (M13) */
    void (*changed)(int modified, gpointer data);
    gpointer data;
} bgui;

static GtkWidget *g_dlg;      /* the dialog that is open now (tests read it) */
/* (third Fable check L11) the outcome of the page's last Apply... (done, not made and why, cancelled, refused before
   sending), numbered: Quick tune says it in its own output after it staged values here (gtune_tool_outcome) */
static unsigned g_tout_seq;
static char g_tout[900];
static void tool_outcome(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void tool_outcome(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_tout, sizeof g_tout, fmt, ap);
    va_end(ap);
    g_tout_seq++;
}
static FILE *g_tlog;          /* (tests) the script's log */
#define BS_HEARTBEAT_S 5      /* the window's session heartbeat (srs-burnerd gives a session up after 20 s without one) */

static void refresh(bgui *G);
static void on_apply(GtkButton *b, gpointer d);
static void on_limits(GtkButton *b, gpointer d);
static int limits_pkexec_test(void);
static void session_keep(bgui *G);
static gboolean hb_tick(gpointer d);

/* ------------------------------------------------------------------ small helpers */
static GtkWidget *lbl(const char *text, float x, int wrap)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), x);
    if (wrap) { gtk_label_set_line_wrap(GTK_LABEL(l), TRUE); gtk_label_set_max_width_chars(GTK_LABEL(l), 100); }
    return l;
}

/* a wrapped label of a dialog: 84 characters wide, so the dialog is as wide as its text and only as tall as needed */
static GtkWidget *dlbl(const char *text)
{
    GtkWidget *l = lbl(text, 0, 1);
    gtk_label_set_width_chars(GTK_LABEL(l), 84);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 84);
    return l;
}

static void cls(GtkWidget *w, const char *c, int on)
{
    GtkStyleContext *sc = gtk_widget_get_style_context(w);
    if (on) gtk_style_context_add_class(sc, c); else gtk_style_context_remove_class(sc, c);
}

static GtkWidget *btn(const char *label, const char *target, const char *tip, GCallback cb, bgui *G)
{
    GtkWidget *b = gtk_button_new_with_mnemonic(label);
    g_object_set_data(G_OBJECT(b), "target", (gpointer)target);   /* the tab's test dump names buttons by this */
    gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, G);
    return b;
}

static void fmt(char *b, size_t n, int v, const char *unit, int sign)
{
    if (v == GTN_NONE) snprintf(b, n, "not available");
    else snprintf(b, n, sign && v ? "%+d %s" : "%d %s", v, unit);
}

static GtkWindow *top(bgui *G)
{
    GtkWidget *t = gtk_widget_get_toplevel(G->page);
    return GTK_IS_WINDOW(t) ? GTK_WINDOW(t) : NULL;
}

static void css_once(void)
{
    static int done;
    GtkCssProvider *c;
    if (done) return;
    done = 1;
    c = gtk_css_provider_new();
    gtk_css_provider_load_from_data(c,
        ".burner-badge { background-color: #c2560c; color: #ffffff; padding: 6px 12px; border-radius: 4px; font-weight: bold; }"
        ".burner-badge label { color: #ffffff; }"
        ".burner-stock { background-color: alpha(@theme_fg_color, 0.06); padding: 6px 12px; border-radius: 4px; }"
        ".burner-orange { color: #d9730d; }"
        ".burner-red { color: #c01c28; font-weight: bold; }"
        ".burner-section { font-weight: bold; }"
        ".burner-staged { font-weight: bold; color: #d9730d; }", -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(c), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    g_object_unref(c);
}

/* ------------------------------------------------------------------ dialogs */
/* a dialog whose default (and focused) button is Cancel: Enter cancels; Escape too */
static GtkWidget *dlg_new(bgui *G, const char *title, const char *ok, GtkWidget **okb)
{
    GtkWidget *d = gtk_dialog_new_with_buttons(title, top(G), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, NULL, NULL);
    GtkWidget *c;
    if (ok) {
        c = gtk_dialog_add_button(GTK_DIALOG(d), "_Cancel", GTK_RESPONSE_CANCEL);
        *okb = gtk_dialog_add_button(GTK_DIALOG(d), ok, GTK_RESPONSE_OK);
        cls(*okb, "destructive-action", 1);
    } else c = gtk_dialog_add_button(GTK_DIALOG(d), "_Close", GTK_RESPONSE_CANCEL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    gtk_widget_set_can_default(c, TRUE);
    gtk_widget_grab_default(c);
    gtk_window_set_default_size(GTK_WINDOW(d), 760, -1);
    g_object_set_data(G_OBJECT(d), "cancel", c);
    return d;
}

/* the page's memory is freed only when its tab is gone AND no dialog or change of it is still running */
static gboolean free_idle(gpointer d) { bgui *G = d; g_free(G->st); g_free(G); return G_SOURCE_REMOVE; }
static void maybe_free(bgui *G)
{
    if (G->dead && !G->hold && !G->busy && !G->freeing) { G->freeing = 1; g_idle_add(free_idle, G); }
}

/* RTM review M13: while a dialog of the page runs - or a step that opens one dialog after another and then sends the
   change (Apply..., the fan dialogs) - the page is held: it is kept even if its tab is closed, and its status (G->st,
   G->idx) is not read again. A re-read asked for meanwhile is done when the last hold ends (refresh_later) */
static void page_hold(bgui *G) { G->hold++; }
static void page_release(bgui *G)
{
    if (--G->hold > 0) return;
    if (G->dead) { maybe_free(G); return; }
    if (G->refresh_pending && !G->busy) refresh(G);   /* (a change that runs now re-reads when it is done) */
}
static void refresh_later(bgui *G)
{
    if (G->hold > 0) {
        G->refresh_pending = 1;
        if (g_tlog) { fprintf(g_tlog, "refresh: waits until the dialog is closed\n"); fflush(g_tlog); }
        return;
    }
    if (!G->busy) refresh(G);
}
/* the page still shows the card a dialog was opened for */
static int card_still(const bgui *G, const char *pci)
{
    return !G->dead && G->st && G->idx >= 0 && !strcmp(G->st->gpu[G->idx].pci, pci);
}

/* run a dialog (gtd_run: a dialog destroyed with its window answers Cancel); while it runs the page is held. Cancel when
   the page went away meanwhile */
static int dlg_run(bgui *G, GtkWidget *d)
{
    int r, dead;
    page_hold(G);
    r = gtd_run(&d, NULL, &g_dlg);
    gtd_end(&d);
    dead = G->dead;
    page_release(G);   /* (when the page is gone: its memory is freed from an idle callback, after this returns) */
    return dead ? GTK_RESPONSE_CANCEL : r;
}

/* a block of text: "\n\n" starts a paragraph, a line "- ..." is a point */
static void add_text(GtkWidget *box, const char *text, int margin)
{
    char *t = g_strdup(text), *line, *sv = NULL;
    for (line = strtok_r(t, "\n", &sv); line; line = strtok_r(NULL, "\n", &sv)) {
        GtkWidget *l;
        if (!strncmp(line, "- ", 2)) {
            char *p = g_strdup_printf("• %s", line + 2);
            l = dlbl(p);
            g_free(p);
            gtk_widget_set_margin_start(l, margin + 14);
        } else { l = dlbl(line); gtk_widget_set_margin_start(l, margin); gtk_widget_set_margin_top(l, 4); }
        gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 1);
    }
    g_free(t);
}

/* the dialog's text box; scroll: in a scrolled window (several warnings at once), else the dialog grows with its text */
static GtkWidget *dlg_box_s(GtkWidget *d, int scroll)
{
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(d)), *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(box), 14);
    if (scroll) {
        GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), 600);
        gtk_container_add(GTK_CONTAINER(sw), box);
        gtk_box_pack_start(GTK_BOX(area), sw, TRUE, TRUE, 0);
    } else gtk_box_pack_start(GTK_BOX(area), box, TRUE, TRUE, 0);
    return box;
}
static GtkWidget *dlg_box(GtkWidget *d) { return dlg_box_s(d, 0); }

static void heading(GtkWidget *box, const char *text, int orange, int big)
{
    GtkWidget *l = dlbl(NULL);
    char *mk = g_markup_printf_escaped(big ? "<big><b>%s</b></big>" : "<b>%s</b>", text);
    gtk_label_set_markup(GTK_LABEL(l), mk);
    g_free(mk);
    if (orange) cls(l, "burner-orange", 1);
    gtk_widget_set_margin_top(l, 8);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 2);
}

/* the confirmation dialog of a change: every item's warning; the OK button only when every typed number matches, every
   box is ticked and, while LACT runs, "Test anyway" is ticked (and allowed). 1 = confirmed, *override = Test anyway */
typedef struct { GtkWidget *ok; GPtrArray *need; const bw_list *l; GtkWidget *lact; } confirm_t;

static void confirm_check(GtkWidget *w, gpointer d)
{
    confirm_t *c = d;
    guint i;
    int good = !c->l->lact_running || (c->l->lact_allowed && c->lact && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c->lact)));
    (void)w;
    for (i = 0; i < c->need->len; i++) {
        GtkWidget *x = g_ptr_array_index(c->need, i);
        if (GTK_IS_ENTRY(x)) { if (!bw_typed_ok(g_object_get_data(G_OBJECT(x), "item"), gtk_entry_get_text(GTK_ENTRY(x)))) good = 0; }
        else if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(x))) good = 0;
    }
    gtk_widget_set_sensitive(c->ok, good);
}

static int confirm(bgui *G, const char *title, const bw_list *l, const char *lead, int *override)
{
    GtkWidget *ok = NULL, *d, *box;
    confirm_t c;
    char *lab;
    int i, r;
    lab = g_strdup_printf("_%s", l->apply);
    d = dlg_new(G, title, lab, &ok);
    g_free(lab);
    box = dlg_box_s(d, l->n >= 2);
    memset(&c, 0, sizeof c);
    c.ok = ok;
    c.l = l;
    c.need = g_ptr_array_new();
    if (lead && *lead) add_text(box, lead, 0);
    for (i = 0; i < l->n; i++) {
        const bw_item *it = &l->it[i];
        heading(box, it->title, it->danger, 1);
        if (it->sub[0]) gtk_box_pack_start(GTK_BOX(box), dlbl(it->sub), FALSE, FALSE, 0);
        add_text(box, it->body, 0);
        if (it->foot[0]) { GtkWidget *f = dlbl(it->foot); cls(f, "dim-label", 1); gtk_widget_set_margin_top(f, 4); gtk_box_pack_start(GTK_BOX(box), f, FALSE, FALSE, 0); }
        if (it->tick[0]) {
            GtkWidget *t = gtk_check_button_new_with_label(it->tick);
            g_signal_connect(t, "toggled", G_CALLBACK(confirm_check), &c);
            g_ptr_array_add(c.need, t);
            gtk_box_pack_start(GTK_BOX(box), t, FALSE, FALSE, 4);
        }
        if (it->typed[0]) {
            GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *e = gtk_entry_new(), *q = lbl(it->typed_ask, 0, 1);
            cls(q, "burner-orange", 1);
            gtk_entry_set_width_chars(GTK_ENTRY(e), 8);
            gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);   /* Enter = the default = Cancel */
            g_object_set_data(G_OBJECT(e), "item", (gpointer)it);
            g_signal_connect(e, "changed", G_CALLBACK(confirm_check), &c);
            g_ptr_array_add(c.need, e);
            gtk_box_pack_start(GTK_BOX(row), q, FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(row), e, FALSE, FALSE, 0);
            gtk_widget_set_margin_top(row, 6);
            gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
        }
    }
    if (l->lact_running) {
        heading(box, "LACT is running", 1, 0);
        add_text(box, l->lact, 0);
        if (l->lact_allowed) {
            c.lact = gtk_check_button_new_with_mnemonic("_Test anyway (this change only; LACT puts its own values back)");
            g_signal_connect(c.lact, "toggled", G_CALLBACK(confirm_check), &c);
            gtk_box_pack_start(GTK_BOX(box), c.lact, FALSE, FALSE, 4);
        }
    }
    confirm_check(NULL, &c);
    r = dlg_run(G, d);
    if (override) *override = 0;
    g_ptr_array_free(c.need, TRUE);
    /* (the widgets are gone; c.lact's state was read by confirm_check into the OK button's sensitivity) */
    if (r == GTK_RESPONSE_OK && override) *override = l->lact_running;
    return r == GTK_RESPONSE_OK;
}

static void info(bgui *G, const char *title, const char *head, const char *text, const char *small, int orange)
{
    GtkWidget *d = dlg_new(G, title, NULL, NULL), *box = dlg_box(d);
    heading(box, head, orange, 1);
    if (text && *text) add_text(box, text, 0);
    if (small && *small) {
        GtkWidget *l = dlbl(small);
        cls(l, "dim-label", 1);
        gtk_widget_set_margin_top(l, 8);
        gtk_label_set_selectable(GTK_LABEL(l), TRUE);
        gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    }
    dlg_run(G, d);
}

/* ------------------------------------------------------------------ the agreement (Unlock GPU tuning...) */
typedef struct { GtkWidget *d, *ok, *tick, *entry, *hint; } unlock_t;
static void unlock_check(GtkWidget *w, gpointer d)
{
    unlock_t *u = d;
    (void)w;
    gtk_widget_set_sensitive(u->ok, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->tick)) &&
                                    !strcmp(gtk_entry_get_text(GTK_ENTRY(u->entry)), BURNER_AGREEMENT_WORDS));
}

/* (RTM, the owner's test: Enter in the I ACCEPT field closed the dialog through its default, Cancel, without a word) Enter
   in the field unlocks when the tick and the words are right; otherwise it only says what is missing and never cancels
   (as the expert pages' dialog, gpu_tune_expert_gui.c en_activate). The words must match exactly, capital letters too */
static void unlock_activate(GtkEntry *e, gpointer d)
{
    unlock_t *u = d;
    (void)e;
    if (gtk_widget_is_sensitive(u->ok)) gtk_dialog_response(GTK_DIALOG(u->d), GTK_RESPONSE_OK);
    else {
        gtk_label_set_text(GTK_LABEL(u->hint), "Not yet: tick the box above and type " BURNER_AGREEMENT_WORDS " exactly (capital letters), "
                                               "then press Enter or Unlock GPU tuning.");
        gtk_widget_show(u->hint);
        if (g_tlog) { fprintf(g_tlog, "unlock: Enter in the field - not yet (nothing cancelled)\n"); fflush(g_tlog); }
    }
}

/* 3.0, owner F4: the services of the programs that conflict with SRS's GPU service switched off - ONE "pkexec systemctl
   disable --now -- UNITS" (as root: systemctl itself; full paths, no shell), the main loop turning meanwhile (the tuning
   session's heartbeat); then the result per unit in plain words. lead: what to say first ("" = nothing). Never more than
   disable and stop: no file of those programs is removed */
static void conflicts_switch_off(bgui *G, const gtune_conflicts *c, const char *title, const char *lead)
{
    const char *argv[GTC_MAXUNIT + 8];
    char why[300], res[1800], all[2200], *so = NULL, *se = NULL;
    int st = 0, ran, rc, i;
    if (gtune_switch_off_argv(c, argv, (int)(sizeof argv / sizeof argv[0]), why, sizeof why)) {
        snprintf(all, sizeof all, "%s%sNot switched off: %s.", lead, lead[0] ? " " : "", why);
        info(G, title, "The programs could not be switched off", all, NULL, 1);
        return;
    }
    if (g_tlog) {
        fprintf(g_tlog, "switch-off: argv");
        for (i = 0; argv[i]; i++) fprintf(g_tlog, " %s", argv[i]);
        fprintf(g_tlog, "\n");
        fflush(g_tlog);
    }
    page_hold(G);
    ran = srs_spawn_pumped((char **)argv, 0, &so, &se, &st, NULL);
    rc = gtune_switch_off_result(c, ran, st, se, res, sizeof res);
    g_free(so);
    g_free(se);
    if (g_tlog) { fprintf(g_tlog, "switch-off: result %d\n", rc); fflush(g_tlog); }
    snprintf(all, sizeof all, "%s%s%s", lead, lead[0] ? "\n\n" : "", res);
    if (!G->dead)
        info(G, title, rc == 0 ? "The programs are switched off" : rc == 2 ? "Not changed: the administrator password was not given" :
             "Not every program could be switched off", all, NULL, rc != 0);
    page_release(G);
}

/* the page's Switch them off... button: the same step on its own, after a question (Cancel is the default) */
static void on_conflicts_off(GtkButton *b, gpointer d)
{
    bgui *G = d;
    gtune_conflicts c;
    char t[2400];
    GtkWidget *ok = NULL, *dl;
    (void)b;
    if (!gtune_agreement_get(NULL, 0)) { if (!G->dead) refresh(G); return; }   /* (L5: only after the agreement; the button is hidden before) */
    gtune_conflicts_read(G->st, &c);
    if (!c.nunit) { if (!G->dead) refresh(G); return; }
    dl = dlg_new(G, "Switch them off", "_Switch them off", &ok);
    heading(dlg_box(dl), "Switch off the programs that conflict with GPU tuning?", 1, 1);
    gtune_conflicts_text(&c, t, sizeof t);
    add_text(dlg_box(dl), t, 0);
    add_text(dlg_box(dl), "This asks for the administrator password once.", 0);
    if (dlg_run(G, dl) == GTK_RESPONSE_OK) conflicts_switch_off(G, &c, "Switch them off", "");
    if (!G->dead) refresh(G);
}

static void on_unlock(GtkButton *b, gpointer d)
{
    bgui *G = d;
    GtkWidget *ok = NULL, *dl = dlg_new(G, "Unlock GPU tuning", "_Unlock GPU tuning", &ok), *box = dlg_box(dl), *row;
    unlock_t u;
    gtune_conflicts confl;
    const char *head, *t;
    char ctext[2400];
    int i;
    (void)b;
    heading(box, BURNER_AGREEMENT_TITLE, 1, 1);
    for (i = 0; (t = gtune_agreement_par(i, &head)); i++) {
        GtkWidget *l = dlbl(NULL);
        char *mk = head[0] ? g_markup_printf_escaped("<b>%s</b> %s", head, t) : g_markup_printf_escaped("%s", t);
        gtk_label_set_markup(GTK_LABEL(l), mk);
        g_free(mk);
        gtk_widget_set_margin_top(l, 6);
        gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    }
    gtune_conflicts_read(G->st, &confl);   /* (3.0, owner F4) the programs SRS needs switched off, above the tick box */
    gtune_conflicts_text(&confl, ctext, sizeof ctext);
    if (ctext[0]) {
        GtkWidget *cl = dlbl(NULL);
        cls(cl, "burner-section", 1);
        gtk_label_set_text(GTK_LABEL(cl), "Programs that conflict with GPU tuning");
        gtk_widget_set_margin_top(cl, 10);
        gtk_box_pack_start(GTK_BOX(box), cl, FALSE, FALSE, 0);
        add_text(box, ctext, 0);
    }
    u.d = dl;
    u.ok = ok;
    u.tick = gtk_check_button_new_with_mnemonic("I have _read this and I accept the risk.");
    u.entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(u.entry), 12);
    gtk_entry_set_activates_default(GTK_ENTRY(u.entry), FALSE);   /* its own Enter: unlock_activate */
    gtk_widget_set_margin_top(u.tick, 10);
    gtk_box_pack_start(GTK_BOX(box), u.tick, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), lbl("Type " BURNER_AGREEMENT_WORDS " (in capital letters) to unlock:", 0, 0), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), u.entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 4);
    u.hint = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(u.hint), 0);
    gtk_label_set_line_wrap(GTK_LABEL(u.hint), TRUE);
    gtk_widget_set_no_show_all(u.hint, TRUE);   /* (shown only by unlock_activate: gtd_run shows the rest of the dialog) */
    gtk_box_pack_start(GTK_BOX(box), u.hint, FALSE, FALSE, 0);
    g_signal_connect(u.tick, "toggled", G_CALLBACK(unlock_check), &u);
    g_signal_connect(u.entry, "changed", G_CALLBACK(unlock_check), &u);
    g_signal_connect(u.entry, "activate", G_CALLBACK(unlock_activate), &u);
    unlock_check(NULL, &u);
    if (dlg_run(G, dl) == GTK_RESPONSE_OK) {
        if (gtune_agreement_set()) info(G, "Unlock GPU tuning", "The agreement could not be saved", "SRS could not write its settings file (SRSDEF.ini). GPU tuning stays locked.", NULL, 1);
        /* (3.0, owner F4) only after the tick and I ACCEPT: the conflicting services off, in one call. The agreement stays saved
           whatever that call gives */
        else if (confl.nunit && !G->dead) conflicts_switch_off(G, &confl, "Unlock GPU tuning", "The agreement is saved.");
    }
    if (!G->dead) refresh(G);
}

/* ------------------------------------------------------------------ owner F1: Limits and LACT... */
/* the administrator's limits of srs-burnerd from the window: the same srs-burnerd --set-limit NAME=VALUE (one call per changed
   limit, an argv, never a shell) through pkexec - the administrator types the password in the system's own prompt; nothing
   is cached and limits.conf is never written by the window. Past a default (bp_limit_loosens): the service's own strong
   warning (bp_limit_warning, the one text) and the typed I ACCEPT (exact, Enter as in the agreement), then
   --i-accept-the-risk; stricter or back to the default: a normal confirmation. Run as root, the window runs srs-burnerd
   itself (same argv without pkexec). Tests: SRS_TESTING=1, a test root and SRS_TEST_PKEXEC (an absolute path) for pkexec */
static int limits_pkexec_test(void)
{
    const char *t = getenv("SRS_TESTING"), *pk = getenv("SRS_TEST_PKEXEC");
    return t && !strcmp(t, "1") && pk && pk[0] == '/' && gtd_test_hooks_ok(1);
}
/* the pkexec to use: NULL = none (the window runs as root); "" = none found */
static const char *limits_pkexec(void)
{
    if (limits_pkexec_test()) return getenv("SRS_TEST_PKEXEC");
    if (getenv("SRS_TESTING")) return "";   /* (second Fable check L3, as F4: a test never runs the real pkexec - none found) */
    if (geteuid() == 0) return NULL;
    if (!access("/usr/bin/pkexec", X_OK)) return "/usr/bin/pkexec";
    if (!access("/bin/pkexec", X_OK)) return "/bin/pkexec";
    return "";
}

typedef struct { GtkWidget *d, *ok, *tick, *entry, *hint; } limtype_t;
static void limtype_check(GtkWidget *w, gpointer d)
{
    limtype_t *u = d;
    (void)w;
    gtk_widget_set_sensitive(u->ok, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->tick)) &&
                                    !strcmp(gtk_entry_get_text(GTK_ENTRY(u->entry)), BURNER_AGREEMENT_WORDS));
}
static void limtype_activate(GtkEntry *e, gpointer d)   /* Enter in the field: as in the agreement (U1) - never a cancel */
{
    limtype_t *u = d;
    (void)e;
    if (gtk_widget_is_sensitive(u->ok)) gtk_dialog_response(GTK_DIALOG(u->d), GTK_RESPONSE_OK);
    else {
        gtk_label_set_text(GTK_LABEL(u->hint), "Not yet: tick the box above and type " BURNER_AGREEMENT_WORDS " exactly (capital letters), "
                                               "then press Enter or Change the limits.");
        gtk_widget_show(u->hint);
        if (g_tlog) { fprintf(g_tlog, "limits: Enter in the field - not yet (nothing cancelled)\n"); fflush(g_tlog); }
    }
}

/* (dlg_run destroys the dialog when it ends: the values are kept as they change) */
typedef struct { GtkSpinButton *spin; int dflt, *val; } limdef_t;
static void lim_default(GtkButton *b, gpointer d) { limdef_t *x = d; (void)b; gtk_spin_button_set_value(x->spin, x->dflt); }
static void lim_spun(GtkSpinButton *s, gpointer d) { limdef_t *x = d; *x->val = gtk_spin_button_get_value_as_int(s); }
static void lim_ticked(GtkToggleButton *t, gpointer d) { *(int *)d = gtk_toggle_button_get_active(t) ? 1 : 0; }

static GtkWidget *lim_row(GtkWidget *box, const char *title, int lo, int hi, int now, limdef_t *def, int dflt, int *val)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *sp = gtk_spin_button_new_with_range(lo, hi, 5), *b;
    char t[40];
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(sp), now);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(sp), TRUE);
    gtk_box_pack_start(GTK_BOX(row), lbl(title, 0, 0), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), sp, FALSE, FALSE, 0);
    def->spin = GTK_SPIN_BUTTON(sp);
    def->dflt = dflt;
    def->val = val;
    *val = now;
    g_signal_connect(sp, "value-changed", G_CALLBACK(lim_spun), def);
    snprintf(t, sizeof t, "_Default (%+d)", dflt);
    b = gtk_button_new_with_mnemonic(t);
    g_signal_connect(b, "clicked", G_CALLBACK(lim_default), def);
    gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 4);
    return sp;
}

static void on_limits(GtkButton *b, gpointer d)
{
    bgui *G = d;
    GtkWidget *ok = NULL, *dl, *box, *tk;
    bp_limits L;
    limdef_t df, dc;
    char why[400], t[1200], res[3000] = "";
    const char *from = "the defaults", *pk, *prog;
    int locked, want[BP_LIM_N], now[BP_LIM_N], changed = 0, loosen = 0, i, r, failed = 0, stop = 0;
    GString *list;
    (void)b;
    if (!G->st || G->dead) return;
    locked = gtune_limits_now(G->st, G->idx, &L, why, sizeof why, &from);
    now[BP_LIM_FLOOR] = L.floor_mv; now[BP_LIM_CEILING] = L.ceiling_mhz; now[BP_LIM_LACT] = L.allow_lact_override ? 1 : 0;
    dl = dlg_new(G, "Limits and LACT", "_Next...", &ok);
    box = dlg_box(dl);
    heading(box, "SRS's GPU service: its limits, and Test anyway while LACT runs", 0, 1);
    if (locked) snprintf(t, sizeof t, "The limits cannot be used now: %s. Until that is put right, the service refuses every change. A limit "
                                       "set here writes a new limits file (the others go back to their defaults).", why);
    else snprintf(t, sizeof t, "Now (from %s): undervolt floor %d mV (%s), core clock ceiling %+d MHz (%s), Test anyway while LACT runs: %s.",
                  from, L.floor_mv, L.floor_source, L.ceiling_mhz, L.ceiling_source, L.allow_lact_override ? "allowed" : "not allowed (default)");
    add_text(box, t, 0);
    snprintf(t, sizeof t, "The service never writes past these limits, and a search never goes past them. Defaults: floor %d mV, ceiling "
                          "%+d MHz, Test anyway not allowed. Each change asks for the administrator password (the system's own prompt). "
                          "Moving a limit past its default shows a strong warning first and asks you to type " BURNER_AGREEMENT_WORDS ".",
             BP_DEFAULT_FLOOR_MV, BP_DEFAULT_CEILING_MHZ);
    add_text(box, t, 0);
    lim_row(box, "Undervolt floor (mV, the deepest voltage offset):", BP_LOWEST_FLOOR_MV, 0, L.floor_mv, &df, BP_DEFAULT_FLOOR_MV, &want[BP_LIM_FLOOR]);
    lim_row(box, "Core clock ceiling (MHz, the highest clock offset):", 0, BP_HIGHEST_CEILING_MHZ, L.ceiling_mhz, &dc, BP_DEFAULT_CEILING_MHZ,
            &want[BP_LIM_CEILING]);
    tk = gtk_check_button_new_with_mnemonic("_Allow testing while LACT runs (Test anyway)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(tk), L.allow_lact_override != 0);
    want[BP_LIM_LACT] = L.allow_lact_override ? 1 : 0;
    g_signal_connect(tk, "toggled", G_CALLBACK(lim_ticked), &want[BP_LIM_LACT]);
    gtk_box_pack_start(GTK_BOX(box), tk, FALSE, FALSE, 4);
    if (dlg_run(G, dl) != GTK_RESPONSE_OK || G->dead) { if (!G->dead) refresh(G); return; }   /* (dlg_run has destroyed it) */
    list = g_string_new("");
    /* a limits file that cannot be used: the floor is always sent (srs-burnerd then writes a new file; the other limits
       go back to their defaults and are sent too when they differ from them) */
    if (locked) { now[BP_LIM_FLOOR] = BP_DEFAULT_FLOOR_MV; now[BP_LIM_CEILING] = BP_DEFAULT_CEILING_MHZ; now[BP_LIM_LACT] = 0; changed = 1 << BP_LIM_FLOOR; }
    for (i = 0; i < BP_LIM_N; i++) {
        if (want[i] != now[i]) changed |= 1 << i;
        if (!(changed & (1 << i))) continue;
        if (bp_limit_loosens(i, want[i])) loosen = 1;
        if (i == BP_LIM_LACT) g_string_append_printf(list, "- Test anyway while LACT runs: %s\n", want[i] ? "allowed" : "not allowed");
        else g_string_append_printf(list, "- %s: %+d %s%s\n", i == BP_LIM_FLOOR ? "undervolt floor" : "core clock ceiling", want[i],
                                    i == BP_LIM_FLOOR ? "mV" : "MHz", bp_limit_loosens(i, want[i]) ? " (past its default)" : "");
    }
    if (!changed) {
        info(G, "Limits and LACT", "Nothing changed", "Every limit is as it was, so nothing was sent.", NULL, 0);
        g_string_free(list, TRUE);
        if (!G->dead) refresh(G);
        return;
    }
    prog = G->st->svc.program;
    if (loosen) {   /* past a default: the strong warning of srs-burnerd --set-limit itself, then the typed words */
        limtype_t u;
        GtkWidget *row;
        dl = dlg_new(G, "Limits and LACT", "_Change the limits", &ok);
        box = dlg_box_s(dl, 1);
        heading(box, "You are removing a safety limit", 1, 1);
        add_text(box, list->str, 0);
        for (i = 0; i < BP_LIM_N; i++) if ((changed & (1 << i)) && bp_limit_loosens(i, want[i])) {
            char w[1600];
            GtkWidget *l;
            bp_limit_warning(w, sizeof w, i, want[i], prog);
            l = dlbl(w);
            gtk_label_set_selectable(GTK_LABEL(l), TRUE);
            gtk_widget_set_margin_top(l, 8);
            gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
        }
        u.d = dl;
        u.ok = ok;
        u.tick = gtk_check_button_new_with_mnemonic("I have _read this and I accept the risk.");
        u.entry = gtk_entry_new();
        gtk_entry_set_width_chars(GTK_ENTRY(u.entry), 12);
        gtk_entry_set_activates_default(GTK_ENTRY(u.entry), FALSE);   /* its own Enter: limtype_activate */
        gtk_widget_set_margin_top(u.tick, 10);
        gtk_box_pack_start(GTK_BOX(box), u.tick, FALSE, FALSE, 0);
        row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_box_pack_start(GTK_BOX(row), lbl("Type " BURNER_AGREEMENT_WORDS " (in capital letters) to change the limits:", 0, 0), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), u.entry, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 4);
        u.hint = gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(u.hint), 0);
        gtk_label_set_line_wrap(GTK_LABEL(u.hint), TRUE);
        gtk_widget_set_no_show_all(u.hint, TRUE);
        gtk_box_pack_start(GTK_BOX(box), u.hint, FALSE, FALSE, 0);
        g_signal_connect(u.tick, "toggled", G_CALLBACK(limtype_check), &u);
        g_signal_connect(u.entry, "changed", G_CALLBACK(limtype_check), &u);
        g_signal_connect(u.entry, "activate", G_CALLBACK(limtype_activate), &u);
        limtype_check(NULL, &u);
        r = dlg_run(G, dl);
    } else {        /* stricter, or back to the default: a normal confirmation */
        dl = dlg_new(G, "Limits and LACT", "_Change the limits", &ok);
        box = dlg_box(dl);
        heading(box, "Change these limits?", 0, 1);
        add_text(box, list->str, 0);
        add_text(box, "None of them goes past its default. The system then asks for the administrator password.", 0);
        r = dlg_run(G, dl);
    }
    g_string_free(list, TRUE);
    if (r != GTK_RESPONSE_OK || G->dead) { if (!G->dead) refresh(G); return; }
    pk = limits_pkexec();
    if (pk && !*pk) {
        info(G, "Limits and LACT", "Nothing changed", "pkexec (polkit) is not installed, so SRS cannot ask for the administrator password. In a "
             "terminal: sudo /usr/lib/srs/srs-burnerd --set-limit NAME=VALUE", NULL, 1);
        if (!G->dead) refresh(G);
        return;
    }
    page_hold(G);   /* the password prompt takes a while: the page stays (and its heartbeat goes on) */
    for (i = 0; i < BP_LIM_N; i++) {
        const char *argv[8];
        char spec[48], line[800], *so = NULL, *se = NULL;
        int ws = -1, ex, n;
        size_t l = strlen(res);
        if (!(changed & (1 << i))) continue;
        if (stop) { snprintf(res + l, sizeof res - l, "%s: not tried (the password was not given above)\n", bp_limit_names[i]); continue; }
        n = gtune_limit_argv(pk, prog, i, want[i], 1, spec, sizeof spec, argv, 8);
        if (n < 0) { snprintf(res + l, sizeof res - l, "%s: not sent (a value outside srs-burnerd's bounds)\n", bp_limit_names[i]); failed = 1; continue; }
        if (g_tlog) {
            int k;
            fprintf(g_tlog, "limits: run");
            for (k = 0; argv[k]; k++) fprintf(g_tlog, " %s", argv[k]);
            fprintf(g_tlog, "\n");
            fflush(g_tlog);
        }
        ex = srs_spawn_pumped((char **)argv, 0, &so, &se, &ws, NULL) ? (WIFEXITED(ws) ? WEXITSTATUS(ws) : 128) : -1;
        if (gtune_limit_result(ex, pk != NULL, so, se, line, sizeof line)) failed = 1;
        if (pk && (ex == 126 || ex == 127)) stop = 1;
        snprintf(res + l, sizeof res - l, "%s: %s\n", spec, line);
        g_free(so);
        g_free(se);
        if (G->dead) break;
    }
    if (g_tlog) { fprintf(g_tlog, "limits: result %s", res); fflush(g_tlog); }
    if (!G->dead) info(G, "Limits and LACT", failed ? "Not every limit was changed" : "The limits were changed", res,
                       "srs-burnerd uses new limits from its next request. To see them: sysreport-search burner status, or the Limits box.", failed);
    page_release(G);
    if (!G->dead) refresh(G);
}

/* ------------------------------------------------------------------ the change: a worker thread, then the answer */
typedef struct {
    bgui *G;
    gtune_status *st;
    int idx, lact;
    bp_want w;
    gtune_result r;
    int rc;
    char out[2000];
    gtune_session sess;       /* the window's session (begun here before its first change) */
    int began;                /* the session was begun by this job */
    int no_return_ok;         /* the user typed NO RETURN: the session may be begun without an automatic return */
    int fan;                  /* 3.0: a fan change (GTF_CURVE / GTF_ZERO / GTF_AUTO), -1 = none */
    bf_pt pts[BF_MAX_PTS];
    int np, full_c, zero_on, zero_stop;
} job;

static gboolean job_done(gpointer p)
{
    job *j = p;
    bgui *G = j->G;
    char a[200];
    G->busy = 0;
    if (j->began) {   /* the session this change began is the window's from now on */
        G->S = j->sess;
        G->ended[0] = 0;
        session_keep(G);
        if (!G->hb && !G->dead) G->hb = g_timeout_add_seconds(BS_HEARTBEAT_S, hb_tick, G);
    }
    if (!j->lact && j->sess.open && j->rc == 1 && (!strcmp(j->r.code, "no-session") || !strcmp(j->r.code, "session-returning"))) {
        G->S.open = 0;   /* the service had ended it meanwhile */
        session_keep(G);
        snprintf(G->ended, sizeof G->ended, "SRS's GPU service ended this window's tuning session: %s", j->r.error);
    }
    if (G->dead) {   /* the page was closed while the change ran: its session ends now, keeping the card as it is */
        if (G->S.open) { gtune_session_end(j->st, &G->S, 0); session_keep(G); }
        g_free(j->st); g_free(j); maybe_free(G); return G_SOURCE_REMOVE;
    }
    gtk_label_set_text(GTK_LABEL(G->msg), "");
    if (j->lact) {
        info(G, "Go back to LACT's settings", j->rc ? "LACT's command did not work" : "LACT applied its settings again", j->out, NULL, j->rc != 0);
    } else if (!j->rc && j->fan >= 0) {   /* 3.0: the fan */
        gtune_fan f;
        char w[400], *t;
        gtune_fan_read(j->st, j->idx, &f);
        gtune_fan_words(&f, w, sizeof w);
        gtk_label_set_text(GTK_LABEL(G->msg), "Last change: done (the fan).");
        t = g_strdup_printf("The card's fan now: %s.\n\nTo undo: \"Fans back to automatic\" or \"Go back to factory settings\".", w);
        info(G, "Done", j->fan == GTF_CURVE ? "The fan curve was set" : j->fan == GTF_ZERO ? "Zero RPM was set" : "The fans are back on automatic", t,
             j->r.note[0] ? j->r.note : NULL, 0);
        g_free(t);
    } else if (!j->rc) {
        int *v = j->r.after;
        char p[4][40];
        gtk_label_set_text(GTK_LABEL(G->msg), "Last change: done.");
        fmt(p[0], sizeof p[0], v[GTV_VO], "mV", 1);
        fmt(p[1], sizeof p[1], v[GTV_SCLK], "MHz", 1);
        fmt(p[2], sizeof p[2], v[GTV_MCLK], "MHz", 0);
        fmt(p[3], sizeof p[3], v[GTV_POWER], "W", 0);
        tool_outcome("%s: the card reads now voltage offset %s, core clock offset %s, memory clock %s, power limit %s",
                     j->w.reset ? "back at factory settings" : j->r.changed ? "the change was made" : "nothing needed changing", p[0], p[1], p[2], p[3]);
        {
            char *t = g_strdup_printf("The card reads now: voltage offset %s, core clock offset %s, memory clock %s, power limit %s.\n\n"
                                      "To undo: \"Go back to how it was\" or \"Go back to factory settings\".", p[0], p[1], p[2], p[3]);
            info(G, "Done", j->w.reset ? "Back at factory settings" : j->r.changed ? "The change was made" : "Nothing needed changing", t,
                 j->r.note[0] ? j->r.note : NULL, 0);
            g_free(t);
        }
    } else {
        char *t = g_strdup_printf("%s", j->fan >= 0 && !strcmp(j->r.code, "no-auto-return") ?
                                  "SRS does not change the fan now: the card's table holds a value outside SRS's limits (for example an undervolt "
                                  "below the floor that another program set), so SRS's GPU service could not put the card back by itself, and "
                                  "a fan change is committed with that whole table. Go back to factory settings first." :
                                  j->r.words[0] ? j->r.words : "The GPU service did not make the change.");
        char *s = j->r.error[0] ? g_strdup_printf("The service said: %s", j->r.error) : NULL;
        snprintf(a, sizeof a, "Last change: not made (%s).", j->r.code);
        gtk_label_set_text(GTK_LABEL(G->msg), a);
        if (j->fan < 0) tool_outcome("%s (%s): %s", j->r.unknown ? "not known whether the card changed" : j->rc == 2 ? "nothing was sent" : "the change was not made",
                                     j->r.code, t);
        info(G, "The change was not made", j->r.unknown ? "Not known whether the card changed" : j->rc == 2 ? "Nothing was sent" :
             "The GPU service did not make the change", t, s, 1);
        g_free(t);
        g_free(s);
    }
    g_free(j->st);
    g_free(j);
    if (!G->dead) refresh_later(G);   /* (a dialog of the page open meanwhile, e.g. the read-only curve: after it - M13) */
    return G_SOURCE_REMOVE;
}

static gpointer job_run(gpointer p)
{
    job *j = p;
    if (j->lact) j->rc = gtune_lact_reapply(j->st, j->out, sizeof j->out);
    else {
        /* 3.0 phase 5: every change of the window belongs to its tuning session, begun before the first one. If the window
           dies, SRS's GPU service puts the values the card had then back by itself. No session = nothing is sent */
        if (!j->sess.open) {
            int b = gtune_session_begin(j->st, j->idx, &j->sess, j->w.override_lact, j->no_return_ok);
            if (b) {
                memset(&j->r, 0, sizeof j->r);
                snprintf(j->r.code, sizeof j->r.code, "%s", j->sess.code[0] ? j->sess.code : "no-service");
                snprintf(j->r.error, sizeof j->r.error, "the tuning session could not be begun: %s", j->sess.msg);
                snprintf(j->r.words, sizeof j->r.words, "%s", bw_refusal_words(j->r.code));
                j->rc = 2;
                g_idle_add(job_done, j);
                return NULL;
            }
            j->began = 1;
        }
        if (j->fan >= 0) j->rc = gtune_fan_send(j->st, j->idx, j->fan, j->pts, j->np, j->full_c, j->zero_on, j->zero_stop, j->sess.token, &j->r);
        else j->rc = gtune_send(j->st, j->idx, &j->w, j->sess.token, &j->r);
    }
    g_idle_add(job_done, j);
    return NULL;
}

/* the heartbeat of the window's tuning session (every 5 s): when the service has ended the session (no heartbeat came
   in time, or it put the start values back), the page says so and the next change begins a new one */
static gboolean hb_tick(gpointer d)
{
    bgui *G = d;
    if (G->dead || !G->S.open || !G->st) { G->hb = 0; return G_SOURCE_REMOVE; }
    if (gtune_session_heartbeat(G->st, &G->S)) {
        snprintf(G->ended, sizeof G->ended, "SRS's GPU service ended this window's tuning session: %s", G->S.msg);
        G->hb = 0;
        refresh_later(G);   /* (not under an open dialog: M13) */
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

/* the session open at the program's normal end is ended with "keep" (the card keeps what was applied). A crash or a kill
   does not run this: then the service puts the start values back after the quiet wait */
static gtune_session g_exit_sess;
static char g_exit_sock[108];
static void end_at_exit(void)
{
    gtune_status *st;
    if (!g_exit_sess.open || !(st = calloc(1, sizeof *st))) return;
    st->svc.state = GSD_RUNNING;
    snprintf(st->svc.socket, sizeof st->svc.socket, "%s", g_exit_sock);
    gtune_session_end(st, &g_exit_sess, 0);
    free(st);
}

static void session_keep(bgui *G)
{
    static int registered;
    g_exit_sess = G->S;
    if (G->st) snprintf(g_exit_sock, sizeof g_exit_sock, "%s", G->st->svc.socket);
    if (!registered) { registered = 1; atexit(end_at_exit); }
}

static void start_job(bgui *G, const bp_want *w, int lact, int no_return_ok)
{
    job *j = g_new0(job, 1);
    GThread *t;
    j->fan = -1;
    j->G = G;
    j->no_return_ok = no_return_ok;
    j->sess = G->S;
    j->st = g_malloc(sizeof *G->st);
    memcpy(j->st, G->st, sizeof *G->st);
    j->idx = G->idx;
    j->lact = lact;
    if (w) j->w = *w;
    G->busy = 1;
    gtk_label_set_text(GTK_LABEL(G->msg), lact ? "Running LACT's command..." : "Sending the change to SRS's GPU service...");
    gtk_widget_set_sensitive(G->tune, FALSE);
    t = g_thread_new("srs-burner-change", job_run, j);
    g_thread_unref(t);
}

/* ------------------------------------------------------------------ 3.0: the fan */
static void start_fan_job(bgui *G, int kind, const bf_pt *p, int np, int full, int zero_on, int zero_stop)
{
    job *j = g_new0(job, 1);
    GThread *t;
    j->G = G;
    j->fan = kind;
    if (p && np > 0) memcpy(j->pts, p, (size_t)np * sizeof *p);
    j->np = np;
    j->full_c = full;
    j->zero_on = zero_on;
    j->zero_stop = zero_stop;
    j->sess = G->S;
    j->st = g_malloc(sizeof *G->st);
    memcpy(j->st, G->st, sizeof *G->st);
    j->idx = G->idx;
    G->busy = 1;
    gtk_label_set_text(GTK_LABEL(G->msg), "Sending the fan change to SRS's GPU service...");
    gtk_widget_set_sensitive(G->tune, FALSE);
    t = g_thread_new("srs-burner-fan", job_run, j);
    g_thread_unref(t);
}

/* the fan's warning paragraphs into a dialog (the first one large and orange) */
static void fan_warning(GtkWidget *box, int kind)
{
    const char *head, *t;
    int i;
    for (i = 0; (t = bw_fan_par(kind, i, &head)); i++) {
        heading(box, head, i == 0, i == 0);
        add_text(box, t, 0);
    }
}

/* the dialog opens at the top of its warning (GTK scrolls to the first field that takes the focus) */
static gboolean scroll_top(gpointer d)
{
    GtkWidget *sw = d;
    if (GTK_IS_SCROLLED_WINDOW(sw)) gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sw)), 0);
    g_object_unref(sw);
    return G_SOURCE_REMOVE;
}

typedef struct { bgui *G; GtkWidget *ok, *t[BF_MAX_PTS], *s[BF_MAX_PTS], *check, *typed, *ask; int n; } fancurve_t;
static void fan_pts(fancurve_t *c, bf_pt *p)
{
    int i;
    for (i = 0; i < c->n; i++) {
        p[i].t_c = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(c->t[i]));
        p[i].pct = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(c->s[i]));
    }
}
static void fan_check(GtkWidget *w, gpointer d)
{
    fancurve_t *c = d;
    bf_pt p[BF_MAX_PTS];
    char why[400], want[16], *m;
    int ok, full;
    (void)w;
    fan_pts(c, p);
    ok = !bf_check_curve(&c->G->fan.curve, p, c->n, why, sizeof why);
    full = bf_full_c(p, c->n);
    want[0] = 0;
    if (ok) {
        snprintf(want, sizeof want, "%d", full);
        m = g_strdup_printf("Type %d (the temperature from which the curve asks for full speed) to confirm:", full);
        gtk_label_set_text(GTK_LABEL(c->ask), m);
        g_free(m);
        m = g_strdup_printf("This curve keeps SRS's fan rules. From %d C (hotspot) up the curve asks for full speed (not checked on a real card).", full);
    } else {
        m = g_strdup_printf("SRS does not set this curve: %s.", why);
        gtk_label_set_text(GTK_LABEL(c->ask), "Type the temperature where the curve reaches full speed:");
    }
    gtk_label_set_text(GTK_LABEL(c->check), m);
    cls(c->check, "burner-red", !ok);
    g_free(m);
    gtk_widget_set_sensitive(c->ok, ok && want[0] && !strcmp(gtk_entry_get_text(GTK_ENTRY(c->typed)), want));
}

static void on_fan_curve(GtkButton *b, gpointer d)
{
    bgui *G = d;
    fancurve_t c;
    GtkWidget *dl, *box, *grid, *ok = NULL;
    bf_pt p[BF_MAX_PTS];
    char why[400], w[300];
    int i, np = 0, r;
    (void)b;
    if (G->busy || G->idx < 0) return;
    gtune_fan_read(G->st, G->idx, &G->fan);
    if (!gtune_fan_can(G->st, G->idx, &G->fan, why, sizeof why)) { info(G, "Fan curve", "SRS does not change the fan now", why, NULL, 1); return; }
    if (!gtune_fan_curve_ok(&G->fan, why, sizeof why)) { info(G, "Fan curve", "SRS does not set a fan curve now", why, NULL, 1); return; }
    memset(&c, 0, sizeof c);
    c.G = G;
    c.n = G->fan.curve.n;
    /* start from the card's curve when it keeps SRS's rules, else from SRS's suggestion */
    if (!bf_check_curve(&G->fan.curve, G->fan.curve.p, c.n, why, sizeof why)) memcpy(p, G->fan.curve.p, sizeof p);
    else { bf_suggest(&G->fan.curve, p, &np); if (np != c.n) { info(G, "Fan curve", "No curve keeps SRS's rules on this card", "The driver's range does not leave room for SRS's safe minimum and full speed at 85 C.", NULL, 1); return; } }
    dl = dlg_new(G, "Fan curve", "_Set this fan curve", &ok);
    c.ok = ok;
    box = dlg_box_s(dl, 1);
    fan_warning(box, BW_FAN_CURVE);
    heading(box, "The curve (hotspot temperature : fan speed)", 0, 0);
    bf_points_words(G->fan.curve.p, G->fan.curve.n, w, sizeof w);
    {
        char *t = g_strdup_printf("The card's file shows now: %s. The driver allows %d to %d C and %d to %d %%. SRS's rules: every point at least %d %%, "
                                  "on or above a line from %d %% at %d C to 100 %% at %d C, never slower when hotter, the first point at %d C or lower, the last "
                                  "point 100 %% at %d C or lower.",
                                  w, G->fan.curve.t_lo, G->fan.curve.t_hi, G->fan.curve.s_lo, G->fan.curve.s_hi, BF_MIN_PCT, BF_MIN_PCT, BF_FLOOR_FROM_C,
                                  BF_FULL_C, G->fan.curve.t_lo > BF_FLOOR_FROM_C ? G->fan.curve.t_lo : BF_FLOOR_FROM_C, BF_FULL_C);
        add_text(box, t, 0);
        g_free(t);
    }
    grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_attach(GTK_GRID(grid), lbl("Point", 0, 0), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), lbl("Temperature (C)", 0, 0), 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), lbl("Fan speed (%)", 0, 0), 2, 0, 1, 1);
    for (i = 0; i < c.n; i++) {
        char n[8];
        snprintf(n, sizeof n, "%d", i + 1);
        c.t[i] = gtk_spin_button_new_with_range(G->fan.curve.t_lo, G->fan.curve.t_hi, 1);
        c.s[i] = gtk_spin_button_new_with_range(G->fan.curve.s_lo, G->fan.curve.s_hi, 1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(c.t[i]), p[i].t_c);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(c.s[i]), p[i].pct);
        g_signal_connect(c.t[i], "value-changed", G_CALLBACK(fan_check), &c);
        g_signal_connect(c.s[i], "value-changed", G_CALLBACK(fan_check), &c);
        gtk_grid_attach(GTK_GRID(grid), lbl(n, 0, 0), 0, i + 1, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), c.t[i], 1, i + 1, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), c.s[i], 2, i + 1, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(box), grid, FALSE, FALSE, 6);
    c.check = dlbl("");
    gtk_box_pack_start(GTK_BOX(box), c.check, FALSE, FALSE, 4);
    {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        c.ask = lbl("", 0, 1);
        cls(c.ask, "burner-orange", 1);
        c.typed = gtk_entry_new();
        gtk_entry_set_width_chars(GTK_ENTRY(c.typed), 6);
        gtk_entry_set_activates_default(GTK_ENTRY(c.typed), TRUE);   /* Enter = the default = Cancel */
        g_signal_connect(c.typed, "changed", G_CALLBACK(fan_check), &c);
        gtk_box_pack_start(GTK_BOX(row), c.ask, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), c.typed, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 4);
    }
    fan_check(NULL, &c);
    page_hold(G);   /* the points are read after the dialog closes, then sent: the page and its card stay (M13) */
    {
        char pci[sizeof G->pci];
        int full = 0;
        bf_pt q[BF_MAX_PTS];
        GtkWidget *sw = gtk_widget_get_ancestor(box, GTK_TYPE_SCROLLED_WINDOW);
        snprintf(pci, sizeof pci, "%s", G->st->gpu[G->idx].pci);
        if (sw) g_idle_add(scroll_top, g_object_ref(sw));
        r = gtd_run(&dl, NULL, &g_dlg);   /* (a dialog destroyed with its window: dl is NULL, Cancel) */
        if (r == GTK_RESPONSE_OK) {
            fan_pts(&c, q);
            full = bf_full_c(q, c.n);
        }
        gtd_end(&dl);
        if (r == GTK_RESPONSE_OK && card_still(G, pci) && !bf_check_curve(&G->fan.curve, q, c.n, why, sizeof why) && gtune_fan_curve_ok(&G->fan, why, sizeof why))
            start_fan_job(G, GTF_CURVE, q, c.n, full, 0, BF_NONE);
    }
    page_release(G);
}

typedef struct { GtkWidget *on, *stop, *use_stop; } fanzero_t;
static void on_fan_zero(GtkButton *b, gpointer d)
{
    bgui *G = d;
    GtkWidget *dl, *box, *ok = NULL, *row;
    fanzero_t z;
    char why[400];
    int r, on, stop = BF_NONE;
    (void)b;
    if (G->busy || G->idx < 0) return;
    gtune_fan_read(G->st, G->idx, &G->fan);
    if (!gtune_fan_can(G->st, G->idx, &G->fan, why, sizeof why)) { info(G, "Fans may stop when cool", "SRS does not change the fan now", why, NULL, 1); return; }
    if (G->fan.zero_state != 1) { info(G, "Fans may stop when cool", "This card's driver offers no zero-RPM setting", NULL, NULL, 1); return; }
    dl = dlg_new(G, "Fans may stop when cool", "_Set it", &ok);
    box = dlg_box(dl);
    fan_warning(box, BW_FAN_ZERO);
    z.on = gtk_check_button_new_with_label("Fans may stop when the card is cool (zero RPM)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(z.on), G->fan.zero.v == 1);
    gtk_box_pack_start(GTK_BOX(box), z.on, FALSE, FALSE, 6);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    z.use_stop = gtk_check_button_new_with_label("Set the stop temperature (C):");
    /* RTM review L50: a driver whose lowest stop temperature is above SRS's 50 C allows no stop temperature SRS sets: no spin
       button (its range would be empty), zero RPM cannot be turned on here, off works */
    {
        int no_low = G->fan.stop_state == 1 && G->fan.stop.lo != BF_NONE && G->fan.stop.lo > BF_ZERO_STOP_MAX_C;
        z.stop = no_low ? NULL :
                 gtk_spin_button_new_with_range(G->fan.stop_state == 1 && G->fan.stop.lo != BF_NONE ? G->fan.stop.lo : 30,
                                                G->fan.stop_state == 1 && G->fan.stop.hi != BF_NONE && G->fan.stop.hi < BF_ZERO_STOP_MAX_C ? G->fan.stop.hi : BF_ZERO_STOP_MAX_C, 1);
        if (no_low) {
            char *t = g_strdup_printf("This card's driver allows no zero-RPM stop temperature of %d C or lower (its lowest is %d C), so SRS does not "
                                      "turn zero RPM on: it sets %d C or lower only. Off works.", BF_ZERO_STOP_MAX_C, G->fan.stop.lo, BF_ZERO_STOP_MAX_C);
            GtkWidget *note = lbl(t, 0, 1);
            g_free(t);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(z.on), FALSE);
            gtk_widget_set_sensitive(z.on, FALSE);
            gtk_widget_set_sensitive(z.use_stop, FALSE);
            gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 0);
        }
    }
    if (z.stop && G->fan.stop_state == 1) gtk_spin_button_set_value(GTK_SPIN_BUTTON(z.stop), G->fan.stop.v);
    if (z.stop) gtk_widget_set_tooltip_text(z.stop, "Below it the fans may stop. SRS sets 50 C or lower only, inside the driver's range.");
    gtk_widget_set_sensitive(row, G->fan.stop_state == 1 && z.stop);
    /* 3.0 phase 10 triple check: a card whose own stop temperature is above SRS's 50 C (the spin button cannot show it):
       the box is ticked and shows the highest SRS sets, so that number - not the card's - goes with "on"; said in words */
    if (z.stop && G->fan.stop_state == 1 && G->fan.stop.v != BF_NONE && G->fan.stop.v > BF_ZERO_STOP_MAX_C) {
        char *t = g_strdup_printf("The card's own stop temperature is %d C, above the highest SRS sets (%d C): with zero RPM on, SRS sets the "
                                  "stop temperature below too.", G->fan.stop.v, BF_ZERO_STOP_MAX_C);
        GtkWidget *note = lbl(t, 0, 1);
        g_free(t);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(z.use_stop), TRUE);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(z.stop), BF_ZERO_STOP_MAX_C);
        gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 0);
    } else if (G->fan.stop_state != 1) {
        GtkWidget *note = lbl("This card shows no zero-RPM stop temperature (or it cannot be read), so SRS does not turn zero RPM on: it "
                              "could not tell up to which temperature the fans would stand still. Off works.", 0, 1);
        gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(row), z.use_stop, FALSE, FALSE, 0);
    if (z.stop) gtk_box_pack_start(GTK_BOX(row), z.stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    page_hold(G);   /* the fields are read after the dialog closes, then sent: the page and its card stay (M13) */
    {
        char pci[sizeof G->pci];
        snprintf(pci, sizeof pci, "%s", G->st->gpu[G->idx].pci);
        r = gtd_run(&dl, NULL, &g_dlg);   /* (a dialog destroyed with its window: dl is NULL, Cancel) */
        on = r == GTK_RESPONSE_OK ? gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(z.on)) : 0;
        if (r == GTK_RESPONSE_OK && z.stop && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(z.use_stop))) stop = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(z.stop));
        gtd_end(&dl);
        if (r == GTK_RESPONSE_OK && card_still(G, pci)) {
            if (bf_check_zero(&G->fan.zero, G->fan.stop_state == 1 ? &G->fan.stop : NULL, on, stop, why, sizeof why)) info(G, "Fans may stop when cool", "SRS does not set this", why, NULL, 1);
            else start_fan_job(G, GTF_ZERO, NULL, 0, 0, on, stop);
        }
    }
    page_release(G);
}

static void on_fan_auto(GtkButton *b, gpointer d)
{
    bgui *G = d;
    GtkWidget *dl, *box, *ok = NULL;
    char why[400];
    (void)b;
    if (G->busy || G->idx < 0) return;
    gtune_fan_read(G->st, G->idx, &G->fan);
    if (!gtune_fan_can(G->st, G->idx, &G->fan, why, sizeof why)) { info(G, "Fans back to automatic", "SRS does not change the fan now", why, NULL, 1); return; }
    dl = dlg_new(G, "Fans back to automatic", "_Back to automatic", &ok);
    box = dlg_box(dl);
    fan_warning(box, BW_FAN_AUTO);
    page_hold(G);   /* (M13: the card it was confirmed for) */
    {
        char pci[sizeof G->pci];
        snprintf(pci, sizeof pci, "%s", G->st->gpu[G->idx].pci);
        if (dlg_run(G, dl) == GTK_RESPONSE_OK && card_still(G, pci)) start_fan_job(G, GTF_AUTO, NULL, 0, 0, 0, BF_NONE);
    }
    page_release(G);
}

/* ------------------------------------------------------------------ the rows */
static int nv_page(const bgui *G) { return G->idx >= 0 && gtune_is_nvidia(&G->st->gpu[G->idx]); }   /* (3.0) the NVIDIA panel */

static void want_from_rows(bgui *G, bp_want *w)
{
    memset(w, 0, sizeof *w);
    if (nv_page(G)) {   /* (3.0) NVIDIA: the core clock offset, the memory clock OFFSET, the power limit */
        if (G->row[R_SCLK].staged) { w->has_sclk = 1; w->sclk_off_mhz = G->row[R_SCLK].val; }
        if (G->row[R_MCLK].staged) { w->has_nvmem = 1; w->nvmem_off_mhz = G->row[R_MCLK].val; }
        if (G->row[R_POWER].staged) { w->has_power = 1; w->power_w = G->row[R_POWER].val; }
        return;
    }
    if (G->row[R_VO].staged) { w->has_vo = 1; w->vo_mv = G->row[R_VO].val; }
    if (G->row[R_SCLK].staged) { w->has_sclk = 1; w->sclk_off_mhz = G->row[R_SCLK].val; }
    if (G->row[R_MCLK].staged) { w->has_mclk = 1; w->mclk_max_mhz = G->row[R_MCLK].val; }
    if (G->row[R_POWER].staged) { w->has_power = 1; w->power_w = G->row[R_POWER].val; }
}

static void pending_update(bgui *G)
{
    int i, n = 0;
    char b[120];
    for (i = 0; i < R_N; i++) n += G->row[i].staged;
    if (n) snprintf(b, sizeof b, "* %d change%s not applied", n, n == 1 ? "" : "s");
    else snprintf(b, sizeof b, "No change staged.");
    gtk_label_set_text(GTK_LABEL(G->pending), b);
    cls(G->pending, "burner-staged", n > 0);
    gtk_widget_set_sensitive(G->b_cancel, n > 0);
    gtk_widget_set_sensitive(G->b_apply, n > 0);
}

/* where a row's control rests with nothing staged: the card's value, or the nearest allowed one when the card runs a
   value outside SRS's limits */
static int row_rest(const brow *r)
{
    return r->nowv == GTN_NONE ? r->lo : r->nowv < r->lo ? r->lo : r->nowv > r->hi ? r->hi : r->nowv;
}

/* a row's staged state from its control and its "Apply this value" box: staged when the control left its resting place,
   or when the box was ticked by hand (then also at the value the card's file shows, or at the nearest allowed one) */
static void row_update(bgui *G, brow *r)
{
    char b[80], v[40];
    r->val = (int)(gtk_adjustment_get_value(r->adj) + (gtk_adjustment_get_value(r->adj) < 0 ? -0.5 : 0.5));
    r->staged = r->ok && (r->val != row_rest(r) || r->pin);
    fmt(v, sizeof v, r->val, r->unit, r->sign);
    if (!r->staged) b[0] = 0;
    else if (r->val == r->nowv) snprintf(b, sizeof b, "new %s (sent again) *", v);
    else snprintf(b, sizeof b, "new %s *", v);
    gtk_label_set_text(GTK_LABEL(r->newl), b);
    cls(r->newl, "burner-staged", r->staged);
    if (r->inc) {
        int was = G->setting;
        G->setting = 1;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(r->inc), r->staged);
        G->setting = was;
    }
    pending_update(G);
}

static void row_changed(GtkAdjustment *a, gpointer d)
{
    brow *r = d;
    bgui *G = g_object_get_data(G_OBJECT(a), "bgui");
    if (!G || G->setting) return;
    row_update(G, r);
}

/* "Apply this value": ticked = this row's value goes with Apply, also the value the card's file shows already (it may be
   staged by another program and never committed); unticked = no change for this row (the control goes back) */
static void on_inc(GtkToggleButton *t, gpointer d)
{
    brow *r = d;
    bgui *G = g_object_get_data(G_OBJECT(r->adj), "bgui");
    if (!G || G->setting) return;
    if (gtk_toggle_button_get_active(t)) r->pin = 1;
    else {
        r->pin = 0;
        G->setting = 1;
        gtk_adjustment_set_value(r->adj, row_rest(r));
        G->setting = 0;
    }
    row_update(G, r);
}

/* the card runs a value outside SRS's limits: stage the nearest allowed one (the control already shows it, so moving it
   there would change nothing) */
static void on_fix(GtkButton *b, gpointer d)
{
    brow *r = d;
    bgui *G = g_object_get_data(G_OBJECT(r->adj), "bgui");
    (void)b;
    if (!G) return;
    G->setting = 1;
    gtk_adjustment_set_value(r->adj, r->nowv < r->lo ? r->lo : r->hi);
    G->setting = 0;
    r->pin = 1;
    row_update(G, r);
}

static void row_new(bgui *G, GtkWidget *grid, int y, brow *r)
{
    GtkWidget *mid = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    char *mk = g_markup_printf_escaped("<b>%s</b>", r->title);
    r->titlel = lbl(NULL, 0, 0);
    gtk_label_set_markup(GTK_LABEL(r->titlel), mk);
    g_free(mk);
    r->plainl = lbl(r->plain, 0, 1);
    cls(r->plainl, "dim-label", 1);
    r->adj = gtk_adjustment_new(0, 0, 1, 1, 10, 0);
    r->scale = gtk_scale_new(GTK_ORIENTATION_HORIZONTAL, r->adj);
    gtk_scale_set_draw_value(GTK_SCALE(r->scale), FALSE);
    gtk_widget_set_hexpand(r->scale, TRUE);
    gtk_widget_set_size_request(r->scale, 260, -1);
    r->spin = gtk_spin_button_new(r->adj, 1, 0);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(r->spin), TRUE);
    gtk_entry_set_width_chars(GTK_ENTRY(r->spin), 6);
    r->lo_l = lbl("", 1, 0);
    r->hi_l = lbl("", 0, 0);
    r->now = lbl("", 0, 0);
    r->newl = lbl("", 0, 0);
    r->note = lbl("", 0, 1);
    gtk_label_set_width_chars(GTK_LABEL(r->note), 80);   /* its height is then worked out for (at least) this width */
    cls(r->note, "burner-orange", 1);
    r->fix = gtk_button_new_with_label("");
    g_object_set_data(G_OBJECT(r->fix), "target", (gpointer)"!burner-fix");
    g_signal_connect(r->fix, "clicked", G_CALLBACK(on_fix), r);
    gtk_widget_set_halign(r->fix, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(mid), r->lo_l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(mid), r->scale, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(mid), r->hi_l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(mid), r->spin, FALSE, FALSE, 6);
    if (strcmp(r->key, "power")) {   /* the power limit is the firmware's own value: an equal one is never sent */
        r->inc = gtk_check_button_new_with_label("Apply this value");
        g_object_set_data(G_OBJECT(r->inc), "target", (gpointer)"!burner-include");
        gtk_widget_set_tooltip_text(r->inc, "Ticked: Apply sends this row's value (moving the control ticks it). Tick it without moving "
                                            "the control to send the value shown: the card's file shows the driver's STAGED values, "
                                            "which another program may have staged without committing, so Apply then commits it. "
                                            "Untick: no change for this row (the control goes back to the card's value).");
        g_signal_connect(r->inc, "toggled", G_CALLBACK(on_inc), r);
        gtk_box_pack_start(GTK_BOX(mid), r->inc, FALSE, FALSE, 0);
    }
    gtk_grid_attach(GTK_GRID(grid), r->titlel, 0, y, 3, 1);
    gtk_grid_attach(GTK_GRID(grid), r->plainl, 0, y + 1, 3, 1);
    gtk_grid_attach(GTK_GRID(grid), mid, 0, y + 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), r->now, 1, y + 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), r->newl, 2, y + 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), r->note, 0, y + 3, 3, 1);
    gtk_grid_attach(GTK_GRID(grid), r->fix, 0, y + 4, 3, 1);
    gtk_widget_set_margin_top(r->titlel, 8);
    g_object_set_data(G_OBJECT(r->adj), "bgui", G);
    g_signal_connect(r->adj, "value-changed", G_CALLBACK(row_changed), r);
}

/* fill a row: its range (the limits), the card's value now, no change staged */
static void row_set(bgui *G, brow *r, int ok, int lo, int hi, int nowv, const char *why, const char *tip)
{
    char a[80], b[200];
    G->setting = 1;
    r->ok = ok && lo != GTN_NONE && hi != GTN_NONE && lo < hi;
    r->lo = lo;
    r->hi = hi;
    r->nowv = nowv;
    r->staged = 0;
    r->pin = 0;
    gtk_scale_clear_marks(GTK_SCALE(r->scale));
    if (r->ok) {
        int v = nowv == GTN_NONE ? lo : nowv < lo ? lo : nowv > hi ? hi : nowv;
        gtk_adjustment_configure(r->adj, v, lo, hi, 1, r->unit[0] == 'W' ? 5 : 10, 0);
        r->val = v;
        snprintf(a, sizeof a, r->sign && lo ? "%+d" : "%d", lo);
        gtk_label_set_text(GTK_LABEL(r->lo_l), a);
        snprintf(a, sizeof a, r->sign && hi ? "%+d %s" : "%d %s", hi, r->unit);
        gtk_label_set_text(GTK_LABEL(r->hi_l), a);
    } else {
        gtk_adjustment_configure(r->adj, 0, 0, 1, 1, 1, 0);
        gtk_label_set_text(GTK_LABEL(r->lo_l), "");
        gtk_label_set_text(GTK_LABEL(r->hi_l), "");
    }
    fmt(a, sizeof a, nowv, r->unit, r->sign);
    if (r->ok && nowv != GTN_NONE && (nowv < lo || nowv > hi)) snprintf(b, sizeof b, "now %s (outside SRS's limits)", a);
    else snprintf(b, sizeof b, "now %s", a);
    gtk_label_set_text(GTK_LABEL(r->now), b);
    gtk_label_set_text(GTK_LABEL(r->newl), "");
    cls(r->newl, "burner-staged", 0);
    gtk_label_set_text(GTK_LABEL(r->note), why ? why : "");
    gtk_widget_set_visible(r->note, why && *why);
    if (r->ok && nowv != GTN_NONE && (nowv < lo || nowv > hi)) {
        snprintf(b, sizeof b, "Stage %s", a);
        fmt(a, sizeof a, nowv < lo ? lo : hi, r->unit, r->sign);
        snprintf(b, sizeof b, "Stage %s (nearest allowed)", a);
        gtk_button_set_label(GTK_BUTTON(r->fix), b);
        gtk_widget_set_tooltip_text(r->fix, "The card runs a value outside SRS's limits, and the control shows the nearest allowed value. "
                                            "This stages that value, so it goes along with Apply (with its warning).");
        gtk_widget_set_visible(r->fix, TRUE);
    } else gtk_widget_set_visible(r->fix, FALSE);
    gtk_widget_set_sensitive(r->scale, r->ok);
    gtk_widget_set_sensitive(r->spin, r->ok);
    if (r->inc) { gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(r->inc), FALSE); gtk_widget_set_sensitive(r->inc, r->ok); }
    gtk_widget_set_tooltip_text(r->scale, tip);
    gtk_widget_set_tooltip_text(r->spin, tip);
    G->setting = 0;
}

static void rows_fill(bgui *G)
{
    const gtune_gpu *g = G->idx >= 0 ? &G->st->gpu[G->idx] : NULL;
    int floor = g && g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : BP_DEFAULT_FLOOR_MV;
    int ceil = g && g->svc_ceiling_mhz != GTN_NONE ? g->svc_ceiling_mhz : BP_DEFAULT_CEILING_MHZ;
    int cap = g && g->svc_suggest_cap_mhz != GTN_NONE ? g->svc_suggest_cap_mhz : BP_SUGGESTED_CAP_MHZ;
    char why[700], tip[500];
    G->prof_checked[0] = 0;   /* the rows are set anew: nothing staged comes from a profile any more */
    {   /* (3.0) the rows' words follow the card: NVIDIA has a memory clock OFFSET and no voltage offset */
        int nv = g && gtune_is_nvidia(g);
        static const char *const t_amd[R_N][2] = {
            { "Lower the voltage (voltage offset)", "Less heat and power; too low makes the card unstable." },
            { "Raise the clock (core clock offset)", "More speed; too high freezes or crashes." },
            { "Video memory speed (memory clock)", "Faster memory; too fast gets SLOWER, not faster." },
            { "Power limit", "How much power the card may draw. Above factory: risk." } };
        static const char *const t_nv[R_N][2] = {
            { "Voltage offset", "NVIDIA cards have none: their voltage follows a curve, which SRS only shows." },
            { "Raise the clock (core clock offset)", "More speed; too high freezes or crashes." },
            { "Video memory speed (memory clock offset)", "Faster memory; too fast gets SLOWER, not faster." },
            { "Power limit", "How much power the card may draw. On NVIDIA cards SRS never goes above factory." } };
        int i;
        for (i = 0; i < R_N; i++) {
            char *mk = g_markup_printf_escaped("<b>%s</b>", (nv ? t_nv : t_amd)[i][0]);
            gtk_label_set_markup(GTK_LABEL(G->row[i].titlel), mk);
            g_free(mk);
            gtk_label_set_text(GTK_LABEL(G->row[i].plainl), (nv ? t_nv : t_amd)[i][1]);
        }
        G->row[R_MCLK].sign = nv;
    }
    if (g && gtune_is_nvidia(g) && g->nv == 1) {   /* (3.0) NVIDIA: NVML's ranges, inside SRS's NVIDIA limits (untested on real cards) */
        int cceil = g->nv_core_ceiling != GTN_NONE ? g->nv_core_ceiling : BN_CORE_CEILING_MHZ;
        int ccap = g->nv_core_cap != GTN_NONE ? g->nv_core_cap : BN_CORE_SUGGESTED_MHZ;
        int mceil = g->nv_mem_ceiling != GTN_NONE ? g->nv_mem_ceiling : BN_MEM_CEILING_MHZ;
        int hi;
        row_set(G, &G->row[R_VO], 0, GTN_NONE, GTN_NONE, GTN_NONE, "NVIDIA cards have no single voltage offset; the voltage / clock curve is "
                "shown below (read only).", NULL);
        hi = g->nv_r_core[1] == GTN_NONE ? GTN_NONE : g->nv_r_core[1] < cceil ? g->nv_r_core[1] : cceil;
        snprintf(tip, sizeof tip, "The core clock offset (NVML, P-state 0). Past %+d MHz (the suggested cap for NVIDIA cards) Apply asks you to type "
                 "the number; %+d MHz is SRS's NVIDIA ceiling.", ccap, cceil);
        row_set(G, &G->row[R_SCLK], g->nv_core != GTN_NONE && g->nv_r_core[0] != GTN_NONE, g->nv_r_core[0], hi, g->nv_core, NULL, tip);
        if (G->row[R_SCLK].ok && ccap < hi) {
            char m[40];
            snprintf(m, sizeof m, "%+d suggested", ccap);
            gtk_scale_add_mark(GTK_SCALE(G->row[R_SCLK].scale), ccap, GTK_POS_BOTTOM, m);
        }
        hi = g->nv_r_mem[1] == GTN_NONE ? GTN_NONE : g->nv_r_mem[1] < mceil ? g->nv_r_mem[1] : mceil;
        snprintf(tip, sizeof tip, "The memory clock offset (NVML, P-state 0), up to %+d MHz (SRS's NVIDIA limit). Too fast often shows no error: "
                 "the memory gets slower.", mceil);
        row_set(G, &G->row[R_MCLK], g->nv_mem != GTN_NONE && g->nv_r_mem[0] != GTN_NONE, g->nv_r_mem[0], hi, g->nv_mem, NULL, tip);
        hi = g->cap_default_w != GTN_NONE && g->cap_max_w != GTN_NONE && g->cap_default_w < g->cap_max_w ? g->cap_default_w : g->cap_max_w;
        snprintf(tip, sizeof tip, "The power limit, from the card's lowest to its factory limit (%d W): on NVIDIA cards SRS never sets more "
                 "(NVIDIA support is untested on real cards).", g->cap_default_w);
        row_set(G, &G->row[R_POWER], g->cap_w != GTN_NONE && g->cap_min_w != GTN_NONE && g->cap_default_w != GTN_NONE, g->cap_min_w, hi, g->cap_w, NULL, tip);
        return;
    }
    if (!g || g->od != 1) {
        int i;
        for (i = 0; i < R_N; i++) row_set(G, &G->row[i], 0, GTN_NONE, GTN_NONE, GTN_NONE, NULL, NULL);
        return;
    }
    {   /* voltage: from the floor (or the driver's lowest, if higher) to 0 - never a positive offset */
        int lo = g->r_vo[0] == GTN_NONE ? GTN_NONE : g->r_vo[0] > floor ? g->r_vo[0] : floor;
        snprintf(tip, sizeof tip, "The voltage offset: 0 = factory, %+d mV = SRS's undervolt floor (the deepest the GPU service writes). "
                 "No positive offset: SRS never raises the voltage.", floor);
        why[0] = 0;
        if (g->vo_mv != GTN_NONE && g->vo_mv < floor)
            snprintf(why, sizeof why, "The card runs %+d mV, below SRS's floor (%+d mV), set by another program. Nothing is staged here until you "
                     "move the control or press the button below. While that value is in the card's table, the service refuses voltage, "
                     "clock and memory changes that leave it there; a power-limit change still works.", g->vo_mv, floor);
        row_set(G, &G->row[R_VO], g->r_vo[0] != GTN_NONE && g->vo_mv != GTN_NONE, lo, 0, g->vo_mv, why[0] ? why : NULL, tip);
    }
    if (g->sclk_off_mhz == GTN_NONE && g->sclk_max_mhz != GTN_NONE)
        row_set(G, &G->row[R_SCLK], 0, GTN_NONE, GTN_NONE, GTN_NONE, "This card (RDNA 3) has a highest core clock instead of a core clock "
                "offset; SRS does not change it yet.", NULL);
    else {
        int hi = g->r_sclk[1] == GTN_NONE ? GTN_NONE : g->r_sclk[1] < ceil ? g->r_sclk[1] : ceil;
        snprintf(tip, sizeof tip, "The core clock offset. Past %+d MHz (the suggested cap) Apply asks you to type the number; %+d MHz is SRS's "
                 "ceiling (the highest the GPU service writes).", cap, ceil);
        row_set(G, &G->row[R_SCLK], g->r_sclk[0] != GTN_NONE, g->r_sclk[0], hi, g->sclk_off_mhz, NULL, tip);
        if (G->row[R_SCLK].ok && cap < hi) {
            char m[40];
            snprintf(m, sizeof m, "%+d suggested", cap);
            gtk_scale_add_mark(GTK_SCALE(G->row[R_SCLK].scale), cap, GTK_POS_BOTTOM, m);
        }
    }
    {
        int lo = g->r_mclk[0] == GTN_NONE ? GTN_NONE : g->mclk_min_mhz != GTN_NONE && g->mclk_min_mhz > g->r_mclk[0] ? g->mclk_min_mhz : g->r_mclk[0];
        snprintf(tip, sizeof tip, "The highest memory clock, inside the driver's range (and not below the card's lowest memory clock). Too fast "
                 "often shows no error: the memory gets slower.");
        row_set(G, &G->row[R_MCLK], g->mclk_max_mhz != GTN_NONE, lo, g->r_mclk[1], g->mclk_max_mhz, NULL, tip);
    }
    {
        snprintf(tip, sizeof tip, "The power limit, from the card's lowest to its own maximum (%d W): the card's firmware allows no more, and "
                 "SRS offers no way past it. Above the factory limit (%d W) Apply asks you to type the number.", g->cap_max_w, g->cap_default_w);
        row_set(G, &G->row[R_POWER], g->cap_w != GTN_NONE && g->cap_max_w != GTN_NONE && g->cap_min_w != GTN_NONE, g->cap_min_w,
                g->cap_max_w, g->cap_w, NULL, tip);
        if (G->row[R_POWER].ok && g->cap_default_w != GTN_NONE && g->cap_default_w > g->cap_min_w && g->cap_default_w < g->cap_max_w)
            gtk_scale_add_mark(GTK_SCALE(G->row[R_POWER].scale), g->cap_default_w, GTK_POS_BOTTOM, "F (factory)");
    }
}

/* ------------------------------------------------------------------ refresh */
static void refresh(bgui *G)
{
    gtune_status *st = g_new0(gtune_status, 1);
    const gtune_gpu *g;
    char b[1400], why[400], date[40];
    int mod, can, agreed, i, have_start, sv[GTV_N];
    G->refresh_pending = 0;
    gtune_read(st, 0);
    g_free(G->st);
    G->st = st;
    G->idx = G->pci[0] ? gtune_find_pci(st, G->pci) : -1;
    if (G->idx < 0) G->idx = gtune_pick(st);
    if (G->idx >= 0) snprintf(G->pci, sizeof G->pci, "%s", st->gpu[G->idx].pci);
    g = G->idx >= 0 ? &st->gpu[G->idx] : NULL;
    if (g) snprintf(b, sizeof b, "%s  (%s, PCI %s)", g->name, g->card, g->pci);   /* (NVIDIA: "untested" in the yellow line below it) */
    else snprintf(b, sizeof b, "%s", st->testmode ? "Test mode: the real graphics card is not read" : "No graphics card found");
    gtk_label_set_text(GTK_LABEL(G->card), b);
    /* the badge: from the card, whoever set it; it cannot be hidden */
    mod = gtune_badge(st, G->idx, b, sizeof b);
    {
        char t[760];
        if (mod > 0) snprintf(t, sizeof t, "MODIFIED FROM STOCK: %s", b);
        else if (mod == 0) snprintf(t, sizeof t, g && gtune_is_nvidia(g) ? "Factory settings (core and memory clock offsets 0, factory power limit, no clock lock of SRS)"
                                                   : "Factory settings (voltage offset 0, core clock offset 0, factory power limit)");
        else snprintf(t, sizeof t, "Factory settings or not: %s", b);
        gtk_label_set_text(GTK_LABEL(G->badge_lbl), t);
        cls(G->badge, "burner-badge", mod > 0);
        cls(G->badge, "burner-stock", mod <= 0);
    }
    if (srs_runenv_get()->sandbox) snprintf(b, sizeof b, "GPU service: out of reach inside the %s sandbox", srs_runenv_get()->sb_name);
    else switch (st->svc.state) {
    case GSD_RUNNING: snprintf(b, sizeof b, "GPU service: srs-burnerd %s, %s", st->svc.version, !strcmp(st->svc.mode, "tuning") ? "changes allowed" : "changes locked"); break;
    case GSD_ABSENT: snprintf(b, sizeof b, "GPU service: %s", st->svc.installed ? "installed, not set up" : "not installed"); break;
    case GSD_DENIED: snprintf(b, sizeof b, "GPU service: does not serve this user"); break;
    case GSD_UNCHECKED: snprintf(b, sizeof b, "GPU service: not asked (test mode)"); break;
    default: snprintf(b, sizeof b, "GPU service: not usable now"); break;
    }
    gtk_label_set_text(GTK_LABEL(G->svc), b);
    if (st->lact.running) snprintf(b, sizeof b, "LACT: running%s%s%s", st->lact.has_profile ? ", profile \"" : "", st->lact.has_profile ? st->lact.profile : "",
                                   st->lact.has_profile ? "\"" : "");
    else snprintf(b, sizeof b, "LACT: not running");
    gtk_label_set_text(GTK_LABEL(G->lact), b);
    cls(G->lact, "burner-orange", st->lact.running);
    {   /* 3.0, owner F4: a program that conflicts with SRS's GPU service, and a service of it SRS can switch off - only once
           the agreement is accepted (second Fable check L5: the words say "after I ACCEPT"; Unlock GPU tuning... names them
           before that, and switches them off after I ACCEPT). While locked, systemctl is not asked either */
        gtune_conflicts c;
        int show = 0;
        if (gtune_agreement_get(NULL, 0) && !srs_runenv_get()->sandbox) {
            gtune_conflicts_read(st, &c);
            if ((show = c.nunit > 0)) {
                char *t = g_strdup_printf("Tux Burner is on this PC: SRS 3.0 replaces it, and SRS's GPU service refuses every change while "
                                          "its service runs. Switch them off... switches it off (systemctl disable --now %s); its files and "
                                          "profiles are kept.", c.units);
                gtk_label_set_text(GTK_LABEL(G->confl_lbl), t);
                g_free(t);
            }
        }
        gtk_widget_set_visible(G->confl_box, show);
    }

    agreed = gtune_agreement_get(date, sizeof date);
    if (srs_runenv_get()->sandbox) {   /* the VM / sandbox notice: no agreement to offer for something that cannot work here */
        gtune_can_write(st, G->idx, why, sizeof why);
        snprintf(b, sizeof b, "Nothing can be changed here: %s. The Report beside this page shows the card's values.", why);
        gtk_label_set_text(GTK_LABEL(G->locked_lbl), b);
        gtk_widget_set_sensitive(G->b_unlock, FALSE);
        gtk_widget_set_tooltip_text(G->b_unlock, "Not available inside the sandbox: SRS Burner cannot change anything here");
    }
    gtk_widget_set_visible(G->locked, !agreed);
    gtk_widget_set_visible(G->tune, agreed);
    if (agreed) {
        snprintf(b, sizeof b, "GPU tuning unlocked%s%s (at your own risk). To lock it again: sysreport-search burner agree --withdraw", date[0] ? " on " : "", date);
        gtk_label_set_text(GTK_LABEL(G->agreed), b);
    }
    can = gtune_can_write(st, G->idx, why, sizeof why);
    if (can) gtk_label_set_text(GTK_LABEL(G->why), "");
    else {
        const char *w = !strcmp(st->svc.locked_code, "no-agreement") ? bw_refusal_words("no-agreement") : g && g->asleep ? bw_refusal_words("asleep") : "";
        snprintf(b, sizeof b, "Nothing can be changed now: %s.%s%s", why, w[0] ? " " : "", w);
        gtk_label_set_text(GTK_LABEL(G->why), b);
    }
    if (can && g && !strcmp(g->svc_session, "yours") && !G->S.open) {   /* this user's session, but not this window's: another SRS window */
        can = 0;
        gtk_label_set_text(GTK_LABEL(G->why), "Nothing can be changed now: another SRS window of yours (or a search) holds a tuning session on "
                                              "this card - or one that closed unexpectedly a moment ago, whose start values SRS's GPU service "
                                              "puts back after the quiet wait (about 35 s; longer while it cannot write them: LACT runs, the "
                                              "card sleeps, a GPU reset - at most 1 hour). Change the card there, or close that window first.");
    }
    if (can && gtr_running(NULL, NULL, 0)) {   /* 3.0 phase 6: a search holds the card */
        can = 0;
        gtk_label_set_text(GTK_LABEL(G->why), "Nothing can be changed now: a search (Find a safe undervolt, Find a safe overclock, Find best efficiency or "
                                              "Find best VRAM speed) is running. The settings are locked until it ends; it is shown on its own page beside this one (Undervolt, Overclock, Efficiency, VRAM speed).");
    }
    gtk_widget_set_visible(G->why, !can);
    {   /* 3.0 phase 5: the session, the last automatic return, a reset a moment ago */
        char t[2400] = "";
        size_t l = 0;
        int warn = 0;
        if (G->S.open && G->S.no_return) {
            l += (size_t)snprintf(t + l, sizeof t - l, "Tuning session: open WITHOUT an automatic return (you typed NO RETURN). If this window "
                                  "closes unexpectedly, the card keeps what it was last set to: SRS's GPU service would try to put back what "
                                  "the driver's table showed at this window's first change, but its checks refuse that now (%s).", G->S.no_return_why);
            warn = 1;
        } else if (G->S.open) l += (size_t)snprintf(t + l, sizeof t - l, "Tuning session: open. If this window closes unexpectedly (a crash, a "
                                             "freeze, a logout), SRS's GPU service tries to put back what the driver's table showed at this "
                                             "window's first change, after 20 s without an answer and a 15 s quiet wait - through all its checks "
                                             "(%s). If it cannot write then (the card sleeps, a GPU reset%s), it tries again after each quiet wait, "
                                             "for at most 1 hour. Closing the window normally keeps the card as it is.",
                                             st->svc.sess_override ? "with \"Test anyway\", as this session began with it" : "not while LACT runs",
                                             st->svc.sess_override ? "" : ", LACT runs");
        else if (G->ended[0]) { l += (size_t)snprintf(t + l, sizeof t - l, "%s", G->ended); warn = 1; }
        else if (g && !strcmp(g->svc_auto_return, "no")) {
            l += (size_t)snprintf(t + l, sizeof t - l, "No automatic return for this card now: if a window tuning it stopped answering, SRS's GPU "
                                  "service could not put its values back (%s). Before the first change SRS asks you to type NO RETURN.", g->svc_auto_why);
            warn = 1;
        }
        if (g && st->svc.ret_have && !strcmp(st->svc.ret_pci, g->pci) && st->svc.ret_ago_s != GTN_NONE && st->svc.ret_ago_s < 3600 &&
            (!G->ended[0] || !strstr(G->ended, st->svc.ret_msg))) {
            l += (size_t)snprintf(t + l, sizeof t - l, "%sLast automatic return (%d min ago): %s%s", l ? "\n" : "", st->svc.ret_ago_s / 60,
                                  st->svc.ret_ok ? "" : "FAILED - check the card: ", st->svc.ret_msg);
            warn |= !st->svc.ret_ok;
        }
        if (g && g->svc_reset_wait_s > 0) {
            l += (size_t)snprintf(t + l, sizeof t - l, "%sThe GPU was just reset (the kernel reported it): SRS's GPU service changes nothing on this "
                                  "card for %d s more.", l ? "\n" : "", g->svc_reset_wait_s);
            warn = 1;
        }
        gtk_label_set_text(GTK_LABEL(G->sessl), t);
        cls(G->sessl, "burner-orange", warn);
        gtk_widget_set_visible(G->sessl, l > 0);
        if (st->lact.changed) {
            char *x = g_strdup_printf("LACT's saved settings (%s) changed after SRS's last change of this card. SRS never writes that file, so "
                                      "LACT or somebody else changed it. The copy from before is %s.%s%s", st->lact.config, st->lact.backup,
                                      st->lact.diff[0] ? "\n" : "", st->lact.diff);
            gtk_label_set_text(GTK_LABEL(G->lactl), x);
            g_free(x);
        }
        gtk_widget_set_visible(G->lactl, st->lact.changed);
    }
    rows_fill(G);
    for (i = 0; i < R_N; i++)
        if (!can) {
            gtk_widget_set_sensitive(G->row[i].scale, FALSE);
            gtk_widget_set_sensitive(G->row[i].spin, FALSE);
            if (G->row[i].inc) gtk_widget_set_sensitive(G->row[i].inc, FALSE);
        }
    pending_update(G);
    gtk_widget_set_sensitive(G->b_show, g != NULL && (g->od == 1 || g->nv == 1));
    {   /* (3.0) NVIDIA: the yellow line under the card's name, the lock and the curve; the fan box is AMD's */
        int nv = g && gtune_is_nvidia(g);
        gtk_widget_set_visible(G->nvl, nv);
        gtk_widget_set_visible(G->nvbox, nv);
        gtk_widget_set_visible(G->fanbox, !nv);
        gtk_widget_set_visible(G->amd_only, !nv);   /* (an amdgpu statement: not shown for an NVIDIA card) */
        if (nv) {
            char x[400];
            if (g->nv_lock[0] != GTN_NONE) snprintf(x, sizeof x, "Core clock lock: %d .. %d MHz (set by SRS in this start of the PC; NVML cannot read a "
                                                   "lock back).", g->nv_lock[0], g->nv_lock[1]);
            else snprintf(x, sizeof x, "Core clock lock: none set by SRS%s.", g->nv_clk[0] != GTN_NONE ? "" : " (the card's supported clocks are not known)");
            gtk_label_set_text(GTK_LABEL(G->nv_lock_lbl), x);
            gtk_widget_set_sensitive(G->b_nv_lock, can && g->nv_clk[0] != GTN_NONE);
            gtk_widget_set_sensitive(G->b_nv_unlock, can);
            gtk_widget_set_sensitive(G->b_nv_curve, g->nv == 1 && st->svc.state == GSD_RUNNING);
        }
    }
    gtk_widget_set_sensitive(G->b_factory, can);
    have_start = g && gtune_start_get(g, sv);
    gtk_widget_set_sensitive(G->b_start, can && have_start);
    gtk_widget_set_visible(G->b_lact, st->lact.running);
    {   /* greyed, with the reason beside it, when LACT names no profile in force: SRS never guesses one */
        char lw[400];
        int lok = gtune_lact_can_reapply(st, lw, sizeof lw);
        gtk_widget_set_sensitive(G->b_lact, lok);
        if (!lok && st->lact.running) {
            char *t = g_strdup_printf("Go back to LACT's settings is greyed: %s.", lw);
            gtk_label_set_text(GTK_LABEL(G->lact_why), t);
            g_free(t);
        }
        gtk_widget_set_visible(G->lact_why, !lok && st->lact.running);
    }
    gtk_widget_set_sensitive(G->tune, !G->busy);
    {   /* (owner F1) Limits and LACT...: not inside a sandbox (no pkexec there), not while a change runs, only with the service installed */
        int lim_ok = !srs_runenv_no_root() && !G->busy && (st->svc.installed || limits_pkexec_test());
        gtk_widget_set_sensitive(G->b_limits, lim_ok);
        gtk_widget_set_tooltip_text(G->b_limits, lim_ok ? "Show srs-burnerd's limits and change them (administrator password; past a default: a "
                                                          "strong warning and the typed I ACCEPT)" :
                                    srs_runenv_no_root() ? "Not available here: this copy of SRS runs in a sandbox and cannot ask for the "
                                                           "administrator password" :
                                    G->busy ? "Wait until the change that runs now has ended" :
                                              "SRS's GPU service (srs-burnerd) is not installed, so there are no limits to change");
    }
    /* the limits box */
    if (g && gtune_is_nvidia(g)) {   /* (3.0) SRS's NVIDIA limits: new and conservative (design 4.8) */
        char x[200];
        snprintf(x, sizeof x, "NVIDIA limits (untested on real cards):");
        gtk_label_set_text(GTK_LABEL(G->lim[0]), x);
        snprintf(x, sizeof x, g->nv_core_cap != GTN_NONE ? "Clock, suggested cap: %+d MHz (past it: type the number)" : "Clock, suggested cap: -", g->nv_core_cap);
        gtk_label_set_text(GTK_LABEL(G->lim[1]), x);
        snprintf(x, sizeof x, g->nv_core_ceiling != GTN_NONE ? "Clock, highest (ceiling): %+d MHz" : "Clock, highest (ceiling): -", g->nv_core_ceiling);
        gtk_label_set_text(GTK_LABEL(G->lim[2]), x);
        snprintf(x, sizeof x, g->nv_mem_ceiling != GTN_NONE ? "Memory, highest offset: %+d MHz" : "Memory, highest offset: -", g->nv_mem_ceiling);
        gtk_label_set_text(GTK_LABEL(G->lim[3]), x);
        snprintf(x, sizeof x, g->cap_default_w != GTN_NONE ? "Power, highest: %d W (factory - SRS never sets more on NVIDIA)" : "Power, highest: factory (not reported)", g->cap_default_w);
        gtk_label_set_text(GTK_LABEL(G->lim[4]), x);
        snprintf(x, sizeof x, "Voltage / clock curve: shown only, never changed");
        gtk_label_set_text(GTK_LABEL(G->lim[5]), x);
        gtk_label_set_text(GTK_LABEL(G->lim[6]), "The NVIDIA limits are fixed in this version; a lower clock ceiling in the limits file "
                                                 "(srs-burnerd --set-limit sclk-ceiling=MHZ) makes the core clock limit stricter, never looser.");
    } else if (g && g->od == 1) {
        gtk_label_set_text(GTK_LABEL(G->lim[6]), "");
        int floor = g->svc_floor_mv, sfl = g->svc_suggest_floor_mv, ceil = g->svc_ceiling_mhz, cap = g->svc_suggest_cap_mhz;
        char x[200];
        snprintf(x, sizeof x, floor != GTN_NONE ? "Lowest voltage offset (floor): %+d mV" : "Lowest voltage offset (floor): kept by the GPU service", floor);
        gtk_label_set_text(GTK_LABEL(G->lim[0]), x);
        snprintf(x, sizeof x, sfl != GTN_NONE ? "Suggested results: no deeper than %+d mV" : "Suggested results: -", sfl);
        gtk_label_set_text(GTK_LABEL(G->lim[1]), x);
        snprintf(x, sizeof x, cap != GTN_NONE ? "Clock, suggested cap: %+d MHz (past it: type the number)" : "Clock, suggested cap: -", cap);
        gtk_label_set_text(GTK_LABEL(G->lim[2]), x);
        snprintf(x, sizeof x, ceil != GTN_NONE ? "Clock, highest (ceiling): %+d MHz" : "Clock, highest (ceiling): -", ceil);
        gtk_label_set_text(GTK_LABEL(G->lim[3]), x);
        snprintf(x, sizeof x, g->cap_default_w != GTN_NONE ? "Power, factory: %d W (above it: type the number)" : "Power, factory: not reported", g->cap_default_w);
        gtk_label_set_text(GTK_LABEL(G->lim[4]), x);
        snprintf(x, sizeof x, g->cap_max_w != GTN_NONE ? "Power, highest: %d W (the card's firmware allows no more)" : "Power, highest: not reported", g->cap_max_w);
        gtk_label_set_text(GTK_LABEL(G->lim[5]), x);
    }
    {   /* 3.0: the fan - read only here; changed only through the dialogs and srs-burnerd */
        char fw[400], fy[600];
        int fcan, fcurve;
        gtune_fan_read(st, G->idx, &G->fan);
        gtune_fan_words(&G->fan, fw, sizeof fw);
        gtk_label_set_text(GTK_LABEL(G->fan_lbl), fw);
        fcan = gtune_fan_can(st, G->idx, &G->fan, fy, sizeof fy);
        fcurve = fcan && gtune_fan_curve_ok(&G->fan, fy, sizeof fy);   /* (3.0 phase 10 triple check: zero RPM above 50 C, a fixed speed) */
        gtk_widget_set_sensitive(G->b_fan_curve, fcurve);
        gtk_widget_set_sensitive(G->b_fan_zero, fcan && G->fan.zero_state == 1);
        gtk_widget_set_sensitive(G->b_fan_auto, fcan);
        if (!fcurve) {
            char *t = g_strdup_printf(fcan ? "Fan curve is greyed: %s." : "The fan buttons are greyed: %s.", fy);
            gtk_label_set_text(GTK_LABEL(G->fan_why), t);
            g_free(t);
        }
        gtk_widget_set_visible(G->fan_why, !fcurve);
    }
    if (G->changed) G->changed(mod, G->data);   /* every re-read: the report is drawn again too, not only when the badge flips */
    G->last_mod = mod;
}

/* ------------------------------------------------------------------ buttons */
static void on_cancel_changes(GtkButton *b, gpointer d) { (void)b; rows_fill(d); pending_update(d); }

static void on_show(GtkButton *b, gpointer d)
{
    bgui *G = d;
    bp_want w;
    FILE *f;
    char *t = NULL;
    size_t l = 0;
    GtkWidget *dl, *box, *v, *sw;
    (void)b;
    want_from_rows(G, &w);
    dl = dlg_new(G, "Show what would change", NULL, NULL);
    box = dlg_box(dl);
    if (!w.has_vo && !w.has_sclk && !w.has_mclk && !w.has_power && !w.has_nvmem) {   /* (RTM review L59: NVIDIA's memory clock offset too) */
        heading(box, "Nothing would change", 0, 1);
        add_text(box, "No setting is staged. Move a control to stage a change, or tick \"Apply this value\" on a row to send the value "
                      "it shows (the card's file shows the driver's staged values, which may not be committed yet).", 0);
        dlg_run(G, dl);
        return;
    }
    heading(box, "What SRS's GPU service would do (nothing is written now)", 0, 1);
    if ((f = open_memstream(&t, &l))) { gtune_plan(f, 0, G->pci, &w, 0); fclose(f); }
    v = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(v), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(v), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(v), GTK_WRAP_WORD_CHAR);
    {   /* without the report's first line (it names the program and the computer) */
        const char *body = t ? strstr(t, "\n\n") : NULL;
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(v)), body ? body + 2 : t ? t : "", -1);
    }
    free(t);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(sw, 720, 380);
    gtk_container_add(GTK_CONTAINER(sw), v);
    gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 4);
    dlg_run(G, dl);
}

/* "No automatic return" (Fable review 2026-11-25): the window's first change begins its tuning session, and the service
   would have to put the card's values back by itself if the window died. When its own checks would refuse that now
   (gpu_capabilities "auto_return": "no"), the user must type NO RETURN to go on; else nothing is sent. 1 = go on */
#define BURNER_NO_RETURN_WORDS "NO RETURN"
typedef struct { GtkWidget *ok, *entry; } noret_t;
static void noret_check(GtkWidget *w, gpointer d)
{
    noret_t *u = d;
    char *t = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(u->entry))));   /* spaces around it do not count */
    (void)w;
    gtk_widget_set_sensitive(u->ok, !strcmp(t, BURNER_NO_RETURN_WORDS));
    g_free(t);
}
static int no_return_ok(bgui *G, const char *why)
{
    GtkWidget *ok = NULL, *dl = dlg_new(G, "No automatic return", "_Go on without automatic return", &ok), *box = dlg_box(dl), *row;
    noret_t u;
    char *t;
    int r;
    heading(box, "If this window stops answering, the card is NOT put back", 1, 1);
    t = g_strdup_printf("Normally, if this window crashes, freezes or is closed by a logout, SRS's GPU service puts back by itself what the "
                        "driver's table showed at this window's first change. For this card it cannot do that now - its own checks would "
                        "refuse it:\n- %s\n\nIf you go on and this window then dies, the card keeps whatever it was last set to. You can still "
                        "go back by hand: \"Go back to how it was\", \"Go back to factory settings\" or LACT.", why && *why ? why : "(the service gave no reason)");
    add_text(box, t, 0);
    g_free(t);
    u.ok = ok;
    u.entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(u.entry), 12);
    gtk_entry_set_activates_default(GTK_ENTRY(u.entry), TRUE);   /* Enter = the default = Cancel */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    {
        GtkWidget *q = lbl("Type " BURNER_NO_RETURN_WORDS " to go on:", 0, 0);
        cls(q, "burner-orange", 1);
        gtk_box_pack_start(GTK_BOX(row), q, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(row), u.entry, FALSE, FALSE, 0);
    gtk_widget_set_margin_top(row, 8);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 4);
    g_signal_connect(u.entry, "changed", G_CALLBACK(noret_check), &u);
    noret_check(NULL, &u);
    r = dlg_run(G, dl);
    return r == GTK_RESPONSE_OK;
}

/* Apply...: the service's own checks first (a change it would refuse is not sent), then the warnings. The page is held
   from the first question to the start of the change (M13): nothing re-reads the card under the dialogs, and the change
   goes only to the card the user confirmed it for */
static void apply_held(bgui *G, bp_want *w, const char *title, const char *lead)
{
    bw_list l;
    char code[32], msg[1400], pci[sizeof G->pci];
    int ov = 0;
    const gtune_gpu *g = &G->st->gpu[G->idx];
    snprintf(pci, sizeof pci, "%s", g->pci);
    if (!w->reset) bw_drop_equal_power(g, w);   /* every named OverDrive value is sent; only an equal power limit is not */
    if (!w->has_vo && !w->has_sclk && !w->has_mclk && !w->has_power && !w->has_nvmem && !w->has_lock && !w->unlock && !w->reset) {
        tool_outcome("nothing to change: the card already has these values");
        return;
    }
    if (w->reset) bw_factory_fan(g, G->st->lact.running, gtune_reset_keeps_fan(G->st, G->idx), &l);
    else if (!bw_build(g, w, G->st->lact.running, &l)) { tool_outcome("nothing to change: the card already has these values"); return; }
    if (!w->reset && G->prof_checked[0]) {   /* exactly a checked profile's values, nothing more and nothing moved since */
        int same = (w->has_vo ? w->vo_mv : GTN_NONE) == G->prof_v[0] && (w->has_sclk ? w->sclk_off_mhz : GTN_NONE) == G->prof_v[1] &&
                   (w->has_mclk ? w->mclk_max_mhz : GTN_NONE) == G->prof_v[2];
        /* (a power limit equal to the card's own is left out of the request: bw_drop_equal_power) */
        if (same && (w->has_power ? w->power_w == G->prof_v[3] : G->prof_v[3] == GTN_NONE || G->prof_v[3] == g->cap_w)) {
            /* 3.0 phase 8 triple check: "checked" holds only for the card's other values of the profile's search */
            int cv[BPV_N];
            char cw[400];
            cv[BPV_VO] = g->vo_mv == GTN_NONE ? BPF_NONE : g->vo_mv;
            cv[BPV_SCLK] = g->sclk_off_mhz == GTN_NONE ? BPF_NONE : g->sclk_off_mhz;
            cv[BPV_MCLK] = g->mclk_max_mhz == GTN_NONE ? BPF_NONE : g->mclk_max_mhz;
            cv[BPV_POWER] = g->cap_w == GTN_NONE ? BPF_NONE : g->cap_w;
            if (bpf_checked_for(&G->prof, cv, 0, cw, sizeof cw)) bw_checked(&l, G->prof_checked);
            else bw_unchecked_with(&l, cw);
        }
    }
    w->past_suggested_cap = l.past_cap;
    w->above_factory_power = l.above_factory;
    w->override_lact = G->st->lact.running && G->st->gpu[G->idx].svc_allow_lact;   /* (only if confirmed below) */
    if (gtune_plan_check(G->st, G->idx, w, code, sizeof code, msg, sizeof msg) == 1 && strcmp(code, "lact-running")) {
        char *s = g_strdup_printf("The service said: %s", msg);
        info(G, title, "The GPU service would refuse this change, so nothing was sent", bw_refusal_words(code), s, 1);
        g_free(s);
        tool_outcome("not sent: the GPU service would refuse it (%s)", bw_refusal_words(code));
        return;
    }
    if (!confirm(G, title, &l, lead, &ov)) { tool_outcome("cancelled in its dialog: nothing was sent"); return; }   /* Cancel: nothing is sent */
    if (!card_still(G, pci)) { tool_outcome("not sent: the card changed while its dialog was open"); return; }   /* (M13) */
    g = &G->st->gpu[G->idx];
    w->override_lact = ov;
    {   /* the window's first change begins its session: no automatic return possible = typed confirmation, else nothing is sent */
        int nr = 0;
        if (!G->S.open && !strcmp(g->svc_auto_return, "no")) {
            if (!no_return_ok(G, g->svc_auto_why)) { tool_outcome("cancelled (no automatic return was confirmed): nothing was sent"); return; }
            if (!card_still(G, pci)) { tool_outcome("not sent: the card changed while its dialog was open"); return; }
            nr = 1;
        }
        start_job(G, w, 0, nr);
    }
}
static void apply_want(bgui *G, bp_want *w, const char *title, const char *lead)
{
    if (G->idx < 0) return;
    page_hold(G);
    apply_held(G, w, title, lead);
    page_release(G);
}

static void on_apply(GtkButton *b, gpointer d)
{
    bgui *G = d;
    bp_want w;
    (void)b;
    if (G->busy || G->idx < 0) return;
    want_from_rows(G, &w);
    apply_want(G, &w, "Apply", NULL);
}

static void on_factory(GtkButton *b, gpointer d)
{
    bgui *G = d;
    bp_want w;
    (void)b;
    if (G->busy || G->idx < 0) return;
    memset(&w, 0, sizeof w);
    w.reset = 1;
    apply_want(G, &w, "Go back to factory settings", NULL);
}

static void on_start(GtkButton *b, gpointer d)
{
    bgui *G = d;
    const gtune_gpu *g;
    int v[GTV_N], floor;
    char skipped[400] = "", lead[700];
    bp_want w;
    (void)b;
    if (G->busy || G->idx < 0) return;
    g = &G->st->gpu[G->idx];
    if (!gtune_start_get(g, v)) {
        info(G, "Go back to how it was", "Nothing to go back to", "SRS has not changed this card since the PC started.", NULL, 0);
        return;
    }
    if (gtune_is_nvidia(g)) {   /* (3.0) the values that differ, and SRS's own clock lock (put back, or removed) */
        gtune_nv_start_want(g, &w, skipped, sizeof skipped);
        if (!w.has_sclk && !w.has_nvmem && !w.has_power && !w.has_lock && !w.unlock) {
            info(G, "Go back to how it was", skipped[0] ? "This cannot be written back" : "The card is at how it was", skipped[0] ? skipped :
                 "The card already has the values it had before SRS's first change since the PC started.", NULL, skipped[0] != 0);
            return;
        }
        snprintf(lead, sizeof lead, "Going back to the values the card had right before SRS's first change since the PC started. %s", skipped);
        apply_want(G, &w, "Go back to how it was", lead);
        return;
    }
    floor = g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : BP_DEFAULT_FLOOR_MV;
    memset(&w, 0, sizeof w);
    /* every noted OverDrive value is sent, also one the card's file shows already (the file shows the driver's STAGED table);
       only a power limit the card has is left out */
    if (v[GTV_VO] != GTN_NONE) {
        if (v[GTV_VO] < floor) snprintf(skipped, sizeof skipped, "The voltage offset was %+d mV, which is below SRS's floor (%+d mV): SRS cannot write "
                                        "it back. Use \"Go back to LACT's settings\" (if LACT set it) or \"Go back to factory settings\". ", v[GTV_VO], floor);
        else { w.has_vo = 1; w.vo_mv = v[GTV_VO]; }
    }
    if (v[GTV_SCLK] != GTN_NONE) { w.has_sclk = 1; w.sclk_off_mhz = v[GTV_SCLK]; }
    if (v[GTV_MCLK] != GTN_NONE) { w.has_mclk = 1; w.mclk_max_mhz = v[GTV_MCLK]; }
    if (v[GTV_POWER] != GTN_NONE) { w.has_power = 1; w.power_w = v[GTV_POWER]; }
    bw_drop_equal_power(g, &w);
    if (!w.has_vo && !w.has_sclk && !w.has_mclk && !w.has_power) {
        info(G, "Go back to how it was", skipped[0] ? "This cannot be written back" : "The card is at how it was", skipped[0] ? skipped :
             "The card already has the power limit it had before SRS's first change since the PC started, and no other value was noted.",
             NULL, skipped[0] != 0);
        return;
    }
    snprintf(lead, sizeof lead, "Going back to the values the card had right before SRS's first change since the PC started. %s", skipped);
    apply_want(G, &w, "Go back to how it was", lead);
}

/* ------------------------------------------------------------------ 3.0: NVIDIA - the clock lock and the curve (untested on real cards) */
static void on_nv_lock(GtkButton *b, gpointer d)
{
    bgui *G = d;
    GtkWidget *ok = NULL, *dl, *box, *grid, *s1, *s2;
    const gtune_gpu *g;
    bp_want w;
    char t[400];
    (void)b;
    if (G->busy || G->idx < 0) return;
    g = &G->st->gpu[G->idx];
    if (g->nv_clk[0] == GTN_NONE) return;
    dl = dlg_new(G, "Lock the core clock", "_Next", &ok);
    box = dlg_box(dl);
    heading(box, "Lock the core clock between two values", 0, 1);
    snprintf(t, sizeof t, "The card keeps its core clock between the two numbers (it supports %d .. %d MHz). A highest clock below the card's own "
             "top makes it slower and cooler; a lowest clock near the top holds it high even at idle. The next page shows the warning.",
             g->nv_clk[0], g->nv_clk[1]);
    add_text(box, t, 0);
    grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    s1 = gtk_spin_button_new_with_range(g->nv_clk[0], g->nv_clk[1], 1);
    s2 = gtk_spin_button_new_with_range(g->nv_clk[0], g->nv_clk[1], 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s1), g->nv_lock[0] != GTN_NONE ? g->nv_lock[0] : g->nv_clk[0]);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s2), g->nv_lock[1] != GTN_NONE ? g->nv_lock[1] : g->nv_clk[1]);
    gtk_grid_attach(GTK_GRID(grid), lbl("Lowest core clock (MHz):", 0, 0), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), s1, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), lbl("Highest core clock (MHz):", 0, 0), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), s2, 1, 1, 1, 1);
    gtk_box_pack_start(GTK_BOX(box), grid, FALSE, FALSE, 6);
    g_object_ref(s1);   /* (dlg_run destroys the dialog: the two fields are read after it) */
    g_object_ref(s2);
    memset(&w, 0, sizeof w);
    page_hold(G);   /* (M13: the lock goes to the card it was asked for) */
    {
        char pci[sizeof G->pci];
        snprintf(pci, sizeof pci, "%s", g->pci);
        if (dlg_run(G, dl) == GTK_RESPONSE_OK && card_still(G, pci)) {
            w.has_lock = 1;
            w.lock_min_mhz = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(s1));
            w.lock_max_mhz = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(s2));
        }
    }
    g_object_unref(s1);
    g_object_unref(s2);
    if (w.has_lock) apply_want(G, &w, "Lock the core clock", NULL);
    page_release(G);
}

static void on_nv_unlock(GtkButton *b, gpointer d)
{
    bgui *G = d;
    bp_want w;
    (void)b;
    if (G->busy || G->idx < 0) return;
    memset(&w, 0, sizeof w);
    w.unlock = 1;
    apply_want(G, &w, "Remove the core clock lock", NULL);
}

typedef struct { int n; double mv[255], mhz[255]; } nv_curve_t;
static gboolean nv_curve_draw(GtkWidget *w, cairo_t *cr, gpointer d)
{
    nv_curve_t *c = d;
    int W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w), i;
    double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9, L = 60, R = 16, T = 12, B = 36;
    char t[40];
    GdkRGBA fg;
    gtk_style_context_get_color(gtk_widget_get_style_context(w), gtk_widget_get_state_flags(w), &fg);
    for (i = 0; i < c->n; i++) {
        if (c->mv[i] < x0) x0 = c->mv[i];
        if (c->mv[i] > x1) x1 = c->mv[i];
        if (c->mhz[i] < y0) y0 = c->mhz[i];
        if (c->mhz[i] > y1) y1 = c->mhz[i];
    }
    if (c->n < 1) return FALSE;
    if (x1 <= x0) x1 = x0 + 1;
    if (y1 <= y0) y1 = y0 + 1;
    gdk_cairo_set_source_rgba(cr, &fg);
    cairo_set_line_width(cr, 1);
    cairo_move_to(cr, L, T); cairo_line_to(cr, L, H - B); cairo_line_to(cr, W - R, H - B); cairo_stroke(cr);
    cairo_set_font_size(cr, 11);
    snprintf(t, sizeof t, "%.0f MHz", y1); cairo_move_to(cr, 2, T + 10); cairo_show_text(cr, t);
    snprintf(t, sizeof t, "%.0f MHz", y0); cairo_move_to(cr, 2, H - B); cairo_show_text(cr, t);
    snprintf(t, sizeof t, "%.0f mV", x0); cairo_move_to(cr, L, H - B + 16); cairo_show_text(cr, t);
    snprintf(t, sizeof t, "%.0f mV", x1); cairo_move_to(cr, W - R - 50, H - B + 16); cairo_show_text(cr, t);
    cairo_move_to(cr, L + (W - L - R) / 2 - 40, H - 6); cairo_show_text(cr, "voltage (mV) -> clock (MHz)");
    cairo_set_source_rgb(cr, 0.85, 0.45, 0.05);
    cairo_set_line_width(cr, 2);
    for (i = 0; i < c->n; i++) {
        double x = L + (c->mv[i] - x0) / (x1 - x0) * (W - L - R), y = (H - B) - (c->mhz[i] - y0) / (y1 - y0) * (H - B - T);
        if (i) cairo_line_to(cr, x, y); else cairo_move_to(cr, x, y);
    }
    cairo_stroke(cr);
    return FALSE;
}

static void on_nv_curve(GtkButton *b, gpointer d)
{
    bgui *G = d;
    GtkWidget *dl, *box, *da;
    nv_curve_t *c;
    char why[400], t[600];
    int shaped;
    (void)b;
    if (G->idx < 0) return;
    c = g_new0(nv_curve_t, 1);
    c->n = gtune_nv_curve(G->st, G->idx, c->mv, c->mhz, 255, &shaped, why, sizeof why);
    if (c->n < 0) {
        snprintf(t, sizeof t, "The curve cannot be shown: %s.", why);
        info(G, "Voltage / clock curve", "The curve cannot be read", t, bw_refusal_words("curve-unavailable"), 1);
        g_free(c);
        return;
    }
    dl = dlg_new(G, "Voltage / clock curve", NULL, NULL);
    box = dlg_box(dl);
    heading(box, "The card's voltage / clock curve (read only)", 0, 1);
    snprintf(t, sizeof t, "%d points: at each voltage, the clock the card runs. SRS only shows this curve; it cannot change it in this version. "
             "Read through the NVIDIA driver's undocumented NVAPI calls.%s NVIDIA support is untested on real cards: please report what you see.",
             c->n, shaped == 1 ? " Another program shaped this curve (its points carry offsets of their own): SRS writes no clock offset while it is so." : "");
    add_text(box, t, 0);
    da = gtk_drawing_area_new();
    gtk_widget_set_size_request(da, 560, 280);
    g_signal_connect(da, "draw", G_CALLBACK(nv_curve_draw), c);
    gtk_box_pack_start(GTK_BOX(box), da, TRUE, TRUE, 6);
    gtk_widget_show_all(box);
    dlg_run(G, dl);
    g_free(c);
}

static void on_lact(GtkButton *b, gpointer d)
{
    bgui *G = d;
    GtkWidget *ok = NULL, *dl, *box;
    char t[600];
    (void)b;
    if (G->busy || !gtune_lact_can_reapply(G->st, t, sizeof t)) return;
    dl = dlg_new(G, "Go back to LACT's settings", "_Go back to LACT's settings", &ok);
    box = dlg_box(dl);
    heading(box, "Go back to LACT's settings?", 0, 1);
    snprintf(t, sizeof t, "SRS runs LACT's own command as you (lact cli profile set -- %s), so that LACT applies its profile \"%s\" again. "
             "SRS does not change LACT's file and does not restart LACT's service.", G->st->lact.profile, G->st->lact.profile);
    add_text(box, t, 0);
    if (dlg_run(G, dl) == GTK_RESPONSE_OK && !G->busy) start_job(G, NULL, 1, 0);
}

/* ------------------------------------------------------------------ tests: a script drives the page and its dialogs */
static char **g_tscript;
static int g_tline;
static int g_tclick;   /* a click the script queued has not run yet: the next command waits for it */
static int g_twait_profile, g_tstaged;   /* "wait-profile": the script waits until the Profiles page staged a profile here */

static void tdump_w(GtkWidget *w, gpointer d)
{
    FILE *f = d;
    if (!gtk_widget_get_visible(w)) return;
    if (GTK_IS_CHECK_BUTTON(w)) {
        fprintf(f, "  tick: %s [%s]%s\n", gtk_button_get_label(GTK_BUTTON(w)), gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) ? "x" : " ",
                gtk_widget_get_sensitive(w) ? "" : " (greyed)");
        return;
    }
    if (GTK_IS_BUTTON(w)) {
        fprintf(f, "  button: %s%s\n", gtk_button_get_label(GTK_BUTTON(w)) ? gtk_button_get_label(GTK_BUTTON(w)) : "?", gtk_widget_get_sensitive(w) ? "" : " (greyed)");
        return;
    }
    if (GTK_IS_ENTRY(w)) { fprintf(f, "  entry: '%s'\n", gtk_entry_get_text(GTK_ENTRY(w))); return; }
    if (GTK_IS_TEXT_VIEW(w)) {
        GtkTextIter a, e;
        GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w));
        char *t;
        gtk_text_buffer_get_bounds(b, &a, &e);
        t = gtk_text_buffer_get_text(b, &a, &e, FALSE);
        fprintf(f, "  textview: %s\n", t);
        g_free(t);
        return;
    }
    if (GTK_IS_LABEL(w)) {
        const char *t = gtk_label_get_text(GTK_LABEL(w));
        if (t && *t) fprintf(f, "  text: %s\n", t);
        return;
    }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), tdump_w, d);
}

static const char *wlabel(GtkWidget *w) { return w && GTK_IS_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w)) ? gtk_button_get_label(GTK_BUTTON(w)) : "(none)"; }

static void tdump_dialog(void)
{
    GtkWidget *def, *foc;
    if (!g_dlg) { fprintf(g_tlog, "dialog: none\n"); return; }
    def = gtk_window_get_default_widget(GTK_WINDOW(g_dlg));
    foc = gtk_window_get_focus(GTK_WINDOW(g_dlg));
    fprintf(g_tlog, "dialog: %s\n  default: %s\n  focus: %s\n", gtk_window_get_title(GTK_WINDOW(g_dlg)), wlabel(def), wlabel(foc));
    gtk_container_forall(GTK_CONTAINER(g_dlg), tdump_w, g_tlog);
    fprintf(g_tlog, "end dialog\n");
}

static void tdump_page(bgui *G)
{
    static const char *const names[R_N] = { "voltage", "clock", "memory", "power" };
    int i;
    fprintf(g_tlog, "page:\n  agreement: %d\n  card: %s\n  badge: %s [%s]\n  %s\n  %s\n  locked: %d\n  unlock-button: %d\n  tune: %d\n  why: %s\n  pending: %s\n  msg: %s\n",
            gtune_agreement_get(NULL, 0), gtk_label_get_text(GTK_LABEL(G->card)), gtk_label_get_text(GTK_LABEL(G->badge_lbl)),
            gtk_style_context_has_class(gtk_widget_get_style_context(G->badge), "burner-badge") ? "orange" : "normal",
            gtk_label_get_text(GTK_LABEL(G->svc)), gtk_label_get_text(GTK_LABEL(G->lact)), gtk_widget_get_visible(G->locked),
            gtk_widget_get_visible(G->b_unlock), gtk_widget_get_visible(G->tune), gtk_widget_get_visible(G->why) ? gtk_label_get_text(GTK_LABEL(G->why)) : "",
            gtk_label_get_text(GTK_LABEL(G->pending)), gtk_label_get_text(GTK_LABEL(G->msg)));
    for (i = 0; i < R_N; i++) {
        brow *r = &G->row[i];
        fprintf(g_tlog, "  row %s: ok=%d sensitive=%d range=%d..%d %s staged=%d value=%d include=%s note=%s\n", names[i], r->ok, gtk_widget_get_sensitive(r->spin),
                r->lo, r->hi, gtk_label_get_text(GTK_LABEL(r->now)), r->staged, r->val,
                !r->inc ? "none" : gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(r->inc)) ? "x" : "-", gtk_label_get_text(GTK_LABEL(r->note)));
    }
    fprintf(g_tlog, "  buttons: show=%d cancel=%d apply=%d start=%d factory=%d lact=%s\n", gtk_widget_get_sensitive(G->b_show),
            gtk_widget_get_sensitive(G->b_cancel), gtk_widget_get_sensitive(G->b_apply), gtk_widget_get_sensitive(G->b_start),
            gtk_widget_get_sensitive(G->b_factory), !gtk_widget_get_visible(G->b_lact) ? "hidden" : gtk_widget_get_sensitive(G->b_lact) ? "shown" : "shown (greyed)");
    if (gtk_widget_get_visible(G->lact_why)) fprintf(g_tlog, "  lact-why: %s\n", gtk_label_get_text(GTK_LABEL(G->lact_why)));
    fprintf(g_tlog, "  locked-text: %s\n  unlock-sensitive: %d\n", gtk_label_get_text(GTK_LABEL(G->locked_lbl)), gtk_widget_get_sensitive(G->b_unlock));
    fprintf(g_tlog, "  session: %s\n", G->S.open ? "open" : "none");
    fprintf(g_tlog, "  fan: %s\n  fan-buttons: curve=%d zero=%d auto=%d\n", gtk_label_get_text(GTK_LABEL(G->fan_lbl)), gtk_widget_get_sensitive(G->b_fan_curve),
            gtk_widget_get_sensitive(G->b_fan_zero), gtk_widget_get_sensitive(G->b_fan_auto));
    if (gtk_widget_get_visible(G->fan_why)) fprintf(g_tlog, "  fan-why: %s\n", gtk_label_get_text(GTK_LABEL(G->fan_why)));
    {   /* 3.0: the window's width (the tests keep it at most 1600 pixels) and the fan section's */
        GtkWidget *t = gtk_widget_get_toplevel(G->page), *fr = gtk_widget_get_parent(gtk_widget_get_parent(G->fan_lbl));
        int w = 0, h = 0, mn = 0, nat = 0, fm = 0, fn = 0, tm = 0, tn = 0;
        if (GTK_IS_WINDOW(t)) { gtk_window_get_size(GTK_WINDOW(t), &w, &h); gtk_widget_get_preferred_width(t, &mn, &nat); }
        gtk_widget_get_preferred_width(fr, &fm, &fn);
        gtk_widget_get_preferred_width(G->tune, &tm, &tn);
        fprintf(g_tlog, "window width: %d (smallest %d, natural %d)\n  fan-frame width: %d %d, settings width: %d %d\n", w, mn, nat, fm, fn, tm, tn);
    }
    if (gtk_widget_get_visible(G->sessl)) fprintf(g_tlog, "  session-line: %s\n", gtk_label_get_text(GTK_LABEL(G->sessl)));
    if (gtk_widget_get_visible(G->lactl)) fprintf(g_tlog, "  lact-changed: %s\n", gtk_label_get_text(GTK_LABEL(G->lactl)));
    for (i = 0; i < 6; i++) fprintf(g_tlog, "  limit: %s\n", gtk_label_get_text(GTK_LABEL(G->lim[i])));
    fprintf(g_tlog, "  limits-button: %d\n", gtk_widget_get_sensitive(G->b_limits));
    if (gtk_widget_get_visible(G->nvl)) fprintf(g_tlog, "  nvidia-line: %s\n", gtk_label_get_text(GTK_LABEL(G->nvl)));
    if (gtk_widget_get_visible(G->nvbox))
        fprintf(g_tlog, "  nvidia: %s\n  nvidia-buttons: lock=%d unlock=%d curve=%d\n", gtk_label_get_text(GTK_LABEL(G->nv_lock_lbl)),
                gtk_widget_get_sensitive(G->b_nv_lock), gtk_widget_get_sensitive(G->b_nv_unlock), gtk_widget_get_sensitive(G->b_nv_curve));
    fprintf(g_tlog, "  fan-box: %s\n", gtk_widget_get_visible(G->fanbox) ? "shown" : "hidden");
    fprintf(g_tlog, "  amd-only-line: %s\n", gtk_widget_get_visible(G->amd_only) ? "shown" : "hidden");
    fprintf(g_tlog, "  conflicts: %s%s\n", gtk_widget_get_visible(G->confl_box) ? "shown - " : "hidden",   /* (3.0, owner F4) */
            gtk_widget_get_visible(G->confl_box) ? gtk_label_get_text(GTK_LABEL(G->confl_lbl)) : "");
    for (i = 0; i < R_N; i++) fprintf(g_tlog, "  row-title %d: %s\n", i, gtk_label_get_text(GTK_LABEL(G->row[i].titlel)));
    fprintf(g_tlog, "end page\n");
}

static void nth(GtkWidget *w, gpointer d)
{
    void **a = d;   /* a[0] type check fn, a[1] index left (int*), a[2] result */
    if (a[2] || !gtk_widget_get_visible(w)) return;
    if (((gboolean (*)(GtkWidget *))a[0])(w)) { if ((*(int *)a[1])-- == 0) { a[2] = w; return; } }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), nth, d);
}
static gboolean is_entry(GtkWidget *w) { return GTK_IS_ENTRY(w) && !GTK_IS_SPIN_BUTTON(w); }
static gboolean is_tick(GtkWidget *w) { return GTK_IS_CHECK_BUTTON(w); }
static gboolean is_spin(GtkWidget *w) { return GTK_IS_SPIN_BUTTON(w); }
static gboolean is_button(GtkWidget *w) { return GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w); }
static gboolean is_scroller(GtkWidget *w) { return GTK_IS_SCROLLED_WINDOW(w); }
static GtkWidget *find_nth(GtkWidget *top_, gboolean (*fn)(GtkWidget *), int n)
{
    void *a[3];
    a[0] = (void *)fn;
    a[1] = &n;
    a[2] = NULL;
    gtk_container_forall(GTK_CONTAINER(top_), nth, a);
    return a[2];
}

/* the script's click runs from an idle source (the dialog it opens runs while the script goes on). An idle source runs
   only when nothing of higher priority is ready - on a busy PC the script's next 300 ms tick can come first, and the
   next command would see the page before the click (no dialog yet, the box not ticked yet). So the script waits for it:
   g_tclick is cleared just before the click, and a dialog it opens is up before the next tick can run */
static gboolean idle_click(gpointer b) { g_tclick = 0; gtk_button_clicked(GTK_BUTTON(b)); return G_SOURCE_REMOVE; }

/* a screenshot drawn by GTK itself (not read back from the X server, so nothing half-drawn): the dialog that is open,
   else the main window; "shot-page" draws the whole Try a setting page, also the part scrolled out of view */
static void shot(GtkWidget *w, const char *path)
{
    GtkWidget *top = gtk_widget_get_toplevel(w);
    int wd, ht;
    cairo_surface_t *cs;
    cairo_t *cr;
    /* (tests) a layout still pending - the tab's other pages are built and refreshed in the first second, while the script
       already runs - is done first: gtk_widget_draw on a widget whose size is not given out yet is a GTK CRITICAL */
    if (gtk_widget_is_toplevel(top) && GTK_IS_CONTAINER(top)) gtk_container_check_resize(GTK_CONTAINER(top));
    wd = gtk_widget_get_allocated_width(w);
    ht = gtk_widget_get_allocated_height(w);
    if (wd <= 1 || ht <= 1) { fprintf(g_tlog, "shot: nothing to draw\n"); return; }
    cs = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, wd, ht);
    cr = cairo_create(cs);
    gtk_widget_draw(w, cr);
    cairo_destroy(cr);
    if (cairo_surface_write_to_png(cs, path) == CAIRO_STATUS_SUCCESS) fprintf(g_tlog, "shot: %s\n", path);
    else fprintf(g_tlog, "shot: failed\n");
    cairo_surface_destroy(cs);
}

static gboolean script_tick(gpointer d)
{
    bgui *G = d;
    char *l, cmd[32] = "", a1[200] = "", a2[200] = "";
    if (!g_tscript || G->dead) return G_SOURCE_REMOVE;
    if (G->busy || g_tclick || !gtk_widget_get_mapped(G->page)) return G_SOURCE_CONTINUE;
    if (g_twait_profile && !g_tstaged) return G_SOURCE_CONTINUE;
    g_twait_profile = 0;
    if (!(l = g_tscript[g_tline])) { fprintf(g_tlog, "script: end\n"); fflush(g_tlog); exit(0); }
    if (!strncmp(l, "wait-file ", 10) && access(l + 10, F_OK)) return G_SOURCE_CONTINUE;   /* the test made a change of its own yet? */
    if (!strcmp(l, "wait-dialog") && !g_dlg) return G_SOURCE_CONTINUE;   /* (owner F1 / F4) until a dialog is open (after a pkexec run) */
    {   /* 3.0 RTM final fixes (F2 L4 / L52): a screenshot of a window that has no size yet (1 x 1) waits for it, up to about
           6 s (20 ticks), instead of saying "nothing to draw" - a "shot" right after the first "dump" came too early once */
        static int shot_waits, settled;
        GtkWidget *sw = !strncmp(l, "shot ", 5) ? (g_dlg ? g_dlg : gtk_widget_get_toplevel(G->page))
                        : !strncmp(l, "shot-page ", 10) ? gtk_bin_get_child(GTK_BIN(gtk_bin_get_child(GTK_BIN(G->page)))) : NULL;
        if (sw && (gtk_widget_get_allocated_width(sw) <= 1 || gtk_widget_get_allocated_height(sw) <= 1) && shot_waits < 20) { shot_waits++; return G_SOURCE_CONTINUE; }
        /* a window that has just got its size may still be in the middle of its first layout (drawing it then is a GTK
           critical): one more tick after a wait */
        if (sw && shot_waits && !settled) { settled = 1; return G_SOURCE_CONTINUE; }
        shot_waits = settled = 0;
    }
    g_tline++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%31s %199s %199[^\n]", cmd, a1, a2);
    fprintf(g_tlog, "> %s\n", l);
    if (!strcmp(cmd, "dump")) tdump_page(G);
    else if (!strcmp(cmd, "dialog")) tdump_dialog();
    else if (!strcmp(cmd, "refresh")) refresh(G);
    else if (!strcmp(cmd, "wait-file")) fprintf(g_tlog, "wait-file: there\n");
    else if (!strcmp(cmd, "wait-dialog")) fprintf(g_tlog, "wait-dialog: %s\n", gtk_window_get_title(GTK_WINDOW(g_dlg)));
    else if (!strcmp(cmd, "tool-refresh")) gtune_tool_refresh(G->page);   /* (M13) as the window's Refresh and an ended search ask */
    else if (!strcmp(cmd, "report")) {   /* the tab's report beside this page (gui_gtk.c draws it): its badge line */
        GtkWidget *st = gtk_widget_get_parent(G->page), *rp = st && GTK_IS_STACK(st) ? gtk_stack_get_child_by_name(GTK_STACK(st), "report") : NULL;
        GtkWidget *tv = rp && GTK_IS_BIN(rp) ? gtk_bin_get_child(GTK_BIN(rp)) : NULL;
        if (tv && GTK_IS_TEXT_VIEW(tv)) {
            GtkTextIter a, e;
            char *t, *l;
            gtk_text_buffer_get_bounds(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), &a, &e);
            t = gtk_text_buffer_get_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), &a, &e, FALSE);
            l = strstr(t, "Modified From Stock");
            fprintf(g_tlog, "report: %.*s\n", l ? (int)strcspn(l, "\n") : 4, l ? l : "none");
            g_free(t);
        } else fprintf(g_tlog, "report: none\n");
    }
    else if (!strcmp(cmd, "set")) {
        static const char *const names[R_N] = { "voltage", "clock", "memory", "power" };
        int i;
        for (i = 0; i < R_N; i++) if (!strcmp(a1, names[i])) gtk_spin_button_set_value(GTK_SPIN_BUTTON(G->row[i].spin), atof(a2));
    } else if (!strcmp(cmd, "click")) {
        GtkWidget *b = !strcmp(a1, "unlock") ? G->b_unlock : !strcmp(a1, "limits") ? G->b_limits : !strcmp(a1, "show") ? G->b_show : !strcmp(a1, "cancel") ? G->b_cancel :
                       !strcmp(a1, "apply") ? G->b_apply : !strcmp(a1, "start") ? G->b_start : !strcmp(a1, "factory") ? G->b_factory :
                       !strcmp(a1, "lact") ? G->b_lact : !strcmp(a1, "fix-voltage") ? G->row[R_VO].fix :
                       !strcmp(a1, "include-voltage") ? G->row[R_VO].inc : !strcmp(a1, "include-clock") ? G->row[R_SCLK].inc :
                       !strcmp(a1, "include-memory") ? G->row[R_MCLK].inc : !strcmp(a1, "fan-curve") ? G->b_fan_curve :
                       !strcmp(a1, "fan-zero") ? G->b_fan_zero : !strcmp(a1, "fan-auto") ? G->b_fan_auto :
                       !strcmp(a1, "conflicts-off") ? G->b_confl : !strcmp(a1, "nv-lock") ? G->b_nv_lock : !strcmp(a1, "nv-unlock") ? G->b_nv_unlock : !strcmp(a1, "nv-curve") ? G->b_nv_curve : NULL;
        if (!b) fprintf(g_tlog, "click: no button %s\n", a1);
        else if (!gtk_widget_is_sensitive(b) || !gtk_widget_get_visible(b)) fprintf(g_tlog, "click: %s is greyed or hidden\n", a1);
        else { g_tclick = 1; g_idle_add(idle_click, b); }   /* from its own source: the dialog it opens runs while this script goes on */
    } else if (!strcmp(cmd, "dialog-type") || !strcmp(cmd, "dialog-tick")) {
        GtkWidget *w = g_dlg ? find_nth(g_dlg, !strcmp(cmd, "dialog-type") ? is_entry : is_tick, atoi(a1)) : NULL;
        if (!w) fprintf(g_tlog, "%s: nothing to %s\n", cmd, cmd + 7);
        else if (GTK_IS_ENTRY(w)) gtk_entry_set_text(GTK_ENTRY(w), a2);
        else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)));
    } else if (!strcmp(cmd, "dialog-spin")) {   /* 3.0: the Nth spin field of the dialog (the fan curve's points) */
        GtkWidget *w = g_dlg ? find_nth(g_dlg, is_spin, atoi(a1)) : NULL;
        if (!w) fprintf(g_tlog, "dialog-spin: no such field\n");
        else gtk_spin_button_set_value(GTK_SPIN_BUTTON(w), atof(a2));
    } else if (!strcmp(cmd, "dialog-press")) {   /* a button by the start of its label (underscores ignored) */
        int i;
        GtkWidget *w = NULL;
        for (i = 0; g_dlg && (w = find_nth(g_dlg, is_button, i)); i++) {
            char *t = g_strdup(gtk_button_get_label(GTK_BUTTON(w)) ? gtk_button_get_label(GTK_BUTTON(w)) : ""), *p, *q;
            int hit;
            for (p = q = t; *p; p++) if (*p != '_') *q++ = *p;
            *q = 0;
            hit = !strncmp(t, l + strlen("dialog-press "), strlen(l + strlen("dialog-press ")));
            g_free(t);
            if (hit) break;
        }
        if (!w) fprintf(g_tlog, "dialog-press: no such button\n");
        else if (!gtk_widget_is_sensitive(w)) fprintf(g_tlog, "dialog-press: the button is greyed\n");
        else gtk_button_clicked(GTK_BUTTON(w));
    } else if (!strcmp(cmd, "dialog-scroll-end")) {   /* (3.0 phase 10 triple check) the dialog scrolled to its end: the guide's
                                                         picture of the fan curve's points and the typed number */
        GtkWidget *sw = g_dlg ? find_nth(g_dlg, is_scroller, 0) : NULL;
        if (!sw) fprintf(g_tlog, "dialog-scroll-end: no scrolled part\n");
        else {
            GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sw));
            gtk_adjustment_set_value(adj, gtk_adjustment_get_upper(adj) - gtk_adjustment_get_page_size(adj));
            while (gtk_events_pending()) gtk_main_iteration_do(FALSE);
        }
    } else if (!strcmp(cmd, "dialog-enter")) {   /* Enter: the default button */
        if (g_dlg) gtk_window_activate_default(GTK_WINDOW(g_dlg));
    } else if (!strcmp(cmd, "dialog-focus")) {   /* (U1) the keyboard focus into the dialog's a1-th text field */
        GtkWidget *w = g_dlg ? find_nth(g_dlg, is_entry, atoi(a1)) : NULL;
        if (!w) fprintf(g_tlog, "dialog-focus: nothing\n"); else { gtk_widget_grab_focus(w); fprintf(g_tlog, "dialog-focus: the field has the focus\n"); }
    } else if (!strcmp(cmd, "key")) {   /* (U1) a key pressed on the dialog (Return, KP_Enter, Escape), as the keyboard sends it */
        guint kv = gdk_keyval_from_name(a1);
        if (!g_dlg || !gtk_widget_get_window(g_dlg) || kv == GDK_KEY_VoidSymbol) fprintf(g_tlog, "key: no dialog or no such key\n");
        else {
            GdkKeymapKey *kk = NULL;
            gint nk = 0, j;
            GdkDisplay *dsp = gtk_widget_get_display(g_dlg);
            gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(dsp), kv, &kk, &nk);
            for (j = 0; j < 2; j++) {
                GdkEvent *ev = gdk_event_new(j ? GDK_KEY_RELEASE : GDK_KEY_PRESS);
                ev->key.window = g_object_ref(gtk_widget_get_window(g_dlg));
                ev->key.send_event = TRUE;
                ev->key.time = GDK_CURRENT_TIME;
                ev->key.keyval = kv;
                ev->key.hardware_keycode = nk ? (guint16)kk[0].keycode : 0;
                gdk_event_set_device(ev, gdk_seat_get_keyboard(gdk_display_get_default_seat(dsp)));
                gtk_main_do_event(ev);
                gdk_event_free(ev);
                if (!g_dlg) break;   /* the dialog went */
            }
            g_free(kk);
            fprintf(g_tlog, "key: %s sent - the dialog is %s\n", a1, g_dlg ? "still up" : "gone");
        }
    } else if (!strcmp(cmd, "shot")) shot(g_dlg ? g_dlg : gtk_widget_get_toplevel(G->page), a1);
    else if (!strcmp(cmd, "shot-page")) shot(gtk_bin_get_child(GTK_BIN(gtk_bin_get_child(GTK_BIN(G->page)))), a1);
    else if (!strcmp(cmd, "quit")) { fprintf(g_tlog, "script: quit\n"); fflush(g_tlog); exit(0); }
    else if (!strcmp(cmd, "wait-profile")) g_twait_profile = 1;   /* the next line runs after the Profiles page staged a profile here */
    else if (!strcmp(cmd, "hold")) {   /* the script ends here, the window stays (its session's heartbeat goes on): the test kills it */
        fprintf(g_tlog, "script: holding\n");
        fflush(g_tlog);
        g_tscript = NULL;
        return G_SOURCE_REMOVE;
    }
    else fprintf(g_tlog, "script: unknown command %s\n", cmd);
    fflush(g_tlog);
    return G_SOURCE_CONTINUE;
}

/* (owner, Quick tune is the tab's first page now) the page this script drives is shown - once, while the tab still shows
   the page it opens on (Quick tune). Not when another page's script runs in the same window: that script shows its own
   page itself (Profiles' "show"; its Apply... switches to this page), and taking the tab away from it would stop it */
static gboolean script_show(gpointer d)
{
    bgui *G = d;
    static int tries;
    GtkWidget *st = G->dead ? NULL : gtk_widget_get_parent(G->page);
    const char *vis;
    if (G->dead) return G_SOURCE_REMOVE;
    if (!st || !GTK_IS_STACK(st) || !gtk_widget_get_visible(G->page) || !(vis = gtk_stack_get_visible_child_name(GTK_STACK(st))))
        return ++tries < 100 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;   /* (the tab is not built or shown yet: look again) */
    if (g_tlog) { fprintf(g_tlog, "tab: opened on %s\n", vis); fflush(g_tlog); }   /* (L11: an NVIDIA card's tab opens on Try a setting) */
    if (!strcmp(vis, "quick")) gtk_stack_set_visible_child(GTK_STACK(st), G->page);
    return G_SOURCE_REMOVE;
}
static void script_start(bgui *G)
{
    const char *s = getenv("SRS_TEST_BURNER_SCRIPT"), *lg = getenv("SRS_TEST_BURNER_LOG"), *t = getenv("SRS_TESTING");
    char *txt = NULL;
    /* only in a test: never with the real /sys or the real service socket (RTM review L60: an absolute made-up root) */
    if (!s || !lg || !t || strcmp(t, "1") || !gtd_test_hooks_ok(1)) return;
    if (!g_file_get_contents(s, &txt, NULL, NULL) || !(g_tlog = fopen(lg, "w"))) { g_free(txt); return; }
    g_tscript = g_strsplit(txt, "\n", -1);
    g_free(txt);
    g_timeout_add(300, script_tick, G);
    if (!getenv("SRS_TEST_PROFILE_SCRIPT") && !getenv("SRS_TEST_SEARCH_SCRIPT") && !getenv("SRS_TEST_QUICK_SCRIPT"))
        g_timeout_add(100, script_show, G);   /* (owner, Quick tune is the tab's first page now) the page its script drives is shown */
}

#define LOCKED_TEXT "GPU tuning is locked. Changing a graphics card's voltage, clocks or power limit can freeze the PC, lose work and, above " \
                    "all with a raised power limit, overheat or damage the card, its power cables and the power supply. Read the agreement and " \
                    "accept it once to unlock the controls (the Report beside this page works without it)."
/* ------------------------------------------------------------------ the page */
static void on_destroy(GtkWidget *w, gpointer d)
{
    bgui *G = d;
    (void)w;
    G->dead = 1;
    if (G->hb) { g_source_remove(G->hb); G->hb = 0; }
    if (G->S.open && !G->busy && G->st) { gtune_session_end(G->st, &G->S, 0); session_keep(G); }   /* closed on purpose: the card keeps its values */
    maybe_free(G);   /* now, or when its last dialog or change has ended */
}

int gtune_tool_end_session(GtkWidget *page)
{
    bgui *G = page ? g_object_get_data(G_OBJECT(page), "bgui") : NULL;
    if (!G || !G->S.open || G->busy || !G->st) return 0;
    if (G->hb) { g_source_remove(G->hb); G->hb = 0; }
    gtune_session_end(G->st, &G->S, 0);
    session_keep(G);
    refresh_later(G);   /* (not under an open dialog of the page: M13) */
    return 1;
}

static gboolean idle_apply(gpointer d) { bgui *G = d; if (!G->dead && !G->busy && !G->hold) on_apply(NULL, G); return G_SOURCE_REMOVE; }

int gtune_tool_stage(GtkWidget *page, const char *pci, const int v[4], int open_apply, const void *profv, char *why, size_t n)
{
    const bpf_profile *prof = profv;
    const char *checked_by = prof && prof->checked ? prof->checked_by : NULL;
    bgui *G = page ? g_object_get_data(G_OBJECT(page), "bgui") : NULL;
    static const char *const words[R_N] = { "voltage offset", "core clock offset", "memory clock", "power limit" };
    char w[400];
    int i;
    if (!G || G->dead) { snprintf(why, n, "the Try a setting page is not there"); return -1; }
    if (G->busy) { snprintf(why, n, "a change on Try a setting is still running: wait until it is done"); return -1; }
    if (G->hold) { snprintf(why, n, "a dialog of Try a setting is open: close it first"); return -1; }   /* (M13) */
    if (!G->st || G->idx < 0 || strcmp(G->pci, pci)) { snprintf(why, n, "Try a setting does not show this profile's card (PCI %s)", pci); return -1; }
    if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) { snprintf(why, n, "accept the GPU tuning agreement first (Unlock GPU tuning... on Try a setting)"); return -1; }
    if (!gtune_can_write(G->st, G->idx, w, sizeof w)) { snprintf(why, n, "nothing can be changed now: %s", w); return -1; }
    for (i = 0; i < R_N; i++) {   /* first: every value must fit its row exactly (a slider would quietly clamp it) */
        const brow *r = &G->row[i];
        if (v[i] == GTN_NONE) continue;
        if (!r->ok) { snprintf(why, n, "the %s cannot be changed on this card", words[i]); return -1; }
        if (v[i] < r->lo || v[i] > r->hi) { snprintf(why, n, "the profile's %s (%d) is outside what Try a setting allows here (%d to %d): the limits or the card changed", words[i], v[i], r->lo, r->hi); return -1; }
    }
    rows_fill(G);   /* every staged change of the page is dropped first: only the profile's values go */
    for (i = 0; i < R_N; i++) {
        brow *r = &G->row[i];
        if (v[i] == GTN_NONE) continue;
        G->setting = 1;
        gtk_adjustment_set_value(r->adj, v[i]);
        G->setting = 0;
        r->pin = 1;
        if (r->inc) { G->setting = 1; gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(r->inc), TRUE); G->setting = 0; }
        row_update(G, r);
    }
    pending_update(G);
    snprintf(G->prof_checked, sizeof G->prof_checked, "%s", checked_by ? checked_by : "");
    if (prof) G->prof = *prof; else memset(&G->prof, 0, sizeof G->prof);
    for (i = 0; i < 4; i++) G->prof_v[i] = v[i];
    g_tstaged = 1;
    if (open_apply) g_idle_add(idle_apply, G);   /* the page's own Apply...: its warning dialog, nothing sent before Apply in it */
    return 0;
}

int gtune_tool_press(GtkWidget *page, const char *what, char *why, size_t n)
{
    bgui *G = page ? g_object_get_data(G_OBJECT(page), "bgui") : NULL;
    GtkWidget *b;
    if (!G || G->dead) { snprintf(why, n, "the Try a setting page is not there"); return -1; }
    b = !strcmp(what, "start") ? G->b_start : !strcmp(what, "factory") ? G->b_factory : !strcmp(what, "limits") ? G->b_limits :
        !strcmp(what, "lact") ? G->b_lact : !strcmp(what, "unlock") ? G->b_unlock : NULL;
    if (!b) { snprintf(why, n, "Try a setting has no such button"); return -1; }
    if (G->busy) { snprintf(why, n, "a change on Try a setting is still running: wait until it is done"); return -1; }
    if (G->hold) { snprintf(why, n, "a dialog of Try a setting is open: close it first"); return -1; }
    if (!gtk_widget_get_visible(b) || !gtk_widget_is_sensitive(b)) {
        const char *w = G->why && gtk_widget_get_visible(G->why) ? gtk_label_get_text(GTK_LABEL(G->why)) : "";
        if (b == G->b_lact && G->lact_why && gtk_widget_get_visible(G->lact_why)) w = gtk_label_get_text(GTK_LABEL(G->lact_why));
        snprintf(why, n, "%s", w && *w ? w : !gtune_agreement_get(NULL, 0) ? "accept the GPU tuning agreement first (Unlock GPU tuning... on Try a setting)" :
                 "it cannot be used now (Try a setting greys it)");
        return -1;
    }
    gtk_button_clicked(GTK_BUTTON(b));
    return 0;
}

GtkWidget *gtune_tool_dialog(void) { return g_dlg; }

unsigned gtune_tool_outcome(char *text, size_t n)
{
    if (text && n) snprintf(text, n, "%s", g_tout);
    return g_tout_seq;
}

int gtune_tool_busy(GtkWidget *page)
{
    bgui *G = page ? g_object_get_data(G_OBJECT(page), "bgui") : NULL;
    return G && !G->dead && G->busy;
}

void gtune_tool_refresh(GtkWidget *page)
{
    bgui *G = page ? g_object_get_data(G_OBJECT(page), "bgui") : NULL;
    if (G && !G->dead) refresh_later(G);   /* (while a dialog of the page runs: when it is closed - M13) */
}

GtkWidget *gtune_tool_new(void (*changed)(int modified, gpointer data), gpointer data)
{
    bgui *G = g_new0(bgui, 1);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6), *h, *grid, *fr, *lb;
    int i;
    static brow proto[R_N] = {
        { .key = "voltage", .title = "Lower the voltage (voltage offset)", .plain = "Less heat and power; too low makes the card unstable.", .unit = "mV", .sign = 1 },
        { .key = "clock", .title = "Raise the clock (core clock offset)", .plain = "More speed; too high freezes or crashes.", .unit = "MHz", .sign = 1 },
        { .key = "memory", .title = "Video memory speed (memory clock)", .plain = "Faster memory; too fast gets SLOWER, not faster.", .unit = "MHz", .sign = 0 },
        { .key = "power", .title = "Power limit", .plain = "How much power the card may draw. Above factory: risk to the card, its cables and the power supply.", .unit = "W", .sign = 0 },
    };
    css_once();
    G->changed = changed;
    G->data = data;
    G->last_mod = -2;
    G->idx = -1;
    gtk_container_set_border_width(GTK_CONTAINER(v), 12);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), v);
    G->page = sw;
    g_object_set_data(G_OBJECT(sw), "bgui", G);

    /* the card, the service, LACT */
    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
    G->card = lbl("", 0, 0);
    cls(G->card, "burner-section", 1);
    G->svc = lbl("", 0, 0);
    G->lact = lbl("", 0, 0);
    gtk_box_pack_start(GTK_BOX(h), G->card, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->svc, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->lact, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), h, FALSE, FALSE, 0);
    /* the badge: an orange bar whenever the card's values differ from the driver's defaults; it cannot be hidden */
    G->badge = gtk_event_box_new();
    G->badge_lbl = lbl("", 0, 1);
    gtk_widget_set_tooltip_text(G->badge, "Read from the card itself (voltage offset, core clock offset, power limit against the driver's "
                                          "defaults), whoever set them: SRS, LACT or another program. It cannot be switched off.");
    gtk_container_add(GTK_CONTAINER(G->badge), G->badge_lbl);
    gtk_box_pack_start(GTK_BOX(v), G->badge, FALSE, FALSE, 4);
    /* 3.0: the yellow line under an NVIDIA card's name (design 4.8) */
    G->nvl = lbl("NVIDIA tuning in this version has not been tested on real hardware - untested: no NVIDIA card was ever used to build or "
                 "test it. Please report what you see. The warnings are the same as for AMD cards; the power limit never goes above factory.", 0, 1);
    cls(G->nvl, "burner-orange", 1);
    gtk_box_pack_start(GTK_BOX(v), G->nvl, FALSE, FALSE, 2);
    G->sessl = lbl("", 0, 1);
    gtk_widget_set_tooltip_text(G->sessl, "SRS's GPU service keeps what the driver's table showed at this window's first change. If the window "
                                          "stops answering, the service tries to put that back by itself - through all its checks (\"Test anyway\" "
                                          "only if the session began with it), retrying for at most 1 hour while it cannot write.");
    gtk_box_pack_start(GTK_BOX(v), G->sessl, FALSE, FALSE, 0);
    G->lactl = lbl("", 0, 1);
    cls(G->lactl, "burner-red", 1);
    gtk_box_pack_start(GTK_BOX(v), G->lactl, FALSE, FALSE, 0);
    /* 3.0, owner F4: programs that conflict with SRS's GPU service (Tux Burner's service): the line and Switch them off... */
    G->confl_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    G->confl_lbl = lbl("", 0, 1);
    cls(G->confl_lbl, "burner-orange", 1);
    G->b_confl = btn("Switch them off...", "!burner-conflicts-off", "Switch off the services of the programs that conflict with SRS's GPU "
                     "service (systemctl disable --now, one administrator password). Their files and settings are kept.", G_CALLBACK(on_conflicts_off), G);
    gtk_widget_set_valign(G->b_confl, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(G->confl_box), G->confl_lbl, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(G->confl_box), G->b_confl, FALSE, FALSE, 0);
    gtk_widget_set_no_show_all(G->confl_box, TRUE);
    gtk_widget_show(G->confl_lbl);
    gtk_widget_show(G->b_confl);
    gtk_box_pack_start(GTK_BOX(v), G->confl_box, FALSE, FALSE, 2);

    /* MNEMONIC-MENU: benchmarks-page (the SRS Burner tab's Try a setting page shares the window with the tab bar and the launchers:
       only S is free, so the other buttons have no Alt+letter) */
    /* locked: the agreement first */
    G->locked = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    lb = G->locked_lbl = lbl(LOCKED_TEXT, 0, 1);
    gtk_box_pack_start(GTK_BOX(G->locked), lb, FALSE, FALSE, 0);
    G->b_unlock = btn("Unlock GPU tuning...", "!burner-unlock", "Show the GPU tuning agreement (at your own risk). Unlocking needs a tick "
                      "and typing " BURNER_AGREEMENT_WORDS "; Cancel is the default.", G_CALLBACK(on_unlock), G);
    gtk_widget_set_halign(G->b_unlock, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(G->locked), G->b_unlock, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), G->locked, FALSE, FALSE, 0);

    /* unlocked: the settings */
    G->tune = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    G->why = lbl("", 0, 1);
    cls(G->why, "burner-orange", 1);
    gtk_box_pack_start(GTK_BOX(G->tune), G->why, FALSE, FALSE, 0);
    /* 3.0: the Limits box goes BELOW the settings (beside them the page made the window 1734 pixels wide; the tests keep
       it at most 1600) */
    h = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    fr = gtk_frame_new("Settings  (nothing changes until you press Apply)");
    grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 14);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 10);
    for (i = 0; i < R_N; i++) { G->row[i] = proto[i]; row_new(G, grid, i * 5, &G->row[i]); }
    lb = G->amd_only = lbl("Exact clock floor / ceiling: greyed - needs a patched kernel (see the guide). Memory fast timings: greyed - not "
                           "possible on Linux (no driver support).", 0, 1);
    gtk_widget_set_no_show_all(lb, TRUE);
    gtk_widget_show(lb);
    cls(lb, "dim-label", 1);
    gtk_widget_set_margin_top(lb, 10);
    gtk_grid_attach(GTK_GRID(grid), lb, 0, R_N * 5, 3, 1);
    gtk_container_add(GTK_CONTAINER(fr), grid);
    gtk_box_pack_start(GTK_BOX(h), fr, TRUE, TRUE, 0);
    fr = gtk_frame_new("Limits");
    grid = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 10);
    for (i = 0; i < 6; i++) {
        G->lim[i] = lbl("", 0, 1);
        gtk_label_set_width_chars(GTK_LABEL(G->lim[i]), 30);
        gtk_label_set_max_width_chars(GTK_LABEL(G->lim[i]), 30);
        gtk_box_pack_start(GTK_BOX(grid), G->lim[i], FALSE, FALSE, 0);
    }
    G->lim[6] = lbl("", 0, 1);
    cls(G->lim[6], "dim-label", 1);
    gtk_label_set_width_chars(GTK_LABEL(G->lim[6]), 30);
    gtk_label_set_max_width_chars(GTK_LABEL(G->lim[6]), 30);
    gtk_box_pack_start(GTK_BOX(grid), G->lim[6], FALSE, FALSE, 6);
    /* (owner F1: "the gui needs to make it easier to override lact") the limits and Test anyway, moved from here with the
       administrator password - the same srs-burnerd --set-limit, its strong warning and the typed I ACCEPT */
    G->b_limits = btn("Limits and LACT...", "!burner-limits", "Show srs-burnerd's limits and change them: the undervolt floor, the core clock "
                      "ceiling and whether \"Test anyway\" may be used while LACT runs. Needs the administrator password; moving a limit "
                      "past its default shows a strong warning and asks you to type I ACCEPT first.", G_CALLBACK(on_limits), G);
    gtk_widget_set_halign(G->b_limits, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(grid), G->b_limits, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(fr), grid);
    gtk_box_pack_start(GTK_BOX(h), fr, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(G->tune), h, FALSE, FALSE, 0);

    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    G->pending = lbl("", 0, 0);
    G->b_show = btn("_Show what would change", "!burner-show", "What SRS's GPU service would write for the staged values, in its order and by "
                    "its checks. Nothing is written and nothing is sent but two read questions.", G_CALLBACK(on_show), G);
    G->b_cancel = btn("Cancel changes", "!burner-cancel", "Put every row back to the card's present value. Nothing is sent.", G_CALLBACK(on_cancel_changes), G);
    G->b_apply = btn("Apply...", "!burner-apply", "Show the warning for every staged change; the change is sent to SRS's GPU service only after "
                     "you confirm it (Cancel is the default).", G_CALLBACK(on_apply), G);
    gtk_box_pack_start(GTK_BOX(h), G->pending, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->b_show, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->b_cancel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->b_apply, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(G->tune), h, FALSE, FALSE, 4);
    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    G->b_start = btn("Go back to how it was...", "!burner-start", "The values the card had right before SRS's first change since the PC "
                     "started (with the same warnings). A value outside SRS's limits cannot be written back.", G_CALLBACK(on_start), G);
    G->b_factory = btn("Go back to factory settings...", "!burner-factory", "The driver's own reset, then the factory power limit. Asks "
                       "first (Cancel is the default).", G_CALLBACK(on_factory), G);
    G->b_lact = btn("Go back to LACT's settings...", "!burner-lact", "Runs LACT's own command as you, so that LACT applies its profile "
                    "again. Only while LACT runs; SRS never edits LACT's file.", G_CALLBACK(on_lact), G);
    gtk_widget_set_no_show_all(G->b_lact, TRUE);
    gtk_box_pack_start(GTK_BOX(h), G->b_start, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->b_factory, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->b_lact, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(G->tune), h, FALSE, FALSE, 0);
    /* 3.0: NVIDIA - the clock lock and the curve (read only); shown only for an NVIDIA card */
    G->nvbox = gtk_frame_new("NVIDIA: clock lock and voltage / clock curve (untested on real cards)");
    grid = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 8);
    G->nv_lock_lbl = lbl("", 0, 1);
    gtk_box_pack_start(GTK_BOX(grid), G->nv_lock_lbl, FALSE, FALSE, 0);
    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    G->b_nv_lock = btn("Lock the core clock...", "!burner-nv-lock", "Keep the core clock between two values (inside the clocks the card supports), "
                       "with a warning; Cancel is the default.", G_CALLBACK(on_nv_lock), G);
    G->b_nv_unlock = btn("Remove the lock...", "!burner-nv-unlock", "The card's own clock control back (NVIDIA's reset of the locked clocks).",
                         G_CALLBACK(on_nv_unlock), G);
    G->b_nv_curve = btn("Voltage / clock curve...", "!burner-nv-curve", "Show the card's voltage / clock curve, as SRS's GPU service reads it. "
                        "Read only: SRS does not change it.", G_CALLBACK(on_nv_curve), G);
    gtk_box_pack_start(GTK_BOX(h), G->b_nv_lock, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->b_nv_unlock, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->b_nv_curve, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(grid), h, FALSE, FALSE, 0);
    {
        GtkWidget *u = lbl("The searches (Find for me) are planned for NVIDIA cards in a later version. The fan of an NVIDIA card is not changed by "
                           "SRS. Profiles and the start-up profile are for AMD cards in this version.", 0, 1);
        cls(u, "dim-label", 1);
        gtk_box_pack_start(GTK_BOX(grid), u, FALSE, FALSE, 0);
    }
    gtk_container_add(GTK_CONTAINER(G->nvbox), grid);
    gtk_box_pack_start(GTK_BOX(G->tune), G->nvbox, FALSE, FALSE, 4);
    /* 3.0: the fan (design 4.2: "Fan [ Fan curve... ] [x] Fans may stop when cool"); never while LACT or CoolerControl run */
    fr = G->fanbox = gtk_frame_new("Fan");
    grid = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 8);
    G->fan_lbl = lbl("", 0, 1);
    gtk_widget_set_tooltip_text(G->fan_lbl, "As the card's OverDrive fan files show it (the curve is on the hotspot temperature). The driver does "
                                            "not say whether the card's firmware runs this curve now or its own automatic control.");
    gtk_box_pack_start(GTK_BOX(grid), G->fan_lbl, FALSE, FALSE, 0);
    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    G->b_fan_curve = btn("Fan curve...", "!burner-fan-curve", "Set the card's fan curve (every point, inside SRS's fan rules: a safe minimum, full speed at "
                         "85 C or lower), with a large warning; you type the temperature where it reaches full speed. Cancel is the default.",
                         G_CALLBACK(on_fan_curve), G);
    G->b_fan_zero = btn("Fans may stop when cool...", "!burner-fan-zero", "Zero RPM on or off, and its stop temperature (50 C or lower).",
                        G_CALLBACK(on_fan_zero), G);
    G->b_fan_auto = btn("Fans back to automatic...", "!burner-fan-auto", "The card's own fan curve and zero-RPM setting back.", G_CALLBACK(on_fan_auto), G);
    gtk_box_pack_start(GTK_BOX(h), G->b_fan_curve, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->b_fan_zero, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), G->b_fan_auto, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(grid), h, FALSE, FALSE, 0);
    G->fan_why = lbl("", 0, 1);
    cls(G->fan_why, "dim-label", 1);
    gtk_box_pack_start(GTK_BOX(grid), G->fan_why, FALSE, FALSE, 0);
    {
        GtkWidget *u = lbl("Go back to how it was and the tuning session's automatic return do not change the fan - except on a card marked "
                           "fan-staged (a fan curve change that did not finish), where the automatic return first puts the card's own "
                           "automatic fan back. Go back to factory settings puts the card's own fan settings back too.", 0, 1);
        cls(u, "dim-label", 1);
        gtk_box_pack_start(GTK_BOX(grid), u, FALSE, FALSE, 0);
    }
    gtk_container_add(GTK_CONTAINER(fr), grid);
    gtk_box_pack_start(GTK_BOX(G->tune), fr, FALSE, FALSE, 4);
    /* MNEMONIC-END */
    G->lact_why = lbl("", 0, 1);
    cls(G->lact_why, "dim-label", 1);
    gtk_box_pack_start(GTK_BOX(G->tune), G->lact_why, FALSE, FALSE, 0);
    G->msg = lbl("", 0, 1);
    gtk_box_pack_start(GTK_BOX(G->tune), G->msg, FALSE, FALSE, 0);
    G->agreed = lbl("", 0, 1);
    cls(G->agreed, "dim-label", 1);
    gtk_box_pack_start(GTK_BOX(G->tune), G->agreed, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), G->tune, FALSE, FALSE, 0);
    g_signal_connect(sw, "destroy", G_CALLBACK(on_destroy), G);
    gtk_widget_show_all(sw);
    /* what refresh() shows or hides stays so when the tab shows its page with gtk_widget_show_all */
    gtk_widget_set_no_show_all(G->locked, TRUE);
    gtk_widget_set_no_show_all(G->tune, TRUE);
    gtk_widget_set_no_show_all(G->why, TRUE);
    gtk_widget_set_no_show_all(G->lact_why, TRUE);
    gtk_widget_set_no_show_all(G->sessl, TRUE);
    gtk_widget_set_no_show_all(G->lactl, TRUE);
    gtk_widget_set_no_show_all(G->fan_why, TRUE);
    gtk_widget_set_no_show_all(G->nvl, TRUE);
    gtk_widget_set_no_show_all(G->nvbox, TRUE);
    gtk_widget_set_no_show_all(G->fanbox, TRUE);
    for (i = 0; i < R_N; i++) { gtk_widget_set_no_show_all(G->row[i].note, TRUE); gtk_widget_set_no_show_all(G->row[i].fix, TRUE); }
    refresh(G);
    script_start(G);
    return sw;
}
