/* gpu_tune_profile_gui.c - the SRS Burner tab's "Profiles" page (SRS 3.0, design 4.7): the user's profiles
 * (burner_profile.c) and the start-up profile that SRS's GPU service keeps (burnerd_boot.c).
 *
 *   - Apply... never sends anything itself: it stages the profile's values on Try a setting (every other staged change
 *     dropped) and opens that page's own Apply... dialog - the per-change warnings, typed confirmations past a rated
 *     limit, the LACT question, the tuning session - so a profile is applied exactly like values set by hand;
 *   - Save current values as..., Import a search result... (ONLY the value the search found; checked when its final
 *     check passed), Rename..., the tier, Delete..., Import from Tux Burner... (read only, never "checked") change the
 *     user's own files only, each after a dialog whose default button is Cancel;
 *   - Save for LACT... writes a NEW file of SRS's own (~/.local/share/srs/lact-export) after showing its path and every
 *     line; LACT's own file is only read (to refuse a name it has) and never written, LACT is never restarted;
 *   - Use at start-up... (checked profiles only, none past a rated limit) shows the large warning and needs its tick
 *     box; then the service keeps it and SRS writes the autostart entry; Stop using at start-up removes both.
 * In a sandbox the parts that need SRS's GPU service are greyed with the reason.
 *
 * Tests (tests/burner-profile-gui-test.sh): SRS_TEST_PROFILE_SCRIPT=FILE drives the page and its dialogs line by line
 * and SRS_TEST_PROFILE_LOG=FILE gets what they show; only with SRS_TESTING=1, a made-up /sys (SRS_TEST_SYSFS_ROOT) and a
 * test socket (SRS_BURNERD_SOCKET), never on the real system.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "gpu_tune_gui.h"
#include "burner_agree.h"
#include "burner_profile.h"
#include "burner_warn.h"
#include "gpu_tune.h"
#include "gpu_tune_gui_dlg.h"
#include "burner_live.h"
#include "gpu_tune_run.h"
#include "runenv.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { C_NAME, C_CARD, C_VO, C_SCLK, C_MCLK, C_POWER, C_TIER, C_CHECKED, C_START, C_N };

typedef struct {
    GtkWidget *page, *tool, *startup, *msg, *sbx, *tv, *tier;
    GtkWidget *b_apply, *b_save, *b_result, *b_rename, *b_delete, *b_lact, *b_start, *b_stop, *b_tux, *b_refresh, *b_launch;
    GtkListStore *m;
    gtune_status *st;
    bpf_profile *pv;
    int np, dead, hold, filling;
} pgui;

static GtkWidget *g_pdlg;           /* the dialog that is open now (tests read it) */
static FILE *g_plog;
static char **g_pscript;
static int g_pline, g_pclick;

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
static GtkWindow *top(pgui *P) { GtkWidget *t = gtk_widget_get_toplevel(P->page); return GTK_IS_WINDOW(t) ? GTK_WINDOW(t) : NULL; }
static void say(pgui *P, int orange, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static char g_psaid[2000];          /* (owner, Quick tune) the page's last message: gtune_profiles_offer hands it on */
static int g_psaid_orange;
static void say(pgui *P, int orange, const char *fmt, ...)
{
    char b[2000];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    snprintf(g_psaid, sizeof g_psaid, "%s", b);
    g_psaid_orange = orange;
    if (P->dead) {   /* (RTM review M14: the page went with its window under a dialog - its label is gone) */
        if (g_plog) { fprintf(g_plog, "message (the page is gone, not shown): %s\n", b); fflush(g_plog); }
        return;
    }
    gtk_label_set_text(GTK_LABEL(P->msg), b);
    cls(P->msg, "burner-orange", orange);
    gtk_widget_set_visible(P->msg, b[0] != 0);
}

/* ------------------------------------------------------------------ dialogs (default button: Cancel)
   RTM review M7 / M14: gtd_run watches the caller's pointer *dl - a dialog destroyed with its window sets it to NULL and
   answers Cancel. The caller reads the dialog's fields only after OK (the dialog is still there then), and ends it with
   gtd_end(&dl), which destroys it only if it is still there */
static int dlg_run(pgui *P, GtkWidget **dl)
{
    int r = gtd_run(dl, &P->hold, &g_pdlg);
    return P->dead ? GTK_RESPONSE_CANCEL : r;
}
static GtkWidget *dlg_new(pgui *P, const char *title, const char *ok, int danger, GtkWidget **box)
{
    GtkWidget *d = gtk_dialog_new_with_buttons(title, top(P), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, NULL, NULL);
    GtkWidget *c = gtk_dialog_add_button(GTK_DIALOG(d), "Cancel", GTK_RESPONSE_CANCEL), *okb = gtk_dialog_add_button(GTK_DIALOG(d), ok, GTK_RESPONSE_OK);
    if (danger) cls(okb, "destructive-action", 1);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    gtk_widget_set_can_default(c, TRUE);
    gtk_widget_grab_default(c);
    gtk_window_set_default_size(GTK_WINDOW(d), 760, -1);
    g_object_set_data(G_OBJECT(d), "cancel", c);
    g_object_set_data(G_OBJECT(d), "ok", okb);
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
static GtkWidget *entry(GtkWidget *box, const char *label, const char *text)
{
    GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *e = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(h), lbl(label, 0), FALSE, FALSE, 0);
    gtk_entry_set_text(GTK_ENTRY(e), text ? text : "");
    gtk_entry_set_max_length(GTK_ENTRY(e), 64);
    gtk_entry_set_width_chars(GTK_ENTRY(e), 40);
    gtk_box_pack_start(GTK_BOX(h), e, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), h, FALSE, FALSE, 4);
    return e;
}

/* ------------------------------------------------------------------ the list */
static const char *val(char *b, size_t n, int v, const char *unit, int sign)
{
    if (v == BPF_NONE) snprintf(b, n, "-");
    else snprintf(b, n, sign ? "%+d %s" : "%d %s", v, unit);
    return b;
}

/* the service keeps a start-up profile of this name (the same file) for this card, and it is this user's. The turn-off
   before a rename or a delete goes by this alone (a file edited by hand must not leave the service with a record for a
   profile that is gone) */
static int startup_named(const pgui *P, const bpf_profile *p)
{
    const gtune_svc *sv = P->st ? &P->st->svc : NULL;
    return sv && sv->boot_have && sv->boot_yours && bpf_same_file(sv->boot_name, p->name) && !strcmp(sv->boot_pci, p->pci);
}
/* ... and it holds this profile's four values: what the list marks as the start-up profile */
static int is_startup(const pgui *P, const bpf_profile *p)
{
    int i;
    if (!startup_named(P, p)) return 0;
    for (i = 0; i < BPV_N; i++) if ((p->v[i] == BPF_NONE ? GTN_NONE : p->v[i]) != P->st->svc.boot_v[i]) return 0;
    return 1;
}
/* the service and the cards, read again right before a button acts (the command line may have changed the start-up
   profile since the list was filled); the list itself is not rebuilt */
static void restat(pgui *P)
{
    g_free(P->st);
    P->st = g_new0(gtune_status, 1);
    gtune_read(P->st, 0);
}

static int sel(pgui *P)
{
    GtkTreeModel *m;
    GtkTreeIter it;
    char *name = NULL;
    int i, k = -1;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(P->tv)), &m, &it)) return -1;
    gtk_tree_model_get(m, &it, C_NAME, &name, -1);
    for (i = 0; name && i < P->np; i++) if (!strcmp(P->pv[i].name, name)) k = i;
    g_free(name);
    return k;
}

static int card_of(pgui *P, const bpf_profile *p)   /* the card of the profile in this PC (all four ids), -1 = none */
{
    int g = P->st ? gtune_find_pci(P->st, p->pci) : -1;
    const gtune_gpu *c = g >= 0 ? &P->st->gpu[g] : NULL;
    return c && p->vid == c->vendor_id && p->did == c->device_id && p->svid == c->sub_vendor && p->sdid == c->sub_device ? g : -1;
}

static void buttons_update(pgui *P)
{
    int k = sel(P), sandbox = srs_runenv_get()->sandbox != 0, svc = P->st && P->st->svc.state == GSD_RUNNING;
    const bpf_profile *p = k >= 0 ? &P->pv[k] : NULL;
    const char *tip;
    gtk_widget_set_sensitive(P->b_apply, p && !sandbox);
    gtk_widget_set_sensitive(P->b_rename, p != NULL);
    gtk_widget_set_sensitive(P->b_delete, p != NULL);
    gtk_widget_set_sensitive(P->b_lact, p != NULL);
    gtk_widget_set_sensitive(P->b_launch, p != NULL);
    gtk_widget_set_sensitive(P->tier, p != NULL);
    gtk_widget_set_sensitive(P->b_start, p && p->checked && !sandbox && svc);
    tip = !p ? "Choose a profile first." : sandbox ? "Not possible inside a sandbox: SRS's GPU service is out of reach." : !svc ? "SRS's GPU service is not running." :
          !p->checked ? "Only a checked profile (it passed SRS's final check: a search result) can be used at start-up." :
          "Apply this profile after every start of the PC, once you have logged in (it shows a warning first).";
    gtk_widget_set_tooltip_text(P->b_start, tip);
    /* also when the service cannot be asked: the autostart entry alone can still be removed (as the command line does) */
    gtk_widget_set_sensitive(P->b_stop, !sandbox && ((P->st && P->st->svc.boot_have && svc) || bpf_autostart_exists()));
    if (p) {
        P->filling = 1;
        gtk_combo_box_set_active(GTK_COMBO_BOX(P->tier), p->tier);
        P->filling = 0;
    }
}

static void refresh(pgui *P)
{
    char why[300], vals[5][40], stline[1200];
    const gtune_svc *sv;
    int i, broken = 0;
    g_free(P->st);
    P->st = g_new0(gtune_status, 1);
    gtune_read(P->st, 0);
    free(P->pv);
    P->pv = NULL;
    P->np = 0;
    if (bpf_list(&P->pv, &P->np, &broken, why, sizeof why)) say(P, 1, "The profiles cannot be read: %s", why);
    gtk_list_store_clear(P->m);
    for (i = 0; i < P->np; i++) {
        const bpf_profile *p = &P->pv[i];
        GtkTreeIter it;
        const char *start = is_startup(P, p) ? (P->st->svc.boot_on ? "yes" : "OFF") : startup_named(P, p) ? "other values" : "";
        gtk_list_store_append(P->m, &it);
        gtk_list_store_set(P->m, &it, C_NAME, p->name, C_CARD, p->pci, C_VO, val(vals[0], 40, p->v[BPV_VO], "mV", 1),
                           C_SCLK, val(vals[1], 40, p->v[BPV_SCLK], "MHz", 1), C_MCLK, val(vals[2], 40, p->v[BPV_MCLK], "MHz", 0),
                           C_POWER, val(vals[3], 40, p->v[BPV_POWER], "W", 0), C_TIER, bpf_tier_label(p->tier),
                           C_CHECKED, p->checked ? p->checked_by : p->checked_by[0] ? p->checked_by : "not checked", C_START, start, -1);
    }
    sv = &P->st->svc;
    if (srs_runenv_get()->sandbox)
        snprintf(stline, sizeof stline, "Start-up profile: not available inside the %s sandbox (SRS does not use its GPU service from in here). "
                 "The profiles themselves can be kept and saved for LACT.", srs_runenv_get()->sb_name);
    else if (sv->state != GSD_RUNNING) snprintf(stline, sizeof stline, "Start-up profile: SRS's GPU service cannot be asked (%s).", sv->msg[0] ? sv->msg : "not running");
    else if (!sv->boot_have) snprintf(stline, sizeof stline, "Start-up profile: none (off). Nothing is applied when the PC starts.");
    else if (sv->boot_on)
        snprintf(stline, sizeof stline, "Start-up profile: \"%s\" - applied once after each start of the PC, after you log in (skipped while LACT runs or is set to start). %s%s%s",
                 sv->boot_name, sv->boot_last[0] ? "Last: " : "", sv->boot_last,
                 gtune_lact_startup() ? "\nLACT runs (or is set to start) on this PC: the start-up profile is SKIPPED every time while that is so. "
                                        "Use Save for LACT... and let LACT apply the values instead." : "");
    else snprintf(stline, sizeof stline, "Start-up profile: \"%s\" is TURNED OFF: %s. Nothing is applied when the PC starts until you choose Use at start-up... again.",
                  sv->boot_name, sv->boot_why[0] ? sv->boot_why : "(no reason given)");
    if (!srs_runenv_get()->sandbox && sv->state == GSD_RUNNING && sv->unclean) {
        size_t l = strlen(stline);
        snprintf(stline + l, sizeof stline - l, "\nNote: SRS's GPU service found, when it started, that the PC went down without shutting down after SRS had changed the "
                 "graphics card. A start-up profile that is on is skipped once, in this start of the PC, and stays on.");
    }
    gtk_label_set_text(GTK_LABEL(P->startup), stline);
    cls(P->startup, "burner-orange", sv->boot_have && !sv->boot_on);
    if (srs_runenv_get()->sandbox) {
        gtune_can_write(P->st, gtune_pick(P->st), why, sizeof why);
        gtk_label_set_text(GTK_LABEL(P->sbx), why);
    }
    gtk_widget_set_visible(P->sbx, srs_runenv_get()->sandbox != 0);
    if (broken) say(P, 1, "%d file%s in %s could not be read as a profile and %s left out.", broken, broken == 1 ? "" : "s", bpf_dir(why, sizeof why, 0), broken == 1 ? "is" : "are");
    else if (bpf_list_more()) say(P, 1, "%d more profile file%s in %s %s not read: SRS lists at most %d profiles.", bpf_list_more(), bpf_list_more() == 1 ? "" : "s",
                                  bpf_dir(why, sizeof why, 0), bpf_list_more() == 1 ? "was" : "were", BPF_MAX);
    buttons_update(P);
}

static void on_sel(GtkTreeSelection *s, gpointer d) { (void)s; buttons_update(d); }
static void on_refresh(GtkButton *b, gpointer d) { (void)b; say(d, 0, "%s", ""); refresh(d); }

static void bind(bpf_profile *p, const gtune_gpu *g)
{
    snprintf(p->pci, sizeof p->pci, "%s", g->pci);
    p->vid = g->vendor_id; p->did = g->device_id; p->svid = g->sub_vendor; p->sdid = g->sub_device;
    snprintf(p->card_name, sizeof p->card_name, "%s", g->name);
}

/* the start-up profile is kept by name: renaming or deleting it turns it off first. 0 = done (or it was not it) */
static int startup_off_if(pgui *P, const bpf_profile *p)
{
    gtune_boot_answer a;
    restat(P);
    if (!startup_named(P, p)) return 0;
    if (gtune_boot_clear(P->st, &a)) { say(P, 1, "\"%s\" is your start-up profile, and SRS's GPU service could not turn it off (%s). Nothing was changed.", p->name, a.msg); return -1; }
    bpf_autostart_remove();
    return 1;
}

/* ------------------------------------------------------------------ the buttons */
static void on_apply(GtkButton *b, gpointer d)
{
    pgui *P = d;
    int k = sel(P), v[4], i;
    char why[600];
    GtkWidget *stk;
    (void)b;
    if (k < 0) return;
    if (card_of(P, &P->pv[k]) < 0) { say(P, 1, "\"%s\" is for another card (PCI %s with other ids, or a card that is not in this PC). SRS never applies a profile to another card.", P->pv[k].name, P->pv[k].pci); return; }
    for (i = 0; i < 4; i++) v[i] = P->pv[k].v[i] == BPF_NONE ? GTN_NONE : P->pv[k].v[i];
    stk = gtk_widget_get_parent(P->tool);
    if (stk && GTK_IS_STACK(stk)) gtk_stack_set_visible_child(GTK_STACK(stk), P->tool);   /* the page whose Apply asks */
    if (gtune_tool_stage(P->tool, P->pv[k].pci, v, 1, &P->pv[k], why, sizeof why)) {
        if (stk && GTK_IS_STACK(stk)) gtk_stack_set_visible_child(GTK_STACK(stk), P->page);
        say(P, 1, "\"%s\" cannot be applied now: %s.", P->pv[k].name, why);
        return;
    }
    if (P->pv[k].checked) {   /* 3.0 phase 8 triple check: said here too, not only in the Apply dialog */
        const gtune_gpu *gg = &P->st->gpu[card_of(P, &P->pv[k])];
        int cv[BPV_N];
        char cw[400];
        cv[BPV_VO] = gg->vo_mv == GTN_NONE ? BPF_NONE : gg->vo_mv;
        cv[BPV_SCLK] = gg->sclk_off_mhz == GTN_NONE ? BPF_NONE : gg->sclk_off_mhz;
        cv[BPV_MCLK] = gg->mclk_max_mhz == GTN_NONE ? BPF_NONE : gg->mclk_max_mhz;
        cv[BPV_POWER] = gg->cap_w == GTN_NONE ? BPF_NONE : gg->cap_w;
        if (!bpf_checked_for(&P->pv[k], cv, 0, cw, sizeof cw)) {
            say(P, 1, "\"%s\" is staged on Try a setting, but this apply counts as NOT checked: %s. Its Apply dialog says so with every warning.",
                P->pv[k].name, cw);
            return;
        }
    }
    say(P, 0, "\"%s\" is staged on Try a setting; its Apply dialog shows every warning. Nothing is sent before Apply there.", P->pv[k].name);
}

static void save_dialog(pgui *P, bpf_profile *pp, int g, const char *lead, const char *t);
static void on_save(GtkButton *b, gpointer d)
{
    pgui *P = d;
    bpf_profile p;
    char t[40];
    int g = P->st ? gtune_pick(P->st) : -1, i;
    time_t now = time(NULL);
    struct tm tm;
    (void)b;
    if (g >= 0 && gtune_is_nvidia(&P->st->gpu[g])) { say(P, 1, "Profiles are for AMD cards in this version (SRS's NVIDIA support is untested on real cards)."); return; }
    if (g < 0 || P->st->gpu[g].od != 1) { say(P, 1, "SRS cannot read settings it could change on this card."); return; }
    memset(&p, 0, sizeof p);
    for (i = 0; i < BPV_N; i++) p.v[i] = BPF_NONE;
    bind(&p, &P->st->gpu[g]);
    if (P->st->gpu[g].vo_mv != GTN_NONE) p.v[BPV_VO] = P->st->gpu[g].vo_mv;
    if (P->st->gpu[g].sclk_off_mhz != GTN_NONE) p.v[BPV_SCLK] = P->st->gpu[g].sclk_off_mhz;
    if (P->st->gpu[g].mclk_max_mhz != GTN_NONE) p.v[BPV_MCLK] = P->st->gpu[g].mclk_max_mhz;
    if (P->st->gpu[g].cap_w != GTN_NONE) p.v[BPV_POWER] = P->st->gpu[g].cap_w;
    snprintf(p.source, sizeof p.source, "card");
    snprintf(p.checked_by, sizeof p.checked_by, "not checked (the card's values when it was saved)");
    localtime_r(&now, &tm);
    strftime(t, sizeof t, "card %Y%m%d %H%M", &tm);
    save_dialog(P, &p, g, "SRS saves the values the card has now as a new profile (a file of yours; nothing on the card changes).", t);
}
/* the Save dialog for the values of *pp (the card g): the name, the tier; then the file */
static void save_dialog(pgui *P, bpf_profile *pp, int g, const char *lead, const char *t)
{
    bpf_profile p = *pp;
    GtkWidget *dl, *box, *e, *tc;
    char name[80], why[300], vals[300];
    int i;
    bpf_values_text(&p, vals, sizeof vals);
    dl = dlg_new(P, "Save current values as a profile", "Save", 0, &box);
    dpar(box, "", lead, 0);
    dpar(box, "Card:", P->st->gpu[g].name, 0);
    dpar(box, "Values:", vals, 0);
    if (p.checked) {   /* (Quick tune: a search result whose final check passed - and what it was checked with) */
        char ck[700];
        bpf_checked_text(&p, ck, sizeof ck);
        dpar(box, "Checked:", ck, 0);
    } else dpar(box, "", "It is NOT checked: only a search result whose final check passed is. It can be applied with every warning, but not used at start-up.", 1);
    e = entry(box, "Name", t);
    tc = gtk_combo_box_text_new();
    for (i = BPT_NONE; i <= BPT_PERFORMANCE; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(tc), i == BPT_NONE ? "No tier" : bpf_tier_label(i));
    gtk_combo_box_set_active(GTK_COMBO_BOX(tc), 0);
    gtk_box_pack_start(GTK_BOX(box), tc, FALSE, FALSE, 2);
    if (dlg_run(P, &dl) != GTK_RESPONSE_OK) { gtd_end(&dl); say(P, 0, "Cancelled. Nothing was saved."); return; }
    snprintf(name, sizeof name, "%s", gtk_entry_get_text(GTK_ENTRY(e)));
    p.tier = gtk_combo_box_get_active(GTK_COMBO_BOX(tc));
    if (p.tier < 0) p.tier = BPT_NONE;
    gtd_end(&dl);
    snprintf(p.name, sizeof p.name, "%.48s", name);
    if (!bpf_name_ok(name, why, sizeof why) || bpf_save(&p, 0, why, sizeof why)) { say(P, 1, "Not saved: %s.", why); return; }
    refresh(P);
    say(P, 0, "Saved \"%s\". Nothing on the card was changed.", p.name);
}

/* the result records, newest first; the dialog shows what the chosen one sets, and changes with the choice */
static int cmp_desc(const void *a, const void *b) { return strcmp(*(char *const *)b, *(char *const *)a); }
typedef struct { GtkWidget *cb, *sets, *chk, *ne, *ok; char dir[400]; } res_dlg;
/* the factory power limit of the card a result is for, read now (BPF_NONE = not known); asked only for a power limit */
static int res_factory(const bpf_profile *p)
{
    int f = p->v[BPV_POWER] != BPF_NONE ? gtune_factory_w(p->pci, p->vid, p->did, p->svid, p->sdid) : GTN_NONE;
    return f == GTN_NONE ? BPF_NONE : f;
}
static void res_preview(GtkComboBox *c, gpointer d)
{
    res_dlg *R = d;
    char *ch = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(R->cb)), path[700], why[300], vals[300], *t;
    bpf_profile p;
    (void)c;
    snprintf(path, sizeof path, "%s/%s.json", R->dir, ch ? ch : "");
    g_free(ch);
    t = bpf_slurp(path, BPF_MAX_FILE, NULL);
    if (!t || bpf_from_result(t, NULL, &p, why, sizeof why) ||
        !bpf_result_power_ok(&p, res_factory(&p), why, sizeof why)) {   /* (a power limit: never above the card's factory limit) */
        gtk_label_set_text(GTK_LABEL(R->sets), t ? why : "this result cannot be read");
        gtk_label_set_text(GTK_LABEL(R->chk), "");
        gtk_widget_set_sensitive(R->ok, FALSE);
    } else {
        char line[600];
        bpf_values_text(&p, vals, sizeof vals);
        snprintf(line, sizeof line, "It sets: %s (for %s, PCI %s). Nothing else.", vals, p.card_name[0] ? p.card_name : "the card", p.pci);
        gtk_label_set_text(GTK_LABEL(R->sets), line);
        if (p.checked) {   /* (3.0 phase 8 triple check: and what it was checked with) */
            char wt[200];
            bpf_with_text(&p, wt, sizeof wt);
            snprintf(line, sizeof line, "Checked: %s. Checked with: %s - with other values on the card, applying it counts as not checked.", p.checked_by, wt);
        } else snprintf(line, sizeof line, "Checked: NOT checked (no passed final check): it cannot be used at start-up");
        gtk_label_set_text(GTK_LABEL(R->chk), line);
        cls(R->chk, "burner-orange", !p.checked);
        gtk_entry_set_text(GTK_ENTRY(R->ne), p.name);
        gtk_widget_set_sensitive(R->ok, TRUE);
    }
    free(t);
}
static void on_result(GtkButton *b, gpointer d)
{
    pgui *P = d;
    char why[300], *names[64], path[700], *t;
    int n = 0, i, k;
    DIR *dd;
    struct dirent *e;
    GtkWidget *dl, *box;
    res_dlg R;
    bpf_profile p;
    (void)b;
    memset(&R, 0, sizeof R);
    if ((dd = opendir(gtr_results_dir(R.dir, sizeof R.dir)))) {
        while ((e = readdir(dd)) && n < 64) {
            size_t l = strlen(e->d_name);
            if (l > 5 && e->d_name[0] != '.' && !strcmp(e->d_name + l - 5, ".json") && !gtr_run_is_test(e->d_name))   /* (never a Quick tune test) */
                names[n++] = g_strndup(e->d_name, l - 5);
        }
        closedir(dd);
    }
    if (!n) { say(P, 0, "No search result is kept yet (a search - Find a safe undervolt, Find a safe overclock, Find best efficiency, Find best VRAM speed - keeps one when it has a suggestion)."); return; }
    qsort(names, (size_t)n, sizeof names[0], cmp_desc);
    dl = dlg_new(P, "Import a search result", "Save as profile", 0, &box);
    dpar(box, "", "A search result (Find a safe undervolt, Find a safe overclock, Find best efficiency, Find best VRAM speed) becomes a profile. It sets ONLY the value the search found: the other values the card had "
                  "during the search are not part of it. Nothing on the card changes.", 0);
    R.cb = gtk_combo_box_text_new();
    for (i = 0; i < n; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(R.cb), names[i]);
    gtk_box_pack_start(GTK_BOX(box), R.cb, FALSE, FALSE, 2);
    R.sets = lbl("", 1);
    R.chk = lbl("", 1);
    gtk_box_pack_start(GTK_BOX(box), R.sets, FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(box), R.chk, FALSE, FALSE, 2);
    R.ne = entry(box, "Name", "");
    R.ok = g_object_get_data(G_OBJECT(dl), "ok");
    g_signal_connect(R.cb, "changed", G_CALLBACK(res_preview), &R);
    gtk_combo_box_set_active(GTK_COMBO_BOX(R.cb), 0);
    k = dlg_run(P, &dl);
    if (k == GTK_RESPONSE_OK) {   /* the result chosen now, read again */
        char *ch = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(R.cb)), name[80];
        snprintf(name, sizeof name, "%s", gtk_entry_get_text(GTK_ENTRY(R.ne)));
        snprintf(path, sizeof path, "%s/%s.json", R.dir, ch ? ch : "");
        g_free(ch);
        if (!(t = bpf_slurp(path, BPF_MAX_FILE, NULL)) || bpf_from_result(t, name, &p, why, sizeof why) || !bpf_result_power_ok(&p, res_factory(&p), why, sizeof why))
            say(P, 1, "Not saved: %s.", t ? why : "the result cannot be read");
        else {
            snprintf(p.origin, sizeof p.origin, "%s", path);
            if (bpf_save(&p, 0, why, sizeof why)) say(P, 1, "Not saved: %s.", why);
            else { refresh(P); say(P, 0, "Saved \"%s\" (%s). Nothing on the card was changed.", p.name, p.checked ? "checked" : "not checked"); }
        }
        free(t);
    } else say(P, 0, "Cancelled. Nothing was saved.");
    gtd_end(&dl);
    for (i = 0; i < n; i++) g_free(names[i]);
}

static void on_rename(GtkButton *b, gpointer d)
{
    pgui *P = d;
    int k = sel(P);
    GtkWidget *dl, *box, *e;
    char name[80], why[300], old[BPF_NAME_MAX + 1];
    (void)b;
    if (k < 0) return;
    snprintf(old, sizeof old, "%s", P->pv[k].name);
    dl = dlg_new(P, "Rename the profile", "Rename", 0, &box);
    restat(P);
    dpar(box, "", startup_named(P, &P->pv[k]) ? "This is your start-up profile: renaming it turns the start-up profile off (choose Use at start-up... again afterwards)." :
                  "Only the name changes; nothing on the card changes.", startup_named(P, &P->pv[k]));
    e = entry(box, "New name", old);
    if (dlg_run(P, &dl) != GTK_RESPONSE_OK) { gtd_end(&dl); return; }
    snprintf(name, sizeof name, "%s", gtk_entry_get_text(GTK_ENTRY(e)));
    gtd_end(&dl);
    if (!bpf_name_ok(name, why, sizeof why)) { say(P, 1, "Not renamed: %s.", why); return; }
    /* the new name first: the start-up profile is not turned off for a rename that cannot be done */
    if (!bpf_same_file(old, name) && bpf_exists(name)) { say(P, 1, "Not renamed: a profile named \"%s\" exists already. Nothing was changed.", name); return; }
    if (startup_off_if(P, &P->pv[k]) < 0) return;
    if (bpf_rename(old, name, why, sizeof why)) { say(P, 1, "Not renamed: %s.", why); refresh(P); return; }
    refresh(P);
    say(P, 0, "Renamed \"%s\" to \"%s\".", old, name);
}

static void on_tier(GtkComboBox *c, gpointer d)
{
    pgui *P = d;
    int k = sel(P), t = gtk_combo_box_get_active(c);
    char why[300];
    if (P->filling || k < 0 || t < 0 || t == P->pv[k].tier) return;
    P->pv[k].tier = t;
    if (bpf_save(&P->pv[k], 1, why, sizeof why)) say(P, 1, "The tier was not saved: %s.", why);
    else say(P, 0, "The tier of \"%s\" is now %s (a label only: it changes nothing on the card).", P->pv[k].name, bpf_tier_label(t));
    refresh(P);
}

static void on_delete(GtkButton *b, gpointer d)
{
    pgui *P = d;
    int k = sel(P);
    GtkWidget *dl, *box;
    char why[300], name[BPF_NAME_MAX + 1];
    (void)b;
    if (k < 0) return;
    snprintf(name, sizeof name, "%s", P->pv[k].name);
    dl = dlg_new(P, "Delete the profile", "Delete", 1, &box);
    dpar(box, "", "SRS deletes the profile's file. Nothing on the card changes.", 0);
    dpar(box, "Profile:", name, 0);
    restat(P);
    if (startup_named(P, &P->pv[k])) dpar(box, "", "This is your start-up profile: it is turned off first.", 1);
    if (dlg_run(P, &dl) != GTK_RESPONSE_OK) { gtd_end(&dl); return; }
    gtd_end(&dl);
    if (startup_off_if(P, &P->pv[k]) < 0) return;
    if (bpf_delete(name, why, sizeof why)) say(P, 1, "Not deleted: %s.", why);
    else say(P, 0, "Deleted \"%s\". Nothing on the card was changed.", name);
    refresh(P);
}

/* Save for LACT: the entry SRS would write, for the dialog */
typedef struct { pgui *P; bpf_profile p; GtkWidget *e, *path, *text, *err, *ok; char key[200], want[200], fan[4000]; int other, has_fan; } lact_dlg;
static void lact_preview(GtkEditable *ed, gpointer d)
{
    lact_dlg *L = d;
    const char *n = gtk_entry_get_text(GTK_ENTRY(L->e));
    char dir[400], path[600], when[40], *frag = g_malloc(8192), e[300] = "";
    char lkey[200], lwhy[400];
    time_t t = time(NULL);
    struct tm tm;
    int i;
    (void)ed;
    localtime_r(&t, &tm);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
    snprintf(path, sizeof path, "%s/%s.yaml", bpf_lact_dir(dir, sizeof dir, 0), n);
    if (!bpf_lact_name_ok(n)) snprintf(e, sizeof e, "A LACT name that SRS writes must have 1 to 64 characters from a-z A-Z 0-9 - _ . and must not start with - or .");
    /* LACT's own file, read again at every change of the name (read only): every name it has is compared */
    if (!e[0] && (i = gtune_lact_name_taken(n, L->want, lkey, sizeof lkey, NULL, lwhy, sizeof lwhy))) {
        if (i < 0) snprintf(e, sizeof e, "%.280s.", lwhy);
        else snprintf(e, sizeof e, "LACT already has a profile named \"%s\": SRS never writes over one of LACT's profiles.", n);
    }
    if (!e[0] && !access(path, F_OK)) snprintf(e, sizeof e, "%s exists already: choose another name.", path);
    {   /* shown with ~ for the home folder (screenshots and shared screens) */
        const char *h = getenv("HOME");
        size_t hl = h ? strlen(h) : 0;
        char shown[620];
        if (hl > 1 && !strncmp(path, h, hl) && path[hl] == '/') snprintf(shown, sizeof shown, "~%s", path + hl);
        else snprintf(shown, sizeof shown, "%s", path);
        gtk_label_set_text(GTK_LABEL(L->path), shown);
    }
    if (bpf_lact_fragment(&L->p, bpf_lact_name_ok(n) ? n : "name", L->key, L->has_fan ? L->fan : NULL, when, frag, 8192)) frag[0] = 0;
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(L->text)), frag, -1);
    gtk_label_set_text(GTK_LABEL(L->err), e);
    gtk_widget_set_visible(L->err, e[0] != 0);
    gtk_widget_set_sensitive(L->ok, !e[0]);
    g_free(frag);
}

static void lact_dialog(pgui *P, const bpf_profile *prof);
static void on_lact(GtkButton *b, gpointer d)
{
    pgui *P = d;
    int k = sel(P);
    (void)b;
    if (k < 0) return;
    lact_dialog(P, &P->pv[k]);
}
/* Save for LACT for the values of *prof (a profile of the list, or Quick tune's plan) */
static void lact_dialog(pgui *P, const bpf_profile *prof)
{
    int k, g;
    lact_dlg L;
    GtkWidget *dl, *box, *sw;
    char day[16], ln[80], why[1200], code[32], dir[400], path[600], when[40], *frag;
    time_t t = time(NULL);
    struct tm tm;
    memset(&L, 0, sizeof L);
    L.P = P;
    L.p = *prof;
    if ((g = card_of(P, &L.p)) < 0) { say(P, 1, "\"%s\" is for a card that is not in this PC, so SRS cannot check its values against the card's ranges. Nothing was written.", L.p.name); return; }
    {   /* SRS's own tests, as if LACT did not run and with no confirmation: a value SRS itself would not write, a power
           limit above factory and a clock offset above the suggested limit are not handed to LACT either */
        bp_want w;
        memset(&w, 0, sizeof w);
        if (L.p.v[BPV_VO] != BPF_NONE) { w.has_vo = 1; w.vo_mv = L.p.v[BPV_VO]; }
        if (L.p.v[BPV_SCLK] != BPF_NONE) { w.has_sclk = 1; w.sclk_off_mhz = L.p.v[BPV_SCLK]; }
        if (L.p.v[BPV_MCLK] != BPF_NONE) { w.has_mclk = 1; w.mclk_max_mhz = L.p.v[BPV_MCLK]; }
        if (L.p.v[BPV_POWER] != BPF_NONE) { w.has_power = 1; w.power_w = L.p.v[BPV_POWER]; }
        if (gtune_export_check(P->st, g, &w, code, sizeof code, why, sizeof why)) {
            say(P, 1, "SRS does not write these values into a LACT entry (%s): %s. Nothing was written.", code, why);
            return;
        }
    }
    bpf_lact_key(&L.p, L.want, sizeof L.want);
    if (gtune_lact_name_taken(NULL, L.want, L.key, sizeof L.key, &L.other, why, sizeof why) < 0) { say(P, 1, "%s. Nothing was written.", why); return; }
    if (!L.key[0]) snprintf(L.key, sizeof L.key, "%s", L.want);
    /* the owner's decision of 2026-11-28: the fan block of LACT's main settings for this card, copied unchanged */
    if ((L.has_fan = gtune_lact_fan(L.key, L.fan, sizeof L.fan)) < 0) {
        say(P, 1, "SRS cannot read the fan settings of this card in /etc/lact/config.yaml (not written the way LACT writes it, or too long), "
                  "so it cannot copy them. Nothing was written.");
        return;
    }
    localtime_r(&t, &tm);
    strftime(day, sizeof day, "%Y%m%d", &tm);
    bpf_lact_default_name(&L.p, day, ln, sizeof ln);
    dl = dlg_new(P, "Save for LACT", "Write this file", 0, &box);
    dpar(box, "", "SRS writes a NEW file of its own with a LACT profile of these values. It does not change LACT's settings file and does "
                  "not restart LACT: you add the profile to LACT yourself (the file says how), and LACT then applies it. Not yet tried with a "
                  "real LACT: keep a copy of LACT's settings file, and put it back if LACT does not start or does not show the profile.", 0);
    dpar(box, "Fan:", L.has_fan ? "the fan settings of LACT's main settings for this card (fan_control_enabled, fan_control_settings, pmfw_options) "
                                  "are copied unchanged, so choosing this profile in LACT keeps the fan as it is now." :
                                  "LACT's main settings have none for this card, so the entry has none: while it is chosen LACT leaves the fan to "
                                  "the card (its own automatic fan curve).", 0);
    if (L.other) {   /* (RTM review L74) */
        snprintf(why, sizeof why, "LACT's settings file also has an entry for ANOTHER card at PCI %s (other ids - an earlier card in that slot?). "
                                  "SRS does not use it: this entry is for this card's own ids (%s).", L.p.pci, L.key);
        dpar(box, "Note:", why, 0);
    }
    L.e = entry(box, "LACT profile name", ln);
    dpar(box, "File:", "", 0);
    L.path = lbl("", 0);
    gtk_label_set_selectable(GTK_LABEL(L.path), TRUE);
    gtk_box_pack_start(GTK_BOX(box), L.path, FALSE, FALSE, 0);
    L.text = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(L.text), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(L.text), TRUE);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(sw, -1, 260);
    gtk_container_add(GTK_CONTAINER(sw), L.text);
    gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 4);
    L.err = lbl("", 1);
    cls(L.err, "burner-orange", 1);
    gtk_box_pack_start(GTK_BOX(box), L.err, FALSE, FALSE, 2);
    L.ok = g_object_get_data(G_OBJECT(dl), "ok");
    g_signal_connect(L.e, "changed", G_CALLBACK(lact_preview), &L);
    gtk_widget_set_no_show_all(L.err, TRUE);
    lact_preview(NULL, &L);
    if (dlg_run(P, &dl) != GTK_RESPONSE_OK) { gtd_end(&dl); say(P, 0, "Cancelled. Nothing was written."); return; }
    snprintf(ln, sizeof ln, "%s", gtk_entry_get_text(GTK_ENTRY(L.e)));
    gtd_end(&dl);
    if (!bpf_lact_name_ok(ln)) { say(P, 1, "Not written: \"%s\" is not a LACT name SRS writes.", ln); return; }
    /* LACT's file once more, now (it may have got that name while the dialog was open) */
    if ((k = gtune_lact_name_taken(ln, L.want, NULL, 0, NULL, why, sizeof why))) {
        if (k < 0) say(P, 1, "Not written: %s.", why);
        else say(P, 1, "Not written: LACT already has a profile named \"%s\".", ln);
        return;
    }
    strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
    frag = g_malloc(8192);
    if (bpf_lact_fragment(&L.p, ln, L.key, L.has_fan ? L.fan : NULL, when, frag, 8192)) { g_free(frag); say(P, 1, "Not written: the entry cannot be made."); return; }
    k = gtune_lact_backup();   /* a copy of LACT's file as it is now (the LACT fingerprint), as before every change */
    snprintf(path, sizeof path, "%s/%s.yaml", bpf_lact_dir(dir, sizeof dir, 1), ln);
    if (bpf_write_file(path, frag, 1)) say(P, 1, "Not written: %s %s.", path, errno == EEXIST ? "exists already" : strerror(errno));
    else say(P, 0, "Written: %s. SRS changed nothing of LACT's. To use it, add the lines under \"profiles:\" to LACT's settings file as the administrator "
                   "(keep a copy of it first) and choose the profile \"%s\" in LACT. Not yet tried with a real LACT: if LACT does not start or does "
                   "not show the profile, put your copy back.%s", path, ln,
             k ? " (SRS could not keep its own copy of LACT's settings file.)" : "");
    g_free(frag);
}

static void on_tick(GtkToggleButton *t, gpointer ok) { gtk_widget_set_sensitive(GTK_WIDGET(ok), gtk_toggle_button_get_active(t)); }

static void on_start(GtkButton *b, gpointer d)
{
    pgui *P = d;
    int k = sel(P), g, i, v[GTV_N], rc;
    bpf_profile p;
    GtkWidget *dl, *box, *tick, *ok;
    gtune_boot_answer a;
    char why[600], vals[300], *w, *par, *save = NULL, *exe;
    (void)b;
    if (k < 0) return;
    p = P->pv[k];
    restat(P);
    if (!p.checked) { say(P, 1, "\"%s\" is not checked: only a profile that passed SRS's final check can be used at start-up.", p.name); return; }
    if ((g = card_of(P, &p)) < 0) { say(P, 1, "\"%s\" is for a card that is not in this PC (or another card is at its address).", p.name); return; }
    if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) { say(P, 1, "Accept the GPU tuning agreement first (Unlock GPU tuning... on Try a setting)."); return; }
    if (!gtune_can_write(P->st, g, why, sizeof why)) { say(P, 1, "Nothing can be changed now: %s", why); return; }
    {   /* none past a rated limit: no typed confirmation is ever implied at start-up */
        bp_want ww;
        bw_list l;
        memset(&ww, 0, sizeof ww);
        if (p.v[BPV_VO] != BPF_NONE) { ww.has_vo = 1; ww.vo_mv = p.v[BPV_VO]; }
        if (p.v[BPV_SCLK] != BPF_NONE) { ww.has_sclk = 1; ww.sclk_off_mhz = p.v[BPV_SCLK]; }
        if (p.v[BPV_MCLK] != BPF_NONE) { ww.has_mclk = 1; ww.mclk_max_mhz = p.v[BPV_MCLK]; }
        if (p.v[BPV_POWER] != BPF_NONE) { ww.has_power = 1; ww.power_w = p.v[BPV_POWER]; }
        bw_build(&P->st->gpu[g], &ww, 0, &l);
        for (i = 0; i < l.n; i++)
            if (bw_startup_blocks(&P->st->gpu[g], &ww, &l.it[i])) { say(P, 1, "%s - a value past a rated limit cannot be a start-up value.", l.it[i].title); return; }
        /* (3.0, "follow the moved floor": the suggested floor SRS's GPU service reports, -110 mV unless the administrator
           moved its floor deeper; the service checks it again) */
        if (p.v[BPV_VO] != BPF_NONE && p.v[BPV_VO] < bw_startup_floor(&P->st->gpu[g])) {
            say(P, 1, "A start-up profile's voltage offset is never deeper than %d mV (SRS's suggested floor).", bw_startup_floor(&P->st->gpu[g]));
            return;
        }
    }
    {   /* 3.0 phase 8 triple check: at start-up the values the profile does not name are the factory ones (the memory clock
           is not compared: SRS does not know the factory one). "Checked" must hold for them */
        int fv[BPV_N] = { 0, 0, BPF_NONE, BPF_NONE };
        char cw[400];
        fv[BPV_POWER] = P->st->gpu[g].cap_default_w == GTN_NONE ? BPF_NONE : P->st->gpu[g].cap_default_w;
        if (!bpf_checked_for(&p, fv, 1u << BPV_MCLK, cw, sizeof cw)) {
            say(P, 1, "\"%s\" cannot be used at start-up: at start-up %s. Its \"checked\" does not hold for the card's factory values.", p.name, cw);
            return;
        }
    }
    bpf_values_text(&p, vals, sizeof vals);
    dl = dlg_new(P, "Use a profile at start-up", "Use at start-up", 1, &box);
    w = g_strdup(bpf_startup_warning());
    for (i = 0, par = strtok_r(w, "\n", &save); par; par = strtok_r(NULL, "\n", &save), i++) {
        if (!i) {   /* the title, large */
            GtkWidget *h = lbl(NULL, 1);
            char *mk = g_markup_printf_escaped("<span size='x-large' weight='bold'>%s</span>", par);
            gtk_label_set_markup(GTK_LABEL(h), mk);
            cls(h, "burner-orange", 1);
            g_free(mk);
            gtk_box_pack_start(GTK_BOX(box), h, FALSE, FALSE, 4);
        } else if (*par) {
            char *c = strchr(par, ':');
            if (c && c - par < 24) {   /* "Warranty: ..." - the lead-in in bold, with its colon */
                char *head = g_strndup(par, (gsize)(c - par + 1));
                dpar(box, head, c + 1 + (c[1] == ' '), i <= 3);
                g_free(head);
            }
            else dpar(box, "", par, 0);
        }
    }
    g_free(w);
    snprintf(why, sizeof why, "\"%s\" for %s (PCI %s): %s. Checked: %s", p.name, P->st->gpu[g].name, p.pci, vals, p.checked_by);
    dpar(box, "Profile:", why, 0);
    if (P->st->svc.boot_have && !P->st->svc.boot_on) {   /* the reason first: it was turned off for one */
        snprintf(why, sizeof why, "SRS's GPU service TURNED the start-up profile \"%s\" OFF: %.300s. Turn a start-up profile on again only when "
                                  "you know why that happened.", P->st->svc.boot_name, P->st->svc.boot_why[0] ? P->st->svc.boot_why : "(no reason given)");
        dpar(box, "Note:", why, 1);
    }
    if (gtune_lact_startup())
        dpar(box, "Note:", "LACT runs (or is set to start) on this PC: SRS's GPU service SKIPS the start-up profile every time while that is so. "
                           "To use these values with LACT, use Save for LACT... instead.", 1);
    tick = gtk_check_button_new_with_label("I have read this and I accept the risk.");
    gtk_box_pack_start(GTK_BOX(box), tick, FALSE, FALSE, 6);
    ok = g_object_get_data(G_OBJECT(dl), "ok");
    gtk_widget_set_sensitive(ok, FALSE);
    g_signal_connect(tick, "toggled", G_CALLBACK(on_tick), ok);
    if (dlg_run(P, &dl) != GTK_RESPONSE_OK || !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(tick))) { gtd_end(&dl); say(P, 0, "Cancelled. Nothing was sent."); return; }
    gtd_end(&dl);
    for (i = 0; i < GTV_N; i++) v[i] = p.v[i] == BPF_NONE ? GTN_NONE : p.v[i];
    if ((rc = gtune_boot_set(P->st, g, p.name, v, &a))) { say(P, 1, "%s%s", rc == 2 ? "Not sent: " : "SRS's GPU service refused: ", a.msg); return; }
    exe = realpath("/proc/self/exe", NULL);
    if (bpf_autostart_write(exe, 30, why, sizeof why)) {
        gtune_boot_answer c;
        gtune_boot_clear(P->st, &c);
        say(P, 1, "The autostart entry could not be written (%s), so the start-up profile was turned off again. Nothing is applied at start-up.", why);
        free(exe);
        refresh(P);
        return;
    }
    free(exe);
    refresh(P);   /* (it clears the message line, so the message comes after it) */
    say(P, gtune_lact_startup() != 0, "\"%s\" is your start-up profile. SRS's GPU service applies it after the next start, once you have logged in. "
        "Nothing was changed on the card now.%s", p.name,
        gtune_lact_startup() ? " BUT LACT runs (or is set to start) on this PC: the start-up profile is skipped every time while that is so." : "");
}

static void on_stop(GtkButton *b, gpointer d)
{
    pgui *P = d;
    gtune_boot_answer a;
    int asked;
    (void)b;
    restat(P);
    /* the autostart entry goes even when the service cannot be asked (as "burner startup off" does): without it nothing
       asks for the start-up profile after login */
    asked = !gtune_boot_clear(P->st, &a);
    if (bpf_autostart_remove()) {
        if (asked) say(P, 1, "The service forgot the start-up profile, but the autostart entry could not be removed: %s.", strerror(errno));
        else say(P, 1, "SRS's GPU service could not be asked (%s) and the autostart entry could not be removed (%s). The start-up profile is still kept.", a.msg, strerror(errno));
        refresh(P);
        return;
    }
    refresh(P);
    if (asked) say(P, 0, "No start-up profile any more: the service forgot it and the autostart entry is removed. Nothing on the card was changed.");
    else say(P, 1, "SRS's GPU service could not be asked (%s), so it still keeps the start-up profile. The autostart entry is removed, so your "
                   "desktop no longer asks for it after login. Choose Stop using at start-up again when the service answers.", a.msg);
}

/* 3.0: the launch-option helper - it only SHOWS the text (burner_live.c bl_launch_text); nothing is written anywhere */
static void on_launch(GtkButton *b, gpointer d)
{
    pgui *P = d;
    GtkWidget *dl, *box, *l;
    char steam[400], wrap[400], why[300], exe[300];
    int k = sel(P);
    (void)b;
    if (k < 0) return;
    dl = dlg_new(P, "Launch options", "Copy the Steam line", 0, &box);
    if (bl_launch_text(bl_launch_exe(exe, sizeof exe), P->pv[k].name, steam, sizeof steam, wrap, sizeof wrap, why, sizeof why)) {
        dpar(box, "This profile cannot be used in a launch line:", why, 1);
        gtk_widget_set_sensitive(g_object_get_data(G_OBJECT(dl), "ok"), FALSE);
    } else {
        dpar(box, "Steam (the game's Properties > Launch options):", "", 0);
        l = lbl(steam, 1); gtk_label_set_selectable(GTK_LABEL(l), TRUE); gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 2);
        dpar(box, "Other launchers (a wrapper or command prefix before the game's command):", "", 0);
        l = lbl(wrap, 1); gtk_label_set_selectable(GTK_LABEL(l), TRUE); gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 2);
        dpar(box, "What it does:", "while the game runs, SRS keeps a tuning session open with this profile's values on the card (applied "
             "as \"burner profile apply\" does it, with its checks); when the game ends the card goes back to what it had before. If SRS "
             "stops unexpectedly, SRS's GPU service puts that back by itself. While LACT runs, or when a value is past a rated limit (it "
             "would need the typed number), nothing is applied and the game runs on the card's present values.", 0);
        dpar(box, "SRS only shows this text.", "It never edits Steam's or any launcher's files: you paste it yourself.", 0);
    }
    if (dlg_run(P, &dl) == GTK_RESPONSE_OK) {
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), steam, -1);
        say(P, 0, "The Steam launch line is on the clipboard: %s", steam);
    }
    gtd_end(&dl);
}

static void on_tux(GtkButton *b, gpointer d)
{
    pgui *P = d;
    bpf_tux_item *it = g_new0(bpf_tux_item, BPF_MAX);
    bpf_profile *in = g_new0(bpf_profile, BPF_MAX);
    GtkWidget *dl, *box;
    char dirs[2][600], line[1200], vals[300], had[BPF_NAME_MAX + 1], why[300], *f;
    int ni = 0, k, q, m, done = 0, any = 0;
    (void)b;
    dl = dlg_new(P, "Import from Tux Burner", "Import", 0, &box);
    dpar(box, "", "SRS reads Tux Burner's saved profiles (it changes nothing in Tux Burner's folder) and makes an SRS profile of each AMD "
                  "one. An imported profile is NOT checked (SRS did not check it): it can be applied with every warning but not used at start-up. "
                  "Its power limit is not taken over. A profile made for another card model than the one at its PCI address now, or with a raised "
                  "voltage, is skipped.", 0);
    for (k = 0; k < 2; k++) {
        bpf_tux_dir(k, dirs[k], sizeof dirs[k]);
        if ((m = bpf_tux_scan(dirs[k], it, BPF_MAX)) < 0) continue;
        any = 1;
        dpar(box, "Folder:", dirs[k], 0);
        for (q = 0; q < m && ni < BPF_MAX; q++) {
            bpf_profile p = it[q].p;
            int g, u;
            if (!it[q].ok) { snprintf(line, sizeof line, "%s: %s - skipped", it[q].file, it[q].why); dpar(box, "", line, 0); continue; }
            if (!p.pci[0] || (g = gtune_find_pci(P->st, p.pci)) < 0 || P->st->gpu[g].od != 1) {
                snprintf(line, sizeof line, "%s: its card (PCI %s) is not in this PC as a card SRS can tune - skipped", it[q].file, p.pci[0] ? p.pci : "not named");
                dpar(box, "", line, 0);
                continue;
            }
            if (!bpf_tux_model_ok(&p, P->st->gpu[g].vendor_id, P->st->gpu[g].device_id, why, sizeof why)) {   /* never bound to another card model */
                snprintf(line, sizeof line, "%s: %s - skipped", it[q].file, why);
                dpar(box, "", line, 0);
                continue;
            }
            bind(&p, &P->st->gpu[g]);
            if ((u = bpf_unique_name(&p, in, ni, had, sizeof had)) != 0) {
                snprintf(line, sizeof line, "%s: %s - skipped", it[q].file, u > 0 ? "imported before" : "no free name");
                dpar(box, "", line, 0);
                continue;
            }
            bpf_values_text(&p, vals, sizeof vals);
            snprintf(line, sizeof line, "%s -> profile \"%s\": %s; tier %s%s%s", it[q].file, p.name, vals, bpf_tier_label(p.tier), p.note[0] ? ". " : "", p.note);
            dpar(box, "Import:", line, 0);
            if (p.v[BPV_VO] != BPF_NONE && P->st->gpu[g].svc_floor_mv != GTN_NONE && p.v[BPV_VO] < P->st->gpu[g].svc_floor_mv) {   /* (as the CLI: RTM review L76) */
                snprintf(line, sizeof line, "%+d mV is below SRS's undervolt floor (%+d mV): SRS's GPU service will refuse to apply it.", p.v[BPV_VO], P->st->gpu[g].svc_floor_mv);
                dpar(box, "Note:", line, 0);
            }
            in[ni++] = p;
        }
        if (bpf_tux_more()) {   /* (RTM review L76) */
            snprintf(line, sizeof line, "%d more .json file%s in this folder %s not read: SRS reads at most %d (the first by name).", bpf_tux_more(),
                     bpf_tux_more() == 1 ? "" : "s", bpf_tux_more() == 1 ? "was" : "were", BPF_MAX);
            dpar(box, "", line, 1);
        }
    }
    if (!any) dpar(box, "", "No Tux Burner folder was found (~/.config/TuxBurner/auto-uv-profiles or ~/.config/PenguinBurner/auto-uv-profiles).", 0);
    if ((f = gtune_sys_file("/etc/tux-burner/amd-vddgfx-floor-mv", 256, NULL, NULL))) {
        f[strcspn(f, "\r\n")] = 0;
        snprintf(line, sizeof line, "Tux Burner's undervolt floor is \"%.40s\". SRS does not take it over: SRS's own limits are on Try a setting, and "
                                    "the administrator moves them with srs-burnerd --set-limit (see the guide).", f);
        dpar(box, "", line, 1);
        free(f);
    }
    gtk_widget_set_sensitive(g_object_get_data(G_OBJECT(dl), "ok"), ni > 0);
    if (dlg_run(P, &dl) == GTK_RESPONSE_OK && ni) {
        char nw[900] = "";   /* (RTM review L76: which ones could not be written, and why - as the CLI says it) */
        size_t nl = 0;
        for (k = 0; k < ni; k++) {
            if (!bpf_save(&in[k], 0, why, sizeof why)) { done++; continue; }
            if (nl < sizeof nw - 1) nl += (size_t)snprintf(nw + nl, sizeof nw - nl, " \"%s\": %s.", in[k].name, why);
        }
        if (nl >= sizeof nw - 1) snprintf(nw + sizeof nw - 5, 5, "...");
        refresh(P);
        say(P, done < ni, "Imported %d of %d profile%s. Nothing in Tux Burner's folder and nothing on the card was changed.%s%s", done, ni, ni == 1 ? "" : "s",
            nw[0] ? " Not written:" : "", nw);
    } else say(P, 0, ni ? "Cancelled. Nothing was imported." : "Nothing to import.");
    gtd_end(&dl);
    g_free(it);
    g_free(in);
}

/* ------------------------------------------------------------------ tests */
static void tdump_w(GtkWidget *w, gpointer d)
{
    if (GTK_IS_LABEL(w)) { const char *t = gtk_label_get_text(GTK_LABEL(w)); if (t && *t) fprintf(g_plog, "  text: %s\n", t); }
    else if (GTK_IS_ENTRY(w)) fprintf(g_plog, "  entry: %s\n", gtk_entry_get_text(GTK_ENTRY(w)));
    else if (GTK_IS_TEXT_VIEW(w)) {
        GtkTextIter a, e;
        char *t;
        gtk_text_buffer_get_bounds(gtk_text_view_get_buffer(GTK_TEXT_VIEW(w)), &a, &e);
        t = gtk_text_buffer_get_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(w)), &a, &e, FALSE);
        fprintf(g_plog, "  textview:\n%s\n", t);
        g_free(t);
    } else if (GTK_IS_BUTTON(w)) fprintf(g_plog, "  button: %s%s%s\n", gtk_button_get_label(GTK_BUTTON(w)) ? gtk_button_get_label(GTK_BUTTON(w)) : "",
                                         gtk_widget_has_default(w) ? " (default)" : "", gtk_widget_is_sensitive(w) ? "" : " (greyed)");
    if (GTK_IS_CONTAINER(w)) gtk_container_foreach(GTK_CONTAINER(w), tdump_w, d);
}
static void tdump(pgui *P)
{
    GtkTreeIter it;
    gboolean more;
    struct { const char *n; GtkWidget *w; } bs[] = { { "apply", P->b_apply }, { "save", P->b_save }, { "result", P->b_result }, { "rename", P->b_rename },
        { "delete", P->b_delete }, { "lact", P->b_lact }, { "start", P->b_start }, { "stop", P->b_stop }, { "tux", P->b_tux }, { "tier", P->tier } };
    size_t i;
    for (more = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(P->m), &it); more; more = gtk_tree_model_iter_next(GTK_TREE_MODEL(P->m), &it)) {
        char *c[C_N];
        int k;
        for (k = 0; k < C_N; k++) gtk_tree_model_get(GTK_TREE_MODEL(P->m), &it, k, &c[k], -1);
        fprintf(g_plog, "row: %s | %s | %s | %s | %s | %s | %s | %s | %s\n", c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8]);
        for (k = 0; k < C_N; k++) g_free(c[k]);
    }
    fprintf(g_plog, "startup: %s\n", gtk_label_get_text(GTK_LABEL(P->startup)));
    fprintf(g_plog, "sandbox: %s\n", gtk_widget_get_visible(P->sbx) ? gtk_label_get_text(GTK_LABEL(P->sbx)) : "");
    fprintf(g_plog, "message: %s\n", gtk_widget_get_visible(P->msg) ? gtk_label_get_text(GTK_LABEL(P->msg)) : "");
    fprintf(g_plog, "buttons:");
    for (i = 0; i < sizeof bs / sizeof bs[0]; i++) fprintf(g_plog, " %s=%d", bs[i].n, gtk_widget_is_sensitive(bs[i].w));
    fprintf(g_plog, "\n");
}
static void shot(GtkWidget *w, const char *path)
{
    GdkWindow *gw = gtk_widget_get_window(w);
    GdkPixbuf *pb;
    if (!gw) { fprintf(g_plog, "shot: no window\n"); return; }
    while (gtk_events_pending()) gtk_main_iteration();
    pb = gdk_pixbuf_get_from_window(gw, 0, 0, gdk_window_get_width(gw), gdk_window_get_height(gw));
    if (pb) { gdk_pixbuf_save(pb, path, "png", NULL, NULL); g_object_unref(pb); fprintf(g_plog, "shot: %s\n", path); }
}
static gboolean idle_click(gpointer b) { g_pclick = 0; gtk_button_clicked(GTK_BUTTON(b)); return G_SOURCE_REMOVE; }
static GtkWidget *nth(GtkWidget *w, GType t, int *n)
{
    GList *l, *c;
    GtkWidget *r = NULL;
    if (G_TYPE_CHECK_INSTANCE_TYPE(w, t) && (*n)-- == 0) return w;
    if (!GTK_IS_CONTAINER(w)) return NULL;
    c = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = c; l && !r; l = l->next) r = nth(l->data, t, n);
    g_list_free(c);
    return r;
}
static gboolean script_tick(gpointer d)
{
    pgui *P = d;
    char *l, cmd[32] = "", a1[200] = "", a2[200] = "";
    if (!g_pscript || P->dead) return G_SOURCE_REMOVE;
    if (g_pclick || !gtk_widget_get_mapped(P->page)) {
        if (!g_pclick && g_pscript[g_pline] && !strncmp(g_pscript[g_pline], "show", 4)) { /* "show" switches to this page first */ }
        else return G_SOURCE_CONTINUE;
    }
    if (!(l = g_pscript[g_pline])) { fprintf(g_plog, "script: end\n"); fflush(g_plog); exit(0); }
    g_pline++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%31s %199s %199[^\n]", cmd, a1, a2);
    /* wait-file PATH: the script goes on when the test has made that file (it changed something meanwhile) */
    if (!strcmp(cmd, "wait-file") && access(a1, F_OK)) { g_pline--; return G_SOURCE_CONTINUE; }
    fprintf(g_plog, "> %s\n", l);
    if (!strcmp(cmd, "show")) {
        GtkWidget *st = gtk_widget_get_parent(P->page);
        if (st && GTK_IS_STACK(st)) gtk_stack_set_visible_child(GTK_STACK(st), P->page);
    } else if (!strcmp(cmd, "dump")) tdump(P);
    else if (!strcmp(cmd, "refresh")) refresh(P);
    else if (!strcmp(cmd, "wait-file")) { /* (waited for above) */ }
    else if (!strcmp(cmd, "select")) {   /* select NAME (the rest of the line) */
        GtkTreeIter it;
        gboolean more;
        const char *want = l + 7;
        int hit = 0;
        for (more = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(P->m), &it); more; more = gtk_tree_model_iter_next(GTK_TREE_MODEL(P->m), &it)) {
            char *n = NULL;
            gtk_tree_model_get(GTK_TREE_MODEL(P->m), &it, C_NAME, &n, -1);
            if (n && !strcmp(n, want)) { gtk_tree_selection_select_iter(gtk_tree_view_get_selection(GTK_TREE_VIEW(P->tv)), &it); hit = 1; }
            g_free(n);
        }
        if (!hit) fprintf(g_plog, "select: no profile %s\n", want);
    } else if (!strcmp(cmd, "tier")) gtk_combo_box_set_active(GTK_COMBO_BOX(P->tier), bpf_tier_parse(a1) < 0 ? 0 : bpf_tier_parse(a1));
    else if (!strcmp(cmd, "click")) {
        GtkWidget *b = !strcmp(a1, "apply") ? P->b_apply : !strcmp(a1, "save") ? P->b_save : !strcmp(a1, "result") ? P->b_result :
                       !strcmp(a1, "rename") ? P->b_rename : !strcmp(a1, "delete") ? P->b_delete : !strcmp(a1, "lact") ? P->b_lact :
                       !strcmp(a1, "start") ? P->b_start : !strcmp(a1, "stop") ? P->b_stop : !strcmp(a1, "tux") ? P->b_tux : !strcmp(a1, "launch") ? P->b_launch : NULL;
        if (!b) fprintf(g_plog, "click: no button %s\n", a1);
        else if (!gtk_widget_is_sensitive(b) || !gtk_widget_get_visible(b)) fprintf(g_plog, "click: %s is greyed or hidden\n", a1);
        else { g_pclick = 1; g_idle_add(idle_click, b); }
    } else if (!strcmp(cmd, "dialog")) { if (g_pdlg) tdump_w(g_pdlg, NULL); else fprintf(g_plog, "dialog: none\n"); }
    else if (!strcmp(cmd, "dialog-type")) {   /* dialog-type N TEXT: the N-th entry of the dialog */
        int n = atoi(a1);
        GtkWidget *e = g_pdlg ? nth(g_pdlg, GTK_TYPE_ENTRY, &n) : NULL;
        if (e) gtk_entry_set_text(GTK_ENTRY(e), a2); else fprintf(g_plog, "dialog-type: no entry\n");
    } else if (!strcmp(cmd, "dialog-tick")) {
        int n = atoi(a1);
        GtkWidget *e = g_pdlg ? nth(g_pdlg, GTK_TYPE_CHECK_BUTTON, &n) : NULL;
        if (e) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(e), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(e))); else fprintf(g_plog, "dialog-tick: no tick box\n");
    } else if (!strcmp(cmd, "dialog-press")) {
        if (!g_pdlg) fprintf(g_plog, "dialog-press: no dialog\n");
        else if (!strcmp(a1, "ok")) {
            GtkWidget *ok = g_object_get_data(G_OBJECT(g_pdlg), "ok");
            if (ok && !gtk_widget_is_sensitive(ok)) fprintf(g_plog, "dialog-press: the button is greyed\n");
            else gtk_dialog_response(GTK_DIALOG(g_pdlg), GTK_RESPONSE_OK);
        } else gtk_dialog_response(GTK_DIALOG(g_pdlg), GTK_RESPONSE_CANCEL);
    } else if (!strcmp(cmd, "dialog-enter")) { if (g_pdlg) gtk_window_activate_default(GTK_WINDOW(g_pdlg)); }
    else if (!strcmp(cmd, "shot")) shot(g_pdlg ? g_pdlg : gtk_widget_get_toplevel(P->page), a1);
    else if (!strcmp(cmd, "destroy-window")) {   /* (M7 / M14) the main window goes (as the tray's Quit SRS does it) while a dialog may be up */
        GtkWidget *t = gtk_widget_get_toplevel(P->page);
        fprintf(g_plog, "destroy-window: the window goes\n");
        fflush(g_plog);
        if (GTK_IS_WINDOW(t)) gtk_widget_destroy(t);
        return G_SOURCE_REMOVE;
    }
    else if (!strcmp(cmd, "quit")) { fprintf(g_plog, "script: quit\n"); fflush(g_plog); exit(0); }
    else if (!strcmp(cmd, "end")) { fprintf(g_plog, "script: done (the window stays)\n"); fflush(g_plog); g_pscript = NULL; return G_SOURCE_REMOVE; }
    else fprintf(g_plog, "script: unknown command %s\n", cmd);
    fflush(g_plog);
    return G_SOURCE_CONTINUE;
}
static void script_start(pgui *P)
{
    const char *s = getenv("SRS_TEST_PROFILE_SCRIPT"), *lg = getenv("SRS_TEST_PROFILE_LOG"), *t = getenv("SRS_TESTING");
    char *txt = NULL;
    if (!s || !lg || !t || strcmp(t, "1") || !gtd_test_hooks_ok(1)) return;   /* (RTM review L60 / L43: a made-up /sys, not the real socket) */
    if (!g_file_get_contents(s, &txt, NULL, NULL) || !(g_plog = fopen(lg, "w"))) { g_free(txt); return; }
    g_pscript = g_strsplit(txt, "\n", -1);
    g_free(txt);
    g_timeout_add(300, script_tick, P);
}

/* ------------------------------------------------------------------ the page */
static gboolean free_idle(gpointer d) { pgui *P = d; if (P->hold) return G_SOURCE_CONTINUE; g_free(P->st); free(P->pv); g_free(P); return G_SOURCE_REMOVE; }
static void on_destroy(GtkWidget *w, gpointer d)
{
    pgui *P = d;
    (void)w;
    P->dead = 1;
    g_pscript = NULL;
    g_object_unref(P->m);
    g_timeout_add(200, free_idle, P);
}
static void on_map(GtkWidget *w, gpointer d) { (void)w; refresh(d); }

static GtkWidget *btn(GtkWidget *box, const char *label, const char *tip, GCallback cb, pgui *P, const char *target)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    g_object_set_data(G_OBJECT(b), "target", (gpointer)target);   /* the tab's test dump names buttons by this */
    gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, P);
    gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
    return b;
}

GtkWidget *gtune_profiles_new(GtkWidget *tool)
{
    pgui *P = g_new0(pgui, 1);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *h, *h2, *tsw, *l;
    static const char *const cols[C_N] = { "Name", "Card (PCI)", "Voltage", "Clock", "Memory", "Power", "Tier", "Checked by", "Start-up" };
    int i;
    P->tool = tool;
    gtk_container_set_border_width(GTK_CONTAINER(v), 12);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), v);
    P->page = sw;
    g_object_set_data(G_OBJECT(sw), "pgui", P);   /* (owner, Quick tune: gtune_profiles_offer) */
    l = lbl("A profile is a named set of values for one graphics card (any of voltage offset, core clock offset, memory clock, power limit) "
            "with a tier label and how it was checked. Your profiles are files of yours; nothing on the card changes until you Apply one - "
            "and then you see the same warnings as on Try a setting. \"Checked\" means it passed SRS's final check (a search result); "
            "no test proves that a value is stable in every program.", 1);
    gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
    P->sbx = lbl("", 1);
    cls(P->sbx, "burner-orange", 1);
    gtk_widget_set_no_show_all(P->sbx, TRUE);
    gtk_box_pack_start(GTK_BOX(v), P->sbx, FALSE, FALSE, 0);
    P->m = gtk_list_store_new(C_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    P->tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(P->m));
    {   /* shown in this order: the start-up mark before the long "checked by" text (which is cut with "...") */
        static const int order[C_N] = { C_NAME, C_CARD, C_VO, C_SCLK, C_MCLK, C_POWER, C_TIER, C_START, C_CHECKED };
        for (i = 0; i < C_N; i++) {
            GtkCellRenderer *r = gtk_cell_renderer_text_new();
            GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(cols[order[i]], r, "text", order[i], NULL);
            gtk_tree_view_column_set_resizable(c, TRUE);
            if (order[i] == C_CHECKED) { g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL); gtk_tree_view_column_set_expand(c, TRUE); }
            gtk_tree_view_append_column(GTK_TREE_VIEW(P->tv), c);
        }
    }
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(P->tv)), "changed", G_CALLBACK(on_sel), P);
    tsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(tsw, -1, 220);
    gtk_container_add(GTK_CONTAINER(tsw), P->tv);
    gtk_box_pack_start(GTK_BOX(v), tsw, TRUE, TRUE, 0);
    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    P->b_apply = btn(h, "Apply...", "Stage this profile's values on Try a setting and open its Apply dialog: every warning and typed confirmation; nothing is sent before Apply there.", G_CALLBACK(on_apply), P, "!profile-apply");
    P->b_save = btn(h, "Save current values as...", "A new profile from the card's values now (not checked).", G_CALLBACK(on_save), P, "!profile-save");
    P->b_result = btn(h, "Import a search result...", "A search result (undervolt, overclock, efficiency or VRAM speed) becomes a profile: only the value the search found.", G_CALLBACK(on_result), P, "!profile-result");
    P->b_rename = btn(h, "Rename...", "Give the profile another name.", G_CALLBACK(on_rename), P, "!profile-rename");
    P->tier = gtk_combo_box_text_new();
    for (i = BPT_NONE; i <= BPT_PERFORMANCE; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(P->tier), i == BPT_NONE ? "No tier" : bpf_tier_label(i));
    gtk_widget_set_tooltip_text(P->tier, "The tier: Efficiency, Balanced or Performance - a label only, it changes nothing on the card.");
    g_signal_connect(P->tier, "changed", G_CALLBACK(on_tier), P);
    gtk_box_pack_start(GTK_BOX(h), P->tier, FALSE, FALSE, 0);
    P->b_delete = btn(h, "Delete...", "Delete the profile's file (the card is not changed).", G_CALLBACK(on_delete), P, "!profile-delete");
    gtk_box_pack_start(GTK_BOX(v), h, FALSE, FALSE, 0);
    h2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    P->b_lact = btn(h2, "Save for LACT...", "A new file of SRS's own with a LACT profile of these values. LACT's own file is never written.", G_CALLBACK(on_lact), P, "!profile-lact");
    P->b_start = btn(h2, "Use at start-up...", "", G_CALLBACK(on_start), P, "!profile-start");
    P->b_stop = btn(h2, "Stop using at start-up", "No start-up profile any more (the card is not changed).", G_CALLBACK(on_stop), P, "!profile-stop");
    P->b_launch = btn(h2, "Launch options...", "The text to copy into a game's launch options (Steam, or a launcher's wrapper) so that this profile is on the card while the game runs and the card goes back afterwards. SRS only shows the text: it never edits Steam's or a launcher's files.", G_CALLBACK(on_launch), P, "!profile-launch");
    P->b_tux = btn(h2, "Import from Tux Burner...", "Read Tux Burner's saved AMD profiles and make SRS profiles of them (never checked).", G_CALLBACK(on_tux), P, "!profile-tux");
    P->b_refresh = btn(h2, "Refresh", "Read the profiles, the card and SRS's GPU service again.", G_CALLBACK(on_refresh), P, "!profile-refresh");
    gtk_box_pack_start(GTK_BOX(v), h2, FALSE, FALSE, 0);
    P->startup = lbl("", 1);
    gtk_box_pack_start(GTK_BOX(v), P->startup, FALSE, FALSE, 4);
    P->msg = lbl("", 1);
    gtk_label_set_selectable(GTK_LABEL(P->msg), TRUE);
    gtk_widget_set_no_show_all(P->msg, TRUE);
    gtk_box_pack_start(GTK_BOX(v), P->msg, FALSE, FALSE, 4);
    g_signal_connect(sw, "destroy", G_CALLBACK(on_destroy), P);
    g_signal_connect(sw, "map", G_CALLBACK(on_map), P);   /* read when shown (each time): the card, the service, the files */
    buttons_update(P);
    script_start(P);
    return sw;
}

/* ------------------------------------------------------------------ (owner, Quick tune) the same dialogs for its plan */
GtkWidget *gtune_profiles_dialog(void) { return g_pdlg; }

int gtune_profiles_offer(GtkWidget *profiles, const char *what, const void *profv, char *msg, size_t n)
{
    pgui *P = profiles ? g_object_get_data(G_OBJECT(profiles), "pgui") : NULL;
    const bpf_profile *prof = profv;
    bpf_profile p;
    int g;
    if (n) msg[0] = 0;
    if (!P || P->dead || !prof) { snprintf(msg, n, "the Profiles page is not there"); return 1; }
    if (P->hold) { snprintf(msg, n, "a dialog of the Profiles page is open: close it first"); return 1; }
    if (!bpf_count(prof)) { snprintf(msg, n, "the plan has no value ticked: tick \"change\" on a row first"); return 1; }
    restat(P);
    p = *prof;
    g_psaid[0] = 0;
    g_psaid_orange = 0;
    if (!strcmp(what, "lact")) lact_dialog(P, &p);
    else if (!strcmp(what, "save")) {
        if ((g = card_of(P, &p)) < 0) { snprintf(msg, n, "the plan's card (PCI %s) is not in this PC", p.pci); return 1; }
        save_dialog(P, &p, g, "SRS saves the values of Quick tune's plan as a new profile (a file of yours; nothing on the card changes).", "quick plan");
        refresh(P);
    } else { snprintf(msg, n, "the Profiles page has no such dialog"); return 1; }
    snprintf(msg, n, "%s", g_psaid[0] ? g_psaid : "Cancelled. Nothing was saved.");
    return g_psaid[0] && !g_psaid_orange && strncmp(g_psaid, "Cancelled", 9) ? 0 : 1;
}
