/* cpw_limits_gui.c - the CPU Tuning window's Limits page, chain D's controls (SRS 4.0 "CPU writes", Task 13); see cpw_gui.h.
 *
 * Packed into chain C's Limits tab under C's read-only body (C's limit and boost rows are hidden by ctw_ro_hide, so each value shows
 * once). Three parts: the PBO limits (Start (BIOS) / Now / Set to, each bound from SRS's service), Boost & power plan (boost, EPP, the
 * highest clock), and "Shown only" (Fmax and the PBO scalar: no input; SRS never sets them). Every change goes through cpw_gui.c's worker
 * to srs-burnerd; nothing here writes. "Tctl" is C's "THM" limit.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpw_gui.h"
#include "cpu_agree.h"
#include "cpu_pm.h"
#include "cpu_tuning_gui.h"

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static const char *const row_name[CS_LIM_N] = { "Package power (PPT)", "Current, sustained (TDC)", "Current, peak (EDC)", "Temperature limit (Tctl)" };
static const int pm_id[CS_LIM_N] = { CPMF_PPT_LIMIT, CPMF_TDC_LIMIT, CPMF_EDC_LIMIT, CPMF_THM_LIMIT };

static struct {
    GtkWidget *page, *start[CS_LIM_N], *now[CS_LIM_N], *spin[CS_LIM_N], *range[CS_LIM_N], *lim_reason, *lim_info, *apply_lim;
    GtkWidget *b_on, *b_off, *epp, *epp_note, *r_all, *max_spin, *max_note, *r_core, *edit, *boost_reason, *apply_boost, *shown_box, *shown;
    int edited[CS_LIM_N], max_edited, boost_edited, epp_edited, filling, was_open;
    char epp_list[160];
} L;

static GtkWidget *lab(const char *t, int dim)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (dim) gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim-label");
    return l;
}
static GtkWidget *head(const char *t)
{
    GtkWidget *l = lab(t, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(l), "heading");
    char *m = g_markup_printf_escaped("<b>%s</b>", t);
    gtk_label_set_markup(GTK_LABEL(l), m);
    g_free(m);
    gtk_widget_set_margin_top(l, 8);
    return l;
}
static GtkWidget *wrap(void)
{
    GtkWidget *l = lab("", 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 110);
    return l;
}
static void markup(GtkWidget *l, const char *color, const char *t)
{
    if (color && t[0]) { char *m = g_markup_printf_escaped("<span foreground=\"%s\">%s</span>", color, t); gtk_label_set_markup(GTK_LABEL(l), m); g_free(m); }
    else gtk_label_set_text(GTK_LABEL(l), t);
    gtk_widget_set_visible(l, t[0] != 0);
}

/* the limit as C's newest sample reads it (the PM table's field, chain C's map); 0 = not read */
static int now_lim(int i, int *v)
{
    const cpm_sample *s = ctw_last_sample();
    double d;
    if (!s || !s->pm_ok || cpm_get(&s->pm, pm_id[i], &d) != CPM_OK) return 0;
    *v = (int)lround(d);
    return 1;
}
/* the start value: the open session's (the begin answer), another session's (status), else the value now (no live change: the BIOS value) */
static int start_lim(int i)
{
    const cpw_view *v = cpw_view_get();
    int n;
    if (v->open && v->s.dinit && v->s.lim_ok && v->s.v_start.lim[i] >= 0) return v->s.v_start.lim[i];
    if (v->have_svc && !v->svc_rc && v->sv.lim_start[i] >= 0) return v->sv.lim_start[i];
    return now_lim(i, &n) ? n : -1;
}
/* the bounds, from the service only (the begin answer in a session, else status); Tctl only lower than its start value (R-10). 0 = known */
static int bounds(int i, int *lo, int *hi)
{
    const cpw_view *v = cpw_view_get();
    int st = start_lim(i);
    if (v->open && v->s.dinit && v->s.lim_ok) { *lo = v->s.lim_floor[i]; *hi = v->s.lim_max[i]; }
    else if (v->have_svc && !v->svc_rc && v->sv.have_lim) {
        *lo = v->sv.lim_floor[i]; *hi = v->sv.lim_max[i];
        /* (release ruling 2026-12-10) status gives the administrator's maximum; a session also allows up to its start value when that is higher
           (the begin answer's max says so once a session is open) */
        if (i != CS_LIM_TCTL && *hi > 0 && st > *hi) *hi = st;
    }
    else return -1;
    if (i == CS_LIM_TCTL && st >= 0 && (*hi < 0 || *hi > st)) *hi = st;
    return *lo > 0 && *hi >= *lo ? 0 : -1;
}

static void on_spin(GtkSpinButton *s, gpointer d) { (void)s; if (!L.filling) L.edited[GPOINTER_TO_INT(d)] = 1; }
static void max_note(void)
{
    const cpw_view *v = cpw_view_get();
    char t[160];
    int n = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(L.max_spin));
    if (n > 0 && v->ratio > 0) snprintf(t, sizeof t, "MHz (about %.0f MHz at your %.0f MHz base clock)", n * v->ratio, 100 * v->ratio);
    else snprintf(t, sizeof t, "MHz");
    gtk_label_set_text(GTK_LABEL(L.max_note), t);
}
static void on_max(GtkSpinButton *s, gpointer d) { (void)s; (void)d; if (!L.filling) L.max_edited = 1; max_note(); }   /* the real MHz follows the value at once */
static void on_boost(GtkToggleButton *b, gpointer d) { (void)b; (void)d; if (!L.filling) L.boost_edited = 1; }
static void on_epp(GtkComboBox *c, gpointer d) { (void)c; (void)d; if (!L.filling) L.epp_edited = 1; }

static void say(const char *t)
{
    cpw_view *v = (cpw_view *)cpw_view_get();   /* the page's own note (main thread) */
    snprintf(v->note, sizeof v->note, "%s", t);
    v->note_red = 0;
}

static void on_apply_lim(GtkButton *b, gpointer d)
{
    const cpw_view *v = cpw_view_get();
    int lim[CS_LIM_N], i, any = 0;
    (void)b; (void)d;
    for (i = 0; i < CS_LIM_N; i++) {
        int want = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(L.spin[i])), cur = start_lim(i);
        if (v->open && v->s.dinit && v->s.v_cur.lim[i] >= 0) cur = v->s.v_cur.lim[i];
        lim[i] = want != cur && gtk_widget_is_sensitive(L.spin[i]) ? want : -1;
        if (lim[i] >= 0) any = 1;
    }
    if (!any) { say("Nothing to change: every limit is already at the value in Set to."); cpwl_refresh(); return; }
    if (cpw_apply_limits(cpw_get(), lim, NULL)) say("Not started - a change is already under way.");
    for (i = 0; i < CS_LIM_N; i++) L.edited[i] = 0;
}

static int cur_boost(void)
{
    const cpw_view *v = cpw_view_get();
    if (v->open && v->s.dinit && v->s.v_cur.boost >= 0) return v->s.v_cur.boost;
    return v->ps_ok ? v->ps.boost : -1;
}
static const char *cur_epp(void)
{
    const cpw_view *v = cpw_view_get();
    if (v->open && v->s.dinit && v->s.v_cur.epp[0]) return v->s.v_cur.epp;
    return v->ps_ok && !v->ps.epp_mixed ? v->ps.epp : "";
}
static int cur_max(void)
{
    const cpw_view *v = cpw_view_get();
    int i, m = -1;
    if (v->ps_ok) for (i = 0; i < v->ps.n && i < CT_MAX_CORES; i++) if (v->ps.max_khz[i] > 0 && (m < 0 || (v->ps.max_khz[i] + 500) / 1000 > m)) m = (int)((v->ps.max_khz[i] + 500) / 1000);
    return m;
}
static int epp_locked(void)
{
    const cpw_view *v = cpw_view_get();
    return (v->open && v->s.epp_locked) || (v->ps_ok && v->ps.epp_locked);
}

static void on_apply_boost(GtkButton *b, gpointer d)
{
    int boost = -1, mhz = -1, cb = cur_boost(), want_b = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(L.b_on)) ? 1 : 0;
    char *e = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(L.epp)), epp[CPW_EPP_MAX] = "";
    (void)b; (void)d;
    if (want_b != cb) boost = want_b;
    if (e && !epp_locked() && strcmp(e, cur_epp())) snprintf(epp, sizeof epp, "%s", e);
    g_free(e);
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(L.r_all)) && L.max_edited) {
        int m = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(L.max_spin));
        if (m != cur_max()) mhz = m;
    }
    if (boost < 0 && !epp[0] && mhz < 0) { say("Nothing to change: boost, EPP and the highest clock are already as set here."); cpwl_refresh(); return; }
    if (cpw_apply_boost(cpw_get(), boost, epp, mhz, -1, NULL)) say("Not started - a change is already under way.");
    L.boost_edited = L.epp_edited = L.max_edited = 0;
}

/* Edit...: one core's highest clock */
static void on_edit(GtkButton *b, gpointer d)
{
    const cpw_view *v = cpw_view_get();
    GtkWidget *dl, *area, *g, *core, *mhz;
    int r, lo, hi;
    (void)b; (void)d;
    if (!v->ps_ok || v->ps.n <= 0 || v->ps.min_khz[0] <= 0 || v->ps.top_khz[0] <= 0) return;   /* (Edit is greyed then) */
    lo = (int)(v->ps.min_khz[0] / 1000);
    hi = (int)(v->ps.top_khz[0] / 1000);
    dl = gtk_dialog_new_with_buttons("Highest clock of one core", ctw_window() ? GTK_WINDOW(ctw_window()) : NULL, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                     "Cancel", GTK_RESPONSE_CANCEL, "Apply", GTK_RESPONSE_OK, NULL);
    area = gtk_dialog_get_content_area(GTK_DIALOG(dl));
    g = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(g), 8);
    gtk_grid_set_row_spacing(GTK_GRID(g), 6);
    gtk_container_set_border_width(GTK_CONTAINER(g), 12);
    core = gtk_spin_button_new_with_range(0, v->ps_ok && v->ps.n > 0 ? v->ps.n - 1 : 0, 1);
    mhz = gtk_spin_button_new_with_range(lo, hi > lo ? hi : lo, 25);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(mhz), hi);
    gtk_grid_attach(GTK_GRID(g), lab("Core", 0), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), core, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), lab("Highest clock (kernel MHz)", 0), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(g), mhz, 1, 1, 1, 1);
    gtk_box_pack_start(GTK_BOX(area), g, TRUE, TRUE, 0);
    gtk_widget_show_all(dl);
    r = gtk_dialog_run(GTK_DIALOG(dl));
    if (r == GTK_RESPONSE_OK)
        cpw_apply_boost(cpw_get(), -1, NULL, gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(mhz)), gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(core)), NULL);
    gtk_widget_destroy(dl);
}

GtkWidget *cpw_limits_page(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6), *g, *row;
    int i;
    memset(&L, 0, sizeof L);
    L.page = box;
    g_object_add_weak_pointer(G_OBJECT(box), (gpointer *)&L.page);
    /* the PBO limits */
    g = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(g), 16);
    gtk_grid_set_row_spacing(GTK_GRID(g), 4);
    gtk_grid_attach(GTK_GRID(g), head("PBO limits (live; gone after a restart)"), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), lab("Start (BIOS)", 1), 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), lab("Now", 1), 2, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), lab("Set to", 1), 3, 0, 1, 1);
    for (i = 0; i < CS_LIM_N; i++) {
        GtkWidget *sb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_grid_attach(GTK_GRID(g), lab(row_name[i], 0), 0, 1 + i, 1, 1);
        L.start[i] = lab("not read yet", 0);
        L.now[i] = lab("not read yet", 0);
        gtk_grid_attach(GTK_GRID(g), L.start[i], 1, 1 + i, 1, 1);
        gtk_grid_attach(GTK_GRID(g), L.now[i], 2, 1 + i, 1, 1);
        L.spin[i] = gtk_spin_button_new_with_range(0, 0, 1);
        gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(L.spin[i]), TRUE);
        gtk_entry_set_width_chars(GTK_ENTRY(L.spin[i]), 6);
        g_signal_connect(L.spin[i], "value-changed", G_CALLBACK(on_spin), GINT_TO_POINTER(i));
        gtk_box_pack_start(GTK_BOX(sb), L.spin[i], FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(sb), lab(ctune_lim_unit(i), 0), FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(g), sb, 3, 1 + i, 1, 1);
        L.range[i] = lab("", 1);
        gtk_grid_attach(GTK_GRID(g), L.range[i], 4, 1 + i, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(box), g, FALSE, FALSE, 0);
    L.lim_reason = wrap();
    L.lim_info = wrap();
    gtk_box_pack_start(GTK_BOX(box), L.lim_reason, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), L.lim_info, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    /* MNEMONIC-MENU: cpu-tuning-limits */
    L.apply_lim = gtk_button_new_with_mnemonic("_Apply limits");
    gtk_box_pack_start(GTK_BOX(row), L.apply_lim, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    /* Boost & power plan */
    gtk_box_pack_start(GTK_BOX(box), head("Boost & power plan"), FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), lab("Boost:", 0), FALSE, FALSE, 0);
    L.b_on = gtk_radio_button_new_with_mnemonic(NULL, "o_n");
    L.b_off = gtk_radio_button_new_with_mnemonic_from_widget(GTK_RADIO_BUTTON(L.b_on), "o_ff");
    gtk_box_pack_start(GTK_BOX(row), L.b_on, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), L.b_off, FALSE, FALSE, 0);
    {
        GtkWidget *el = gtk_label_new_with_mnemonic("_EPP:");
        L.epp = gtk_combo_box_text_new();
        gtk_label_set_mnemonic_widget(GTK_LABEL(el), L.epp);
        gtk_widget_set_margin_start(el, 24);
        gtk_box_pack_start(GTK_BOX(row), el, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(row), L.epp, FALSE, FALSE, 0);
    L.epp_note = lab("", 1);
    gtk_box_pack_start(GTK_BOX(row), L.epp_note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), lab("Highest clock:", 0), FALSE, FALSE, 0);
    L.r_all = gtk_radio_button_new_with_mnemonic(NULL, "all core_s");
    gtk_box_pack_start(GTK_BOX(row), L.r_all, FALSE, FALSE, 0);
    L.max_spin = gtk_spin_button_new_with_range(0, 0, 25);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(L.max_spin), TRUE);
    gtk_entry_set_width_chars(GTK_ENTRY(L.max_spin), 6);
    gtk_box_pack_start(GTK_BOX(row), L.max_spin, FALSE, FALSE, 0);
    L.max_note = lab("MHz", 1);
    gtk_box_pack_start(GTK_BOX(row), L.max_note, FALSE, FALSE, 0);
    L.r_core = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(L.r_all), "per core");
    gtk_widget_set_margin_start(L.r_core, 16);
    gtk_box_pack_start(GTK_BOX(row), L.r_core, FALSE, FALSE, 0);
    L.edit = gtk_button_new_with_mnemonic("E_dit...");
    gtk_box_pack_start(GTK_BOX(row), L.edit, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    L.boost_reason = wrap();
    gtk_box_pack_start(GTK_BOX(box), L.boost_reason, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    L.apply_boost = gtk_button_new_with_mnemonic("Appl_y");
    /* MNEMONIC-END */
    gtk_widget_set_tooltip_text(L.apply_boost, "Apply the boost, EPP and highest clock shown here");
    gtk_box_pack_start(GTK_BOX(row), L.apply_boost, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    /* Shown only (B3): no input widget at all - SRS never sets these (the NEVER list) */
    L.shown_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_pack_start(GTK_BOX(L.shown_box), head("Shown only (SRS does not change these)"), FALSE, FALSE, 0);
    L.shown = wrap();
    gtk_box_pack_start(GTK_BOX(L.shown_box), L.shown, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), L.shown_box, FALSE, FALSE, 0);
    g_signal_connect(L.apply_lim, "clicked", G_CALLBACK(on_apply_lim), NULL);
    g_signal_connect(L.apply_boost, "clicked", G_CALLBACK(on_apply_boost), NULL);
    g_signal_connect(L.edit, "clicked", G_CALLBACK(on_edit), NULL);
    g_signal_connect(L.max_spin, "value-changed", G_CALLBACK(on_max), NULL);
    g_signal_connect(L.b_on, "toggled", G_CALLBACK(on_boost), NULL);
    g_signal_connect(L.epp, "changed", G_CALLBACK(on_epp), NULL);
    gtk_widget_show_all(box);
    gtk_widget_set_no_show_all(L.lim_reason, TRUE);
    gtk_widget_set_no_show_all(L.lim_info, TRUE);
    gtk_widget_set_no_show_all(L.boost_reason, TRUE);
    gtk_widget_hide(L.lim_reason);
    gtk_widget_hide(L.lim_info);
    gtk_widget_hide(L.boost_reason);
    cpwl_refresh();
    return box;
}

void cpwl_closed(void) { L.page = NULL; }

void cpwl_refresh(void)
{
    const cpw_view *v = cpw_view_get();
    const char *gl, *gb;
    char t[900];
    int i, greyed, any_range = 1, lo, hi;
    if (!L.page) return;
    L.filling = 1;
    if (v->open != L.was_open) { memset(L.edited, 0, sizeof L.edited); L.max_edited = L.boost_edited = L.epp_edited = 0; L.was_open = v->open; }
    gl = cpw_gate_why(0);
    greyed = gl[0] != 0;
    for (i = 0; i < CS_LIM_N; i++) {
        int st = start_lim(i), nw, cur;
        if (st >= 0) snprintf(t, sizeof t, "%d %s", st, ctune_lim_unit(i)); else snprintf(t, sizeof t, "not read");
        gtk_label_set_text(GTK_LABEL(L.start[i]), t);
        if (now_lim(i, &nw)) snprintf(t, sizeof t, "%d %s", nw, ctune_lim_unit(i)); else snprintf(t, sizeof t, ctw_last_sample() ? "not read" : "not read yet");
        gtk_label_set_text(GTK_LABEL(L.now[i]), t);
        if (!bounds(i, &lo, &hi)) {
            if (i == CS_LIM_TCTL) snprintf(t, sizeof t, "(%d .. %d; only lower)", lo, hi); else snprintf(t, sizeof t, "(%d .. %d)", lo, hi);
            gtk_spin_button_set_range(GTK_SPIN_BUTTON(L.spin[i]), lo, hi);
            cur = v->open && v->s.dinit && v->s.v_cur.lim[i] >= 0 ? v->s.v_cur.lim[i] : st;
            if (!L.edited[i] && cur >= 0) gtk_spin_button_set_value(GTK_SPIN_BUTTON(L.spin[i]), cur);
        } else { snprintf(t, sizeof t, "(range not known)"); any_range = 0; }
        gtk_label_set_text(GTK_LABEL(L.range[i]), t);
        gtk_widget_set_sensitive(L.spin[i], !greyed && bounds(i, &lo, &hi) == 0 && !(v->open && (v->s.lim_ro & (1u << i))));
    }
    if (greyed) markup(L.lim_reason, "#d9730d", gl);
    else if (v->quiet > 0) markup(L.lim_reason, "#d9730d", v->quiet_why);
    else if (!any_range && v->have_svc && ctw_last_sample()) {   /* no start value to bound a limit with: nothing can be sent */
        const cpm_sample *cs = ctw_last_sample();
        snprintf(t, sizeof t, "The limits cannot be read now, so SRS has no start values to set their ranges from: %s", cs->pm_why[0] ? cs->pm_why : "the PM table was not read");
        markup(L.lim_reason, "#d9730d", t);
    }
    else markup(L.lim_reason, NULL, "");
    t[0] = 0;
    if (!greyed && v->have_svc && !v->agreed) snprintf(t, sizeof t, "Apply asks you to accept the CPU agreement (version %d) first.", CPU_AGREEMENT_VERSION);
    else if (!greyed && v->have_svc && !v->svc_rc && v->sv.agreement != CPU_AGREEMENT_VERSION) snprintf(t, sizeof t, "Apply asks for the administrator's acceptance of the CPU agreement first (the administrator password).");
    else if (!greyed && v->ask) snprintf(t, sizeof t, "Apply asks first: %s", v->ask_why);
    else if (!greyed && v->quiet < 0) snprintf(t, sizeof t, "%s: Apply asks first.", v->quiet_why);
    markup(L.lim_info, NULL, t);
    gtk_widget_set_sensitive(L.apply_lim, !greyed && any_range && !v->busy && v->quiet <= 0);
    /* Boost & power plan */
    gb = cpw_gate_why(1);
    {
        int b = cur_boost(), m = cur_max(), mlo = 0, mhi = 0, eg = epp_locked();
        const char *e = cur_epp();
        if (!L.boost_edited && b >= 0) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(b ? L.b_on : L.b_off), TRUE);
        if (v->ps_ok && strcmp(L.epp_list, v->ps.epp_avail)) {   /* the words this kernel offers */
            char *w = g_strdup(v->ps.epp_avail), *tok, *sv = NULL;
            gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(L.epp));
            for (tok = strtok_r(w, " \n", &sv); tok; tok = strtok_r(NULL, " \n", &sv)) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(L.epp), tok);
            g_free(w);
            snprintf(L.epp_list, sizeof L.epp_list, "%s", v->ps.epp_avail);
            L.epp_edited = 0;
        }
        if (!L.epp_edited && e[0]) {
            GtkTreeModel *md = gtk_combo_box_get_model(GTK_COMBO_BOX(L.epp));
            GtkTreeIter it;
            int k = 0, ok = gtk_tree_model_get_iter_first(md, &it);
            for (; ok; ok = gtk_tree_model_iter_next(md, &it), k++) {
                char *s = NULL;
                gtk_tree_model_get(md, &it, 0, &s, -1);
                if (s && !strcmp(s, e)) gtk_combo_box_set_active(GTK_COMBO_BOX(L.epp), k);
                g_free(s);
            }
        }
        if (eg) snprintf(t, sizeof t, "(greyed: %s)", v->ps_ok && v->ps.epp_lock_gov ? "the 'performance' governor holds EPP at performance" : v->ps.epp_why[0] ? v->ps.epp_why : "EPP cannot be set now");
        else t[0] = 0;
        gtk_label_set_text(GTK_LABEL(L.epp_note), t);
        /* (I-5 ruling) the highest clock's bounds come from the kernel's cpufreq files as this user reads them: the service exposes none, and checks every value */
        if (v->ps_ok && v->ps.n > 0 && v->ps.min_khz[0] > 0 && v->ps.top_khz[0] > 0) { mlo = (int)(v->ps.min_khz[0] / 1000); mhi = (int)(v->ps.top_khz[0] / 1000); }
        if (mhi > mlo) gtk_spin_button_set_range(GTK_SPIN_BUTTON(L.max_spin), mlo, mhi);
        if (!L.max_edited && m > 0) gtk_spin_button_set_value(GTK_SPIN_BUTTON(L.max_spin), m);
        max_note();
        gtk_widget_set_sensitive(L.b_on, !gb[0]);
        gtk_widget_set_sensitive(L.b_off, !gb[0]);
        gtk_widget_set_sensitive(L.epp, !gb[0] && !eg);
        gtk_widget_set_sensitive(L.max_spin, !gb[0] && mhi > mlo);
        gtk_widget_set_sensitive(L.r_all, !gb[0]);
        gtk_widget_set_sensitive(L.r_core, !gb[0]);
        gtk_widget_set_sensitive(L.edit, !gb[0] && !v->busy && v->quiet <= 0 && mhi > mlo);   /* no range read from the kernel: no input at all */
    }
    if (gb[0]) markup(L.boost_reason, "#d9730d", gb);
    else if (v->quiet > 0) markup(L.boost_reason, "#d9730d", v->quiet_why);
    else markup(L.boost_reason, NULL, "");
    gtk_widget_set_sensitive(L.apply_boost, !gb[0] && !v->busy && v->quiet <= 0);
    /* Shown only: B3 has no PM field SRS reads on this CPU (IR-16 not provided): "not read" */
    gtk_label_set_text(GTK_LABEL(L.shown), "Boost override (Fmax): not read     PBO scalar: not read - this CPU's PM table has no field SRS reads for them. "
                                           "AMD is expected to lock the boost clock on X3D CPUs; SRS never raises it.");
    L.filling = 0;
}

/* ---- (Task 15) what the Profiles page reads, and Load into the tables (sends nothing) ---- */
int cpwl_start(int i) { return i >= 0 && i < CS_LIM_N ? start_lim(i) : -1; }
int cpwl_now(int i, int *v) { return i >= 0 && i < CS_LIM_N && now_lim(i, v); }
int cpwl_bounds(int i, int *lo, int *hi) { return i >= 0 && i < CS_LIM_N ? bounds(i, lo, hi) : -1; }

static void skip_add(char *s, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void skip_add(char *s, size_t n, const char *fmt, ...)
{
    va_list ap;
    size_t l = strlen(s);
    if (l + 3 >= n) return;
    if (l) { snprintf(s + l, n - l, "; "); l += 2; }
    va_start(ap, fmt);
    vsnprintf(s + l, n - l, fmt, ap);
    va_end(ap);
}

int cpwl_load(const ctune_values *v, char *sk, size_t n)
{
    int i, k = 0, lo, hi, m = -1, mixed = 0;
    if (!L.page) return 0;
    for (i = 0; i < CS_LIM_N; i++) {
        if (v->lim[i] < 0) continue;
        if (bounds(i, &lo, &hi) || v->lim[i] < lo || v->lim[i] > hi) {
            skip_add(sk, n, "%s %d %s (outside the range SRS's service allows now)", ctune_lim_name(i), v->lim[i], ctune_lim_unit(i));
            continue;
        }
        L.filling = 1;
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(L.spin[i]), v->lim[i]);
        L.filling = 0;
        L.edited[i] = 1;
        k++;
    }
    if (v->boost >= 0) {
        L.filling = 1;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(v->boost ? L.b_on : L.b_off), TRUE);
        L.filling = 0;
        L.boost_edited = 1;
        k++;
    }
    if (v->epp[0]) {
        GtkTreeModel *md = gtk_combo_box_get_model(GTK_COMBO_BOX(L.epp));
        GtkTreeIter it;
        int j = 0, ok = gtk_tree_model_get_iter_first(md, &it), hit = 0;
        for (; ok && !hit; ok = gtk_tree_model_iter_next(md, &it), j++) {
            char *s = NULL;
            gtk_tree_model_get(md, &it, 0, &s, -1);
            if (s && !strcmp(s, v->epp)) { L.filling = 1; gtk_combo_box_set_active(GTK_COMBO_BOX(L.epp), j); L.filling = 0; hit = 1; }
            g_free(s);
        }
        if (hit) { L.epp_edited = 1; k++; }
        else skip_add(sk, n, "EPP %s (the kernel does not offer it now)", v->epp);
    }
    for (i = 0; i < CT_MAX_CORES; i++) {
        if (v->max_mhz[i] < 0) continue;
        if (m < 0) m = v->max_mhz[i]; else if (m != v->max_mhz[i]) mixed = 1;
    }
    if (m > 0 && mixed) skip_add(sk, n, "the highest clock per core (this tab sets one value for every core: Apply the profile for its per-core values)");
    else if (m > 0) {
        L.filling = 1;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(L.r_all), TRUE);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(L.max_spin), m);
        L.filling = 0;
        if (gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(L.max_spin)) != m) skip_add(sk, n, "the highest clock %d MHz (outside the range the kernel offers)", m);
        else { L.max_edited = 1; k++; }
        max_note();
    }
    return k;
}

/* ---- tests ---- */
static void count_inputs(GtkWidget *w, int *n)
{
    GList *l, *k;
    if (GTK_IS_ENTRY(w) || GTK_IS_TOGGLE_BUTTON(w) || GTK_IS_COMBO_BOX(w) || GTK_IS_RANGE(w)) (*n)++;
    if (!GTK_IS_CONTAINER(w)) return;
    l = gtk_container_get_children(GTK_CONTAINER(w));
    for (k = l; k; k = k->next) count_inputs(k->data, n);
    g_list_free(l);
}
void cpwl_dump(FILE *f)
{
    int i, n = 0;
    char *e;
    if (!L.page) { fprintf(f, "limits page: none\n"); return; }
    for (i = 0; i < CS_LIM_N; i++)
        fprintf(f, "lim %s: start %s | now %s | set %d | %s | %s\n", ctune_lim_name(i), gtk_label_get_text(GTK_LABEL(L.start[i])), gtk_label_get_text(GTK_LABEL(L.now[i])),
                gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(L.spin[i])), gtk_label_get_text(GTK_LABEL(L.range[i])), gtk_widget_is_sensitive(L.spin[i]) ? "input" : "greyed");
    fprintf(f, "lim-reason: %s\n", gtk_widget_get_visible(L.lim_reason) ? gtk_label_get_text(GTK_LABEL(L.lim_reason)) : "");
    fprintf(f, "lim-info: %s\n", gtk_widget_get_visible(L.lim_info) ? gtk_label_get_text(GTK_LABEL(L.lim_info)) : "");
    fprintf(f, "apply-limits: %s\n", gtk_widget_is_sensitive(L.apply_lim) ? "enabled" : "greyed");
    fprintf(f, "boost: %s | %s\n", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(L.b_on)) ? "on" : "off", gtk_widget_is_sensitive(L.b_on) ? "input" : "greyed");
    e = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(L.epp));
    fprintf(f, "epp: %s | %s | %s\n", e ? e : "", gtk_widget_is_sensitive(L.epp) ? "input" : "greyed", gtk_label_get_text(GTK_LABEL(L.epp_note)));
    g_free(e);
    fprintf(f, "max: %d | %s\n", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(L.max_spin)), gtk_label_get_text(GTK_LABEL(L.max_note)));
    fprintf(f, "boost-reason: %s\n", gtk_widget_get_visible(L.boost_reason) ? gtk_label_get_text(GTK_LABEL(L.boost_reason)) : "");
    fprintf(f, "apply-boost: %s\n", gtk_widget_is_sensitive(L.apply_boost) ? "enabled" : "greyed");
    fprintf(f, "shown-only: %s\n", gtk_label_get_text(GTK_LABEL(L.shown)));
    count_inputs(L.shown_box, &n);
    fprintf(f, "shown-only inputs: %d\n", n);
}

int cpwl_script(const char *cmd, const char *a1, const char *rest, FILE *log)
{
    int i;
    if (!L.page) { fprintf(log, "%s: no Limits page\n", cmd); return !strcmp(cmd, "set") || !strcmp(cmd, "press") || !strcmp(cmd, "boost") || !strcmp(cmd, "epp") || !strcmp(cmd, "maxall"); }
    if (!strcmp(cmd, "set")) {   /* set PPT 120 */
        for (i = 0; i < CS_LIM_N && strcasecmp(a1, ctune_lim_name(i)); i++) ;
        if (i == CS_LIM_N) fprintf(log, "set: no limit %s\n", a1);
        else { gtk_spin_button_set_value(GTK_SPIN_BUTTON(L.spin[i]), atoi(rest)); fprintf(log, "set %s: %d\n", a1, gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(L.spin[i]))); }
        return 1;
    }
    if (!strcmp(cmd, "press")) {
        GtkWidget *b = !strcmp(a1, "apply-limits") ? L.apply_lim : !strcmp(a1, "apply-boost") ? L.apply_boost : NULL;
        if (!b) fprintf(log, "press: no button %s\n", a1);
        else if (!gtk_widget_is_sensitive(b)) fprintf(log, "press %s: greyed\n", a1);
        else { cpw_test_click(b); fprintf(log, "press %s: pressed\n", a1); }
        return 1;
    }
    if (!strcmp(cmd, "boost")) { gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(!strcmp(a1, "on") ? L.b_on : L.b_off), TRUE); L.boost_edited = 1; return 1; }
    if (!strcmp(cmd, "maxall")) { gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(L.r_all), TRUE); gtk_spin_button_set_value(GTK_SPIN_BUTTON(L.max_spin), atoi(a1)); L.max_edited = 1; return 1; }
    if (!strcmp(cmd, "epp")) {
        GtkTreeModel *md = gtk_combo_box_get_model(GTK_COMBO_BOX(L.epp));
        GtkTreeIter it;
        int k = 0, ok = gtk_tree_model_get_iter_first(md, &it), hit = 0;
        for (; ok; ok = gtk_tree_model_iter_next(md, &it), k++) {
            char *s = NULL;
            gtk_tree_model_get(md, &it, 0, &s, -1);
            if (s && !strcmp(s, a1)) { gtk_combo_box_set_active(GTK_COMBO_BOX(L.epp), k); hit = 1; }
            g_free(s);
        }
        L.epp_edited = 1;
        fprintf(log, "epp %s: %s\n", a1, hit ? "chosen" : "not offered");
        return 1;
    }
    return 0;
}
