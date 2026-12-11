/* agree_dialog.c - see agree_dialog.h. The widgets, sizes, margins and words are those of GPU tuning's Unlock dialog as it was
 * before 4.0 (gpu_tune_gui.c on_unlock, unlock_check, unlock_activate): GPU tuning keeps behaving exactly as before.
 *
 * (4.0.1, D1) The heading, the paragraphs and the extra widget are in a scrolled area that is never taller than the screen
 * allows: the work area of the monitor the parent window is on, less the dialog's fixed part (the tick box, the field, the
 * "Not yet" line, the buttons) and room for a title bar and a panel or two. The tick box, the field and the buttons stay below the
 * scrolled area, so they are always on screen. When the text fits, the area is as tall as the text and no scroll bar shows
 * (the dialog looks as before). Page Up and Page Down scroll the text from anywhere in the dialog.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "agree_dialog.h"
#include "gpu_tune_gui_dlg.h"

#include <stdlib.h>
#include <string.h>

static FILE *g_alog;
void srs_agreement_dialog_log(FILE *f) { g_alog = f; }

typedef struct { GtkWidget *d, *ok, *tick, *entry, *hint; const char *words, *title; } agr_t;

#define AGR_FRAME_PX 120     /* room for the title bar and a panel or two (Wayland gives the whole monitor as the work area) */
#define AGR_TEXT_MIN_PX 150  /* the scrolled text is never smaller than this, even on a tiny screen */

static GtkWidget *wlabel(const char *text, int wrap80)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), wrap80 ? 84 : 100);
    if (wrap80) gtk_label_set_width_chars(GTK_LABEL(l), 84);
    return l;
}

static void agr_check(GtkWidget *w, gpointer d)
{
    agr_t *u = d;
    (void)w;
    gtk_widget_set_sensitive(u->ok, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->tick)) &&
                                    !strcmp(gtk_entry_get_text(GTK_ENTRY(u->entry)), u->words));
}

/* the "Not yet" line (agr_activate) */
static char *agr_notyet(const agr_t *u)
{
    return g_strdup_printf("Not yet: tick the box above and type %s exactly (capital letters), then press Enter or %s.", u->words, u->title);
}

/* Page Up / Page Down (no Shift, Ctrl or Alt) scroll the agreement's text wherever the focus is. (The labels take no focus;
   the scrolled area itself can take it in GTK3 - one more Tab stop, where the arrow keys scroll it. The focus starts on
   Cancel, as before.) Page keys with a modifier are left to GTK */
static gboolean agr_key(GtkWidget *w, GdkEventKey *e, gpointer d)
{
    GtkAdjustment *a = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(d));
    double v = gtk_adjustment_get_value(a), p = gtk_adjustment_get_page_increment(a);
    (void)w;
    if (e->state & gtk_accelerator_get_default_mod_mask()) return FALSE;
    if (e->keyval == GDK_KEY_Page_Up || e->keyval == GDK_KEY_KP_Page_Up) v -= p;
    else if (e->keyval == GDK_KEY_Page_Down || e->keyval == GDK_KEY_KP_Page_Down) v += p;
    else return FALSE;
    gtk_adjustment_set_value(a, v);   /* (GTK keeps it within the text) */
    return TRUE;
}

/* the most height the scrolled text may take: the work area of the parent's monitor (else the primary one, else the first)
   less fixed (the rest of the dialog) and AGR_FRAME_PX; -1 = no monitor known (no limit) */
static int agr_text_max(GtkWindow *parent, int fixed)
{
    GdkDisplay *dp = parent ? gtk_widget_get_display(GTK_WIDGET(parent)) : gdk_display_get_default();
    GdkWindow *gw = parent ? gtk_widget_get_window(GTK_WIDGET(parent)) : NULL;
    GdkMonitor *m = NULL;
    GdkRectangle wa;
    int h;
    if (!dp) return -1;
    if (gw) m = gdk_display_get_monitor_at_window(dp, gw);
    if (!m) m = gdk_display_get_primary_monitor(dp);
    if (!m && gdk_display_get_n_monitors(dp) > 0) m = gdk_display_get_monitor(dp, 0);
    if (!m) return -1;
    gdk_monitor_get_workarea(m, &wa);
    h = wa.height - fixed - AGR_FRAME_PX;
    return h < AGR_TEXT_MIN_PX ? AGR_TEXT_MIN_PX : h;
}

/* Enter in the words field accepts when the tick and the words are right; otherwise it only says what is missing and never
   cancels (as GPU tuning's dialog always did: the owner's RTM test, U1). The words must match exactly, capital letters too */
static void agr_activate(GtkEntry *e, gpointer d)
{
    agr_t *u = d;
    char *t;
    (void)e;
    if (gtk_widget_is_sensitive(u->ok)) { gtk_dialog_response(GTK_DIALOG(u->d), GTK_RESPONSE_OK); return; }
    t = agr_notyet(u);
    gtk_label_set_text(GTK_LABEL(u->hint), t);
    g_free(t);
    gtk_widget_show(u->hint);
    if (g_alog) { fprintf(g_alog, "unlock: Enter in the field - not yet (nothing cancelled)\n"); fflush(g_alog); }
}

int srs_agreement_dialog_ex(GtkWindow *parent, const char *title, const char *heading, const char *words, srs_agree_par_fn par,
                            int *hold, GtkWidget **cur, GtkWidget *extra)
{
    /* MNEMONIC-MENU: agreement-dialog */
    GtkWidget *dl = gtk_dialog_new_with_buttons(title, parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, NULL, NULL), *c, *area, *box, *row, *l;
    GtkWidget *sw, *text;
    GtkStyleContext *sc;
    agr_t u;
    char *lab, *mk, *ty;
    const char *head, *t;
    int i, r, wmin, dh, sh;
    c = gtk_dialog_add_button(GTK_DIALOG(dl), "_Cancel", GTK_RESPONSE_CANCEL);
    lab = g_strdup_printf("_%s", title);
    u.ok = gtk_dialog_add_button(GTK_DIALOG(dl), lab, GTK_RESPONSE_OK);
    g_free(lab);
    sc = gtk_widget_get_style_context(u.ok);
    gtk_style_context_add_class(sc, "destructive-action");
    gtk_dialog_set_default_response(GTK_DIALOG(dl), GTK_RESPONSE_CANCEL);   /* Enter and Escape cancel */
    gtk_widget_set_can_default(c, TRUE);
    gtk_widget_grab_default(c);
    gtk_window_set_default_size(GTK_WINDOW(dl), 760, -1);
    g_object_set_data(G_OBJECT(dl), "cancel", c);
    area = gtk_dialog_get_content_area(GTK_DIALOG(dl));
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(box), 14);
    gtk_box_pack_start(GTK_BOX(area), box, TRUE, TRUE, 0);
    /* (4.0.1, D1) the heading, the paragraphs and the extra widget scroll (up and down only); the rest stays below them */
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sw), TRUE);   /* as tall as the text, up to the limit */
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_NONE);
    atk_object_set_name(gtk_widget_get_accessible(sw), "Agreement text");   /* (a screen reader names the scrolled area) */
    gtk_box_pack_start(GTK_BOX(box), sw, FALSE, TRUE, 0);   /* (it takes the window's spare height only when the text scrolls: below) */
    text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_add(GTK_CONTAINER(sw), text);   /* (GTK puts it in a viewport) */
    if (GTK_IS_VIEWPORT(gtk_bin_get_child(GTK_BIN(sw)))) gtk_viewport_set_shadow_type(GTK_VIEWPORT(gtk_bin_get_child(GTK_BIN(sw))), GTK_SHADOW_NONE);
    l = wlabel(NULL, 1);
    mk = g_markup_printf_escaped("<big><b>%s</b></big>", heading);
    gtk_label_set_markup(GTK_LABEL(l), mk);
    g_free(mk);
    {   /* the orange heading, whether or not GPU tuning's page loaded the same rule */
        static int css_done;
        if (!css_done) {
            GtkCssProvider *cp = gtk_css_provider_new();
            css_done = 1;
            gtk_css_provider_load_from_data(cp, ".burner-orange { color: #d9730d; }", -1, NULL);
            gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(cp), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            g_object_unref(cp);
        }
    }
    gtk_style_context_add_class(gtk_widget_get_style_context(l), "burner-orange");
    gtk_widget_set_margin_top(l, 8);
    gtk_box_pack_start(GTK_BOX(text), l, FALSE, FALSE, 2);
    for (i = 0; par && (t = par(i, &head)); i++) {
        l = wlabel(NULL, 1);
        mk = head && head[0] ? g_markup_printf_escaped("<b>%s</b> %s", head, t) : g_markup_printf_escaped("%s", t);
        gtk_label_set_markup(GTK_LABEL(l), mk);
        g_free(mk);
        gtk_widget_set_margin_top(l, 6);
        gtk_box_pack_start(GTK_BOX(text), l, FALSE, FALSE, 0);
    }
    if (extra) gtk_box_pack_start(GTK_BOX(text), extra, FALSE, FALSE, 0);
    u.d = dl;
    u.words = words;
    u.title = title;
    u.tick = gtk_check_button_new_with_mnemonic("I have _read this and I accept the risk.");
    u.entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(u.entry), 12);
    gtk_entry_set_activates_default(GTK_ENTRY(u.entry), FALSE);   /* its own Enter: agr_activate */
    gtk_widget_set_margin_top(u.tick, 10);
    gtk_box_pack_start(GTK_BOX(box), u.tick, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    ty = g_strdup_printf("Type %s (in capital letters) to unlock:", words);
    l = gtk_label_new(ty);
    g_free(ty);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_box_pack_start(GTK_BOX(row), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), u.entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 4);
    u.hint = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(u.hint), 0);
    gtk_label_set_line_wrap(GTK_LABEL(u.hint), TRUE);
    gtk_widget_set_no_show_all(u.hint, TRUE);   /* shown only by agr_activate (gtd_run shows the rest of the dialog) */
    gtk_box_pack_start(GTK_BOX(box), u.hint, FALSE, FALSE, 0);
    g_signal_connect(u.tick, "toggled", G_CALLBACK(agr_check), &u);
    g_signal_connect(u.entry, "changed", G_CALLBACK(agr_check), &u);
    g_signal_connect(u.entry, "activate", G_CALLBACK(agr_activate), &u);
    agr_check(NULL, &u);
    g_signal_connect(dl, "key-press-event", G_CALLBACK(agr_key), sw);
    /* (4.0.1, D1) the text's height limit. The dialog's fixed part is measured with the "Not yet" line shown (so the buttons
       stay on screen when it appears) at the width the dialog opens with; the scrolled area's own natural height is the text's */
    gtk_widget_show_all(box);   /* (the hint stays hidden: no_show_all) */
    mk = agr_notyet(&u);
    gtk_label_set_text(GTK_LABEL(u.hint), mk);
    g_free(mk);
    gtk_widget_show(u.hint);
    gtk_widget_get_preferred_width(dl, &wmin, NULL);
    if (wmin < 760) wmin = 760;
    gtk_widget_get_preferred_height_for_width(dl, wmin, NULL, &dh);
    gtk_widget_get_preferred_height(sw, NULL, &sh);
    gtk_widget_hide(u.hint);
    gtk_label_set_text(GTK_LABEL(u.hint), "");
    i = agr_text_max(parent, dh - sh);
    if (i > 0) {
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sw), i);
        /* when the text does not fit: a scroll bar that is always seen, not one that shows only on hover. (Only then: a
           scroll bar that is not an overlay takes its width even when hidden, and the dialog would be wider than before) */
        if (sh > i) {
            gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(sw), FALSE);
            gtk_box_set_child_packing(GTK_BOX(box), sw, TRUE, TRUE, 0, GTK_PACK_START);   /* a taller window shows more of the text */
        } else   /* it fits: the text area never gives up height (the "Not yet" line makes the window taller, as in 4.0.0) */
            gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), sh);
    }
    /* MNEMONIC-END */
    r = gtd_run(&dl, hold, cur);
    gtd_end(&dl);   /* (u is on this stack: the signal handlers are gone with the dialog) */
    return r == GTK_RESPONSE_OK;
}

int srs_agreement_dialog(GtkWindow *parent, const char *title, const char *words, srs_agree_par_fn par, int *hold, GtkWidget **cur)
{
    return srs_agreement_dialog_ex(parent, title, title, words, par, hold, cur, NULL);
}
