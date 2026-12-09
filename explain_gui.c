/* SPDX-License-Identifier: GPL-3.0-or-later */
/* explain_gui.c - the "Problems and errors" page (SRS 3.1); see explain_gui.h. The same one-screen pattern as Quick tune:
 * what the PC says on the left, what it means and what to do on the right, one action per row.
 *
 * The logs are read (in a worker thread) when the page is first shown, never when the tab is only built.
 *
 * Tests (SRS_TESTING=1, made-up logs only - see explain.h): SRS_TEST_EXPLAIN_GUI_DUMP=FILE writes the page's state once
 * the logs are read (after SRS_TEST_EXPLAIN_SELECT=N picks row N, SRS_TEST_EXPLAIN_PASTE=TEXT is explained through the box,
 * SRS_TEST_EXPLAIN_PRESS=copy,device presses those buttons), SRS_TEST_EXPLAIN_SHOT=FILE.png saves a picture of the window,
 * then SRS ends (SRS_TEST_TAB_HOLD: it stays).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "explain_gui.h"
#include "explain.h"
#include "sec.h"
#include "srs.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { COL_LEVEL, COL_COUNT, COL_LINE, COL_FIRST, COL_LAST, COL_FROM, COL_COLOR, COL_IDX, COL_N };

typedef struct {
    GtkWidget *page, *period, *which, *harmless, *hidden, *reread, *status;
    GtkWidget *list, *expl, *devbtn, *copybtn, *copied, *paste, *explain, *clear;
    GtkListStore *store;
    const ex_set *set;
    ex_report rep;                /* the logs' groups (owned) */
    GPtrArray *pasted;            /* char* lines explained through the box, shown first */
    int loading, gen, dead;
    char devitem[32];
    char copytext[16384];         /* what Copy for a bug report put on the clipboard (tests read it) */
    void (*open_item)(const char *id);
    int tested;                   /* the test's steps ran once */
    int started;                  /* the logs were read once (on the page's first showing) */
    char opened[64];
} egui;

typedef struct { egui *G; int gen, period, which, all; ex_report rep; } job;

static void aname(GtkWidget *w, const char *name)
{
    AtkObject *a = gtk_widget_get_accessible(w);
    if (a) atk_object_set_name(a, name);
}
static GtkWidget *lbl(const char *t, int wrap)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (wrap) { gtk_label_set_line_wrap(GTK_LABEL(l), TRUE); gtk_label_set_max_width_chars(GTK_LABEL(l), 120); }
    return l;
}
static const char *level_color(int level)
{
    static const char *const c[EX_NLEVEL] = { "#26a269", "#1c71d8", "#d9730d", "#c01c28" };
    return level >= 0 && level < EX_NLEVEL ? c[level] : "#77767b";
}
static void when(long long t, char *b, size_t n)
{
    time_t tt = (time_t)t;
    struct tm tm;
    if (!t || !localtime_r(&tt, &tm)) { snprintf(b, n, "-"); return; }
    strftime(b, n, "%b %d %H:%M:%S", &tm);
}

/* ---------------------------------------------------------------- the explanation (right) */
typedef struct { GtkTextBuffer *b; GtkTextIter *it; } tctx;
static void t_emit(void *ctx, int kind, int n, const char *text)
{
    tctx *c = ctx;
    char b[4200];
    const char *tag = kind == EX_K_HEAD ? "head" : kind == EX_K_NOTE ? "note" : kind == EX_K_SOURCE ? "source" : NULL;
    if (kind == EX_K_HEAD) snprintf(b, sizeof b, "\n%s\n", text);
    else if (kind == EX_K_ITEM) snprintf(b, sizeof b, "%d. %s\n", n, text);
    else if (kind == EX_K_WORD || kind == EX_K_SOURCE) snprintf(b, sizeof b, "• %s\n", text);
    else if (kind == EX_K_NOTE) snprintf(b, sizeof b, "\n%s\n", text);
    else snprintf(b, sizeof b, "%s\n", text);
    if (tag) gtk_text_buffer_insert_with_tags_by_name(c->b, c->it, b, -1, tag, NULL);
    else gtk_text_buffer_insert(c->b, c->it, b, -1);
}

/* the line of row i: a pasted line (i < pasted) or a log group */
static const char *row_line(egui *G, int i, int *origin)
{
    int np = (int)G->pasted->len;
    if (i < np) { *origin = EX_FROM_ANY; return g_ptr_array_index(G->pasted, i); }
    i -= np;
    if (i < 0 || i >= G->rep.n) return NULL;
    *origin = G->rep.g[i].origin;
    return G->rep.g[i].msg;
}

static void show_expl(egui *G, int i)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(G->expl));
    GtkTextIter it;
    char msg[EX_MAXLINE], parts[EX_MAXPARTS][EX_PARTLEN], head[EX_MAXLINE + 100];
    const char *line;
    int org = EX_FROM_ANY, k = -1;
    ex_device dev;
    gtk_text_buffer_set_text(b, "", -1);
    gtk_text_buffer_get_end_iter(b, &it);
    memset(&dev, 0, sizeof dev);
    G->devitem[0] = 0;
    gtk_widget_hide(G->copied);
    line = i >= 0 ? row_line(G, i, &org) : NULL;
    if (!line) {
        gtk_text_buffer_insert_with_tags_by_name(b, &it, "Choose a line on the left to see what it means, or paste a line into \"Explain a line\" below.", -1, "note", NULL);
        gtk_widget_set_sensitive(G->devbtn, FALSE);
        gtk_widget_set_sensitive(G->copybtn, FALSE);
        return;
    }
    ex_clean(line, msg, sizeof msg, &org);
    if (msg[0]) k = ex_match(G->set, msg, org, parts);
    snprintf(head, sizeof head, "%s\n", msg);
    gtk_text_buffer_insert_with_tags_by_name(b, &it, head, -1, "mono", NULL);
    if (k >= 0) {
        tctx c = { b, &it };
        char lv[80];
        snprintf(lv, sizeof lv, "Explained: %s", ex_level_word(G->set->e[k].level));
        gtk_text_buffer_insert_with_tags_by_name(b, &it, lv, -1, ex_level_key(G->set->e[k].level), "bold", NULL);
        gtk_text_buffer_insert(b, &it, "\n", -1);
        if (ex_device_of(&G->set->e[k], parts, &dev)) snprintf(G->devitem, sizeof G->devitem, "%s", dev.item);
        ex_explain(G->set, k, parts, &dev, t_emit, &c);
    } else {
        gtk_text_buffer_insert_with_tags_by_name(b, &it, "Unknown", -1, "unknown", "bold", NULL);
        gtk_text_buffer_insert(b, &it, "\n\nSRS does not know this line yet. Copy for a bug report gives the line with identifiers removed; to suggest "
                               "an explanation, use the \"Suggest an explanation\" form on SRS's GitHub issues page. The lines just before and after it "
                               "in the log often say more.\n", -1);
    }
    gtk_widget_set_sensitive(G->devbtn, G->devitem[0] != 0 && G->open_item != NULL);
    gtk_widget_set_tooltip_text(G->devbtn, G->devitem[0] ? "Open SRS's page for the device this line names" : "This line names no device SRS has a page for");
    gtk_widget_set_sensitive(G->copybtn, TRUE);
}

static int selected(egui *G)
{
    GtkTreeModel *m;
    GtkTreeIter it;
    int i = -1;
    if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(G->list)), &m, &it)) gtk_tree_model_get(m, &it, COL_IDX, &i, -1);
    return i;
}
static void on_sel(GtkTreeSelection *s, gpointer d) { (void)s; show_expl(d, selected(d)); }

/* ---------------------------------------------------------------- the list (left) */
static void add_row(egui *G, int idx, const char *level, const char *color, int count, long long first, long long last, const char *from, const char *line)
{
    GtkTreeIter it;
    char cnt[16], a[40], b[40], shown[300];
    snprintf(cnt, sizeof cnt, "%d", count);
    when(first, a, sizeof a);
    when(last, b, sizeof b);
    snprintf(shown, sizeof shown, "%.297s", line);
    gtk_list_store_append(G->store, &it);
    gtk_list_store_set(G->store, &it, COL_LEVEL, level, COL_COUNT, cnt, COL_FIRST, a, COL_LAST, b, COL_FROM, from, COL_LINE, shown, COL_COLOR, color, COL_IDX, idx, -1);
}

static void fill(egui *G)
{
    int i, np = (int)G->pasted->len;
    char s[900];
    gtk_list_store_clear(G->store);
    for (i = 0; i < np; i++) {
        const char *l = g_ptr_array_index(G->pasted, i);
        char msg[EX_MAXLINE];
        int org, k;
        ex_clean(l, msg, sizeof msg, &org);
        k = ex_match(G->set, msg, org, NULL);
        add_row(G, i, k >= 0 ? ex_level_word(G->set->e[k].level) : "Unknown", level_color(k >= 0 ? G->set->e[k].level : -1), 1, 0, 0, "pasted", msg);
    }
    for (i = 0; i < G->rep.n; i++) {
        const ex_group *g = &G->rep.g[i];
        char lv[40];
        if (g->entry >= 0) snprintf(lv, sizeof lv, "%s", ex_level_word(G->set->e[g->entry].level));
        else snprintf(lv, sizeof lv, "Unknown (%s)", ex_prio_word(g->prio));
        add_row(G, np + i, lv, level_color(g->entry >= 0 ? G->set->e[g->entry].level : -1), g->count, g->first, g->last, g->unit, g->msg);
    }
    if (G->rep.hidden_harmless) snprintf(s, sizeof s, "%d line%s known to be harmless hidden", G->rep.hidden_harmless, G->rep.hidden_harmless == 1 ? "" : "s");
    else s[0] = 0;
    gtk_label_set_text(GTK_LABEL(G->hidden), s);
    snprintf(s, sizeof s, "%s%d warning%s and error%s (repeats grouped).%s%s%s%s%s%s",
             G->loading ? "Reading the logs... " : "", G->rep.n, G->rep.n == 1 ? "" : "s", G->rep.n == 1 ? "" : "s",
             G->rep.kernel_src[0] ? " Kernel lines: " : "", G->rep.kernel_src, G->rep.journal_src[0] ? ". Service lines: " : "", G->rep.journal_src,
             G->rep.note[0] ? ". " : "", G->rep.note);
    if (!G->loading && !G->rep.kernel_src[0] && !G->rep.journal_src[0]) snprintf(s, sizeof s, "Nothing could be read. %s", G->rep.note);
    gtk_label_set_text(GTK_LABEL(G->status), s);
    show_expl(G, -1);
}

static void test_steps(egui *G);

static gboolean job_done(gpointer d)
{
    job *j = d;
    egui *G = j->G;
    if (G->dead || j->gen != G->gen) { ex_report_free(&j->rep); g_free(j); if (G->dead && !--G->loading) g_free(G); else if (!G->dead) G->loading--; return G_SOURCE_REMOVE; }
    ex_report_free(&G->rep);
    G->rep = j->rep;
    G->loading--;
    g_free(j);
    gtk_widget_set_sensitive(G->reread, TRUE);
    fill(G);
    if (!G->tested) test_steps(G);
    return G_SOURCE_REMOVE;
}

static gpointer job_run(gpointer d)
{
    job *j = d;
    ex_collect(j->G->set, j->period, j->which, j->all, &j->rep);
    g_idle_add(job_done, j);
    return NULL;
}

static void reread(egui *G)
{
    job *j = g_new0(job, 1);
    GThread *t;
    j->G = G;
    j->gen = ++G->gen;
    j->period = gtk_combo_box_get_active(GTK_COMBO_BOX(G->period));
    j->which = gtk_combo_box_get_active(GTK_COMBO_BOX(G->which));
    j->all = !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G->harmless));
    if (j->period < 0) j->period = EX_P_BOOT;
    if (j->which < 0) j->which = EX_W_BOTH;
    G->loading++;
    gtk_widget_set_sensitive(G->reread, FALSE);
    gtk_label_set_text(GTK_LABEL(G->status), "Reading the logs...");
    t = g_thread_new("srs-explain", job_run, j);
    g_thread_unref(t);
}
static void on_filter(GtkWidget *w, gpointer d) { (void)w; reread(d); }
/* the first read when the page is first shown (the tab may be built at the window's start without being looked at:
   then nothing is read) */
static void on_first_map(GtkWidget *w, gpointer d)
{
    egui *G = d;
    (void)w;
    if (G->started || G->dead) return;
    G->started = 1;
    reread(G);
}

/* ---------------------------------------------------------------- the actions (right, one per row) */
static void on_device(GtkButton *b, gpointer d)
{
    egui *G = d;
    (void)b;
    snprintf(G->opened, sizeof G->opened, "%s", G->devitem);
    if (G->devitem[0] && G->open_item) G->open_item(G->devitem);
}

static int red(char *s, size_t n)   /* always: SRS's redaction plus IP addresses and the user's name; -1 = out of memory, s is NOT masked (review M-7) */
{
    int was = srs_redact;
    char *r;
    srs_redact = 1;
    errno = 0;
    r = srs_redact_text(s);
    srs_redact = was;
    if (!r && errno == ENOMEM) return -1;
    if (r) { snprintf(s, n, "%s", r); free(r); }
    ex_redact_more(s);
    return 0;
}

static void on_copy(GtkButton *b, gpointer d)
{
    egui *G = d;
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(G->expl));
    GtkTextIter a, e;
    char *t;
    int i = selected(G), org, cnt = 1;
    const char *line = row_line(G, i, &org);
    (void)b;
    if (!line) return;
    gtk_text_buffer_get_bounds(tb, &a, &e);
    t = gtk_text_buffer_get_text(tb, &a, &e, FALSE);
    if (i >= (int)G->pasted->len && i - (int)G->pasted->len < G->rep.n) cnt = G->rep.g[i - G->pasted->len].count;
    snprintf(G->copytext, sizeof G->copytext, "Log line (seen %d time%s; identifiers removed by SRS: host name, serials, MAC and IP addresses, user name):\n%s\n\n"
             "SRS %s - Problems and errors:\n%s", cnt, cnt == 1 ? "" : "s", line, SRS_VERSION, t);
    g_free(t);
    if (red(G->copytext, sizeof G->copytext)) {   /* nothing is copied */
        G->copytext[0] = 0;
        gtk_label_set_text(GTK_LABEL(G->copied), "Copy failed - nothing was copied (out of memory)");
        gtk_widget_show(G->copied);
        return;
    }
    gtk_label_set_text(GTK_LABEL(G->copied), "Copied - identifiers removed");
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), G->copytext, -1);
    gtk_widget_show(G->copied);
}

static void on_explain(GtkButton *b, gpointer d)
{
    egui *G = d;
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(G->paste));
    GtkTextIter a, e;
    char *t, *p, *save = NULL;
    int n = 0, before = (int)G->pasted->len;
    GPtrArray *add = g_ptr_array_new();
    (void)b;
    gtk_text_buffer_get_bounds(tb, &a, &e);
    t = gtk_text_buffer_get_text(tb, &a, &e, FALSE);
    for (p = strtok_r(t, "\n", &save); p && n < 200; p = strtok_r(NULL, "\n", &save)) {
        if (strspn(p, " \t\r") == strlen(p)) continue;
        g_ptr_array_add(add, g_strndup(p, EX_MAXLINE));
        n++;
    }
    g_free(t);
    /* the new lines first, in their order; earlier pasted lines after them */
    {
        GPtrArray *all = g_ptr_array_new_with_free_func(g_free);
        guint i;
        for (i = 0; i < add->len; i++) g_ptr_array_add(all, g_ptr_array_index(add, i));
        for (i = 0; i < (guint)before; i++) g_ptr_array_add(all, g_strdup(g_ptr_array_index(G->pasted, i)));
        g_ptr_array_free(G->pasted, TRUE);
        G->pasted = all;
    }
    g_ptr_array_free(add, TRUE);
    gtk_widget_set_sensitive(G->clear, G->pasted->len > 0);
    fill(G);
    if (n) {
        GtkTreePath *tp = gtk_tree_path_new_from_indices(0, -1);
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(G->list)), tp);
        gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(G->list), tp, NULL, FALSE, 0, 0);
        gtk_tree_path_free(tp);
    }
}

static void on_clear(GtkButton *b, gpointer d)
{
    egui *G = d;
    (void)b;
    g_ptr_array_set_size(G->pasted, 0);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(G->paste)), "", -1);
    gtk_widget_set_sensitive(G->clear, FALSE);
    fill(G);
}

static void on_destroy(GtkWidget *w, gpointer d)
{
    egui *G = d;
    (void)w;
    G->dead = 1;
    ex_report_free(&G->rep);
    g_ptr_array_free(G->pasted, TRUE);
    G->pasted = NULL;
    if (!G->loading) g_free(G);   /* else the reading job frees it when it ends */
}

/* ---------------------------------------------------------------- the menus' "Explain an error..." */
static gboolean focus_idle(gpointer d)   /* once more after the window is up (a window being presented may move the focus) */
{
    GtkWidget *w = d;
    if (gtk_widget_get_toplevel(w) && gtk_widget_is_toplevel(gtk_widget_get_toplevel(w))) gtk_widget_grab_focus(w);
    g_object_unref(w);
    return G_SOURCE_REMOVE;
}
void explain_page_focus_line(GtkWidget *page)
{
    egui *G = page ? g_object_get_data(G_OBJECT(page), "egui") : NULL;
    GtkWidget *p = page ? gtk_widget_get_parent(page) : NULL;
    if (!G || !G->paste) return;   /* (no explanation list: the page shows why, there is no box) */
    if (GTK_IS_STACK(p)) gtk_stack_set_visible_child(GTK_STACK(p), page);
    gtk_widget_grab_focus(G->paste);
    g_idle_add(focus_idle, g_object_ref(G->paste));
}

/* ---------------------------------------------------------------- tests */
static void dump_widget(GtkWidget *w, gpointer d)
{
    FILE *f = d;
    if (GTK_IS_LABEL(w) && gtk_label_get_use_underline(GTK_LABEL(w))) fprintf(f, "mnemonic=%s\n", gtk_label_get_label(GTK_LABEL(w)));
    if (GTK_IS_BUTTON(w) && gtk_button_get_use_underline(GTK_BUTTON(w))) fprintf(f, "mnemonic=%s\n", gtk_button_get_label(GTK_BUTTON(w)));
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), dump_widget, d);
}

static gboolean test_shot(gpointer d)
{
    egui *G = d;
    const char *shot = getenv("SRS_TEST_EXPLAIN_SHOT");
    GtkWidget *top = gtk_widget_get_toplevel(G->page);
    GdkWindow *gw = gtk_widget_get_window(top);
    int x = 0, y = 0;
    /* the page only (not the window's sidebar and the facts of the PC it runs on) */
    if (shot && gw && gtk_widget_translate_coordinates(G->page, top, 0, 0, &x, &y)) {
        GdkPixbuf *pb = gdk_pixbuf_get_from_window(gw, x, y, gtk_widget_get_allocated_width(G->page), gtk_widget_get_allocated_height(G->page));
        if (pb) { gdk_pixbuf_save(pb, shot, "png", NULL, NULL); g_object_unref(pb); }
    }
    if (!getenv("SRS_TEST_TAB_HOLD")) exit(0);
    return G_SOURCE_REMOVE;
}

static void test_steps(egui *G)
{
    const char *dump = getenv("SRS_TEST_EXPLAIN_GUI_DUMP"), *sel = getenv("SRS_TEST_EXPLAIN_SELECT"), *paste = getenv("SRS_TEST_EXPLAIN_PASTE"),
               *press = getenv("SRS_TEST_EXPLAIN_PRESS"), *t = getenv("SRS_TESTING");
    FILE *f;
    GtkTreeModel *m = GTK_TREE_MODEL(G->store);
    GtkTreeIter it;
    GtkTextIter a, e;
    char *txt;
    G->tested = 1;
    if (!dump || !t || strcmp(t, "1")) return;
    gtk_widget_set_has_tooltip(G->list, FALSE);   /* a tooltip under Xvfb's pointer would cover the picture */
    if (paste) {
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(G->paste)), paste, -1);
        gtk_button_clicked(GTK_BUTTON(G->explain));
    }
    if (sel) {
        GtkTreePath *tp = gtk_tree_path_new_from_indices(atoi(sel), -1);
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(G->list)), tp);
        gtk_tree_path_free(tp);
    }
    if (press && strstr(press, "copy") && gtk_widget_get_sensitive(G->copybtn)) gtk_button_clicked(GTK_BUTTON(G->copybtn));
    if (press && strstr(press, "device") && gtk_widget_get_sensitive(G->devbtn)) gtk_button_clicked(GTK_BUTTON(G->devbtn));
    if (!(f = fopen(dump, "w"))) exit(3);
    fprintf(f, "status=%s\nhidden=%s\n", gtk_label_get_text(GTK_LABEL(G->status)), gtk_label_get_text(GTK_LABEL(G->hidden)));
    if (gtk_tree_model_get_iter_first(m, &it)) do {
        char *c[6];
        gtk_tree_model_get(m, &it, COL_LEVEL, &c[0], COL_COUNT, &c[1], COL_FIRST, &c[2], COL_LAST, &c[3], COL_FROM, &c[4], COL_LINE, &c[5], -1);
        fprintf(f, "row=%s|%s|%s|%s|%s|%s\n", c[0], c[1], c[2], c[3], c[4], c[5]);
        for (int i = 0; i < 6; i++) g_free(c[i]);
    } while (gtk_tree_model_iter_next(m, &it));
    {   /* which of the tab's pages is shown, and where the keyboard is (the menus' "Explain an error...") */
        GtkWidget *p = gtk_widget_get_parent(G->page), *top = gtk_widget_get_toplevel(G->page), *fw;
        AtkObject *ao;
        fw = GTK_IS_WINDOW(top) ? gtk_window_get_focus(GTK_WINDOW(top)) : NULL;
        fprintf(f, "shown=%s\nfocus=%s\n", GTK_IS_STACK(p) && gtk_stack_get_visible_child_name(GTK_STACK(p)) ? gtk_stack_get_visible_child_name(GTK_STACK(p)) : "(no stack)",
                !fw ? "(none)" : (ao = gtk_widget_get_accessible(fw)) && atk_object_get_name(ao) ? atk_object_get_name(ao) : "(no name)");
    }
    fprintf(f, "device_button=%d copy_button=%d clear_button=%d opened=%s\n", gtk_widget_get_sensitive(G->devbtn), gtk_widget_get_sensitive(G->copybtn),
            gtk_widget_get_sensitive(G->clear), G->opened);
    {
        AtkObject *ao;
        GtkWidget *ws[] = { G->period, G->which, G->harmless, G->reread, G->list, G->expl, G->devbtn, G->copybtn, G->paste, G->explain, G->clear };
        for (size_t i = 0; i < sizeof ws / sizeof ws[0]; i++)
            fprintf(f, "accessible=%s\n", (ao = gtk_widget_get_accessible(ws[i])) && atk_object_get_name(ao) ? atk_object_get_name(ao) : "(none)");
    }
    dump_widget(G->page, f);
    gtk_text_buffer_get_bounds(gtk_text_view_get_buffer(GTK_TEXT_VIEW(G->expl)), &a, &e);
    txt = gtk_text_buffer_get_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(G->expl)), &a, &e, FALSE);
    fprintf(f, "---explanation\n%s\n---copy\n%s\n---end\n", txt, G->copytext);
    g_free(txt);
    fclose(f);
    g_timeout_add(getenv("SRS_TEST_EXPLAIN_SHOT") ? 1200 : 10, test_shot, G);
}

/* ---------------------------------------------------------------- the page */
static GtkWidget *frame(const char *title, GtkWidget *child)
{
    GtkWidget *f = gtk_frame_new(NULL), *l = gtk_label_new(NULL);
    char *mk = g_markup_printf_escaped("<b>%s</b>", title);
    gtk_label_set_markup(GTK_LABEL(l), mk);
    g_free(mk);
    gtk_frame_set_label_widget(GTK_FRAME(f), l);
    gtk_container_set_border_width(GTK_CONTAINER(child), 6);
    gtk_container_add(GTK_CONTAINER(f), child);
    return f;
}

static GtkWidget *combo(const char *const *items, int n)
{
    GtkWidget *c = gtk_combo_box_text_new();
    int i;
    for (i = 0; i < n; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(c), items[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(c), 0);
    return c;
}

GtkWidget *explain_page_new(void (*open_item)(const char *id))
{
    egui *G = g_new0(egui, 1);
    GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6), *row, *l, *paned, *sw, *right, *bb, *pv, *pb;
    static const char *const periods[EX_NPERIOD] = { "This start-up", "The start-up before", "The last 24 hours", "The last 7 days" };
    static const char *const whichs[3] = { "Kernel and services", "Kernel only", "Services only" };
    static const char *const heads[6] = { "Level", "Count", "Line", "First", "Last", "From" };
    char err[400];
    GtkCellRenderer *cr;
    GtkTextBuffer *tb;
    int i;
    G->open_item = open_item;
    G->pasted = g_ptr_array_new_with_free_func(g_free);
    G->set = ex_builtin(err, sizeof err);   /* loaded here, on the main thread, before any reading job */
    G->page = v;
    gtk_container_set_border_width(GTK_CONTAINER(v), 8);
    g_object_set_data(G_OBJECT(v), "egui", G);
    l = lbl("Problems and errors: this PC's warnings and errors, explained in plain words. Choose a line on the left; what it means and "
            "what you can do are on the right. Nothing is changed and nothing is sent anywhere.", 1);
    gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
    if (!G->set) {
        l = lbl(err, 1);
        gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
        return v;
    }

    /* MNEMONIC-MENU: problems-page (beside the tab bar's Live / Refresh / Copy / Guide / Open in window: gui_gtk.c names this page in those regions) */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    l = gtk_label_new_with_mnemonic("_Period:");
    G->period = combo(periods, EX_NPERIOD);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), G->period);
    aname(G->period, "Period");
    gtk_widget_set_tooltip_text(G->period, "Which time to look at. The start-up before and the last days need a journal kept on disk.");
    gtk_box_pack_start(GTK_BOX(row), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G->period, FALSE, FALSE, 0);
    l = gtk_label_new_with_mnemonic("Fro_m:");
    G->which = combo(whichs, 3);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), G->which);
    aname(G->which, "Lines from");
    gtk_widget_set_tooltip_text(G->which, "The kernel (drivers and hardware) and the system's services, or one of them");
    gtk_box_pack_start(GTK_BOX(row), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G->which, FALSE, FALSE, 0);
    G->harmless = gtk_check_button_new_with_mnemonic("Hide _known harmless lines");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(G->harmless), TRUE);
    aname(G->harmless, "Hide lines known to be harmless");
    gtk_widget_set_tooltip_text(G->harmless, "Lines SRS knows are harmless (printed on many PCs at every start) are left out and counted");
    gtk_box_pack_start(GTK_BOX(row), G->harmless, FALSE, FALSE, 0);
    G->hidden = lbl("", 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(G->hidden), "dim-label");
    gtk_box_pack_start(GTK_BOX(row), G->hidden, FALSE, FALSE, 0);
    G->reread = gtk_button_new_with_mnemonic("_Read the logs again");
    aname(G->reread, "Read the logs again");
    gtk_widget_set_tooltip_text(G->reread, "Read the kernel log and the journal again (read only)");
    gtk_box_pack_end(GTK_BOX(row), G->reread, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), row, FALSE, FALSE, 0);
    G->status = lbl("", 1);
    gtk_style_context_add_class(gtk_widget_get_style_context(G->status), "dim-label");
    gtk_label_set_selectable(GTK_LABEL(G->status), TRUE);
    gtk_box_pack_start(GTK_BOX(v), G->status, FALSE, FALSE, 0);

    /* the list (left) and the explanation (right) */
    paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    G->store = gtk_list_store_new(COL_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    G->list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(G->store));
    g_object_unref(G->store);
    aname(G->list, "Warnings and errors");
    for (i = 0; i < 6; i++) {
        GtkTreeViewColumn *c;
        cr = gtk_cell_renderer_text_new();
        c = gtk_tree_view_column_new_with_attributes(heads[i], cr, "text", i, NULL);
        if (i == COL_LEVEL) { gtk_tree_view_column_add_attribute(c, cr, "foreground", COL_COLOR); g_object_set(cr, "weight", PANGO_WEIGHT_BOLD, NULL); }
        if (i == COL_COUNT) g_object_set(cr, "xalign", 1.0, NULL);
        if (i == COL_LINE) g_object_set(cr, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        if (i == COL_LINE) { gtk_tree_view_column_set_expand(c, TRUE); gtk_tree_view_column_set_min_width(c, 300); }
        gtk_tree_view_append_column(GTK_TREE_VIEW(G->list), c);
    }
    gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(G->list), COL_LINE);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(G->list)), "changed", G_CALLBACK(on_sel), G);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), G->list);
    gtk_widget_set_size_request(sw, 560, 300);
    gtk_paned_pack1(GTK_PANED(paned), frame("What the PC says", sw), TRUE, FALSE);

    right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    G->expl = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(G->expl), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(G->expl), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(G->expl), 6);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(G->expl), 6);
    aname(G->expl, "Explanation");
    tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(G->expl));
    gtk_text_buffer_create_tag(tb, "head", "weight", PANGO_WEIGHT_BOLD, "pixels-above-lines", 4, NULL);
    gtk_text_buffer_create_tag(tb, "bold", "weight", PANGO_WEIGHT_BOLD, NULL);
    gtk_text_buffer_create_tag(tb, "mono", "family", "monospace", NULL);
    gtk_text_buffer_create_tag(tb, "note", "style", PANGO_STYLE_ITALIC, "foreground", "#77767b", NULL);
    gtk_text_buffer_create_tag(tb, "source", "foreground", "#77767b", NULL);
    for (i = 0; i < EX_NLEVEL; i++) gtk_text_buffer_create_tag(tb, ex_level_key(i), "foreground", level_color(i), NULL);
    gtk_text_buffer_create_tag(tb, "unknown", "foreground", level_color(-1), NULL);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sw), G->expl);
    gtk_widget_set_size_request(sw, 420, 300);
    gtk_box_pack_start(GTK_BOX(right), sw, TRUE, TRUE, 0);
    bb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    G->devbtn = gtk_button_new_with_mnemonic("Open _device page");
    aname(G->devbtn, "Open the device's page");
    g_signal_connect(G->devbtn, "clicked", G_CALLBACK(on_device), G);
    gtk_box_pack_start(GTK_BOX(bb), G->devbtn, FALSE, FALSE, 0);
    G->copybtn = gtk_button_new_with_mnemonic("Copy for a _bug report");
    aname(G->copybtn, "Copy for a bug report, identifiers removed");
    gtk_widget_set_tooltip_text(G->copybtn, "Copy the line and its explanation for a forum post or bug report. Identifiers are always removed: host name, "
                                            "serial numbers, MAC and IP addresses, your user name.");
    g_signal_connect(G->copybtn, "clicked", G_CALLBACK(on_copy), G);
    gtk_box_pack_start(GTK_BOX(bb), G->copybtn, FALSE, FALSE, 0);
    G->copied = lbl("Copied - identifiers removed", 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(G->copied), "dim-label");
    gtk_widget_set_no_show_all(G->copied, TRUE);
    gtk_box_pack_start(GTK_BOX(bb), G->copied, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), bb, FALSE, FALSE, 0);
    gtk_paned_pack2(GTK_PANED(paned), frame("What it means", right), TRUE, FALSE);
    gtk_box_pack_start(GTK_BOX(v), paned, TRUE, TRUE, 0);

    /* Explain a line */
    pv = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    l = gtk_label_new_with_mnemonic("Paste one or more log lines (from this PC or any other, up to 200), then Explain. They are added at the top of the "
                                    "list as \"pasted\". Explain a l_ine:");
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_box_pack_start(GTK_BOX(pv), l, FALSE, FALSE, 0);
    pb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    G->paste = gtk_text_view_new();
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(G->paste), TRUE);
    gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(G->paste), FALSE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), G->paste);
    aname(G->paste, "Lines to explain");
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_widget_set_size_request(sw, -1, 56);
    gtk_container_add(GTK_CONTAINER(sw), G->paste);
    gtk_box_pack_start(GTK_BOX(pb), sw, TRUE, TRUE, 0);
    {
        GtkWidget *bv = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        G->explain = gtk_button_new_with_mnemonic("E_xplain");
        aname(G->explain, "Explain the pasted lines");
        g_signal_connect(G->explain, "clicked", G_CALLBACK(on_explain), G);
        G->clear = gtk_button_new_with_mnemonic("Cl_ear pasted lines");
        aname(G->clear, "Clear the pasted lines");
        gtk_widget_set_sensitive(G->clear, FALSE);
        g_signal_connect(G->clear, "clicked", G_CALLBACK(on_clear), G);
        gtk_box_pack_start(GTK_BOX(bv), G->explain, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(bv), G->clear, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(pb), bv, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(pv), pb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), frame("Explain a line", pv), FALSE, FALSE, 0);
    /* MNEMONIC-END */

    g_signal_connect(G->period, "changed", G_CALLBACK(on_filter), G);
    g_signal_connect(G->which, "changed", G_CALLBACK(on_filter), G);
    g_signal_connect(G->harmless, "toggled", G_CALLBACK(on_filter), G);
    g_signal_connect(G->reread, "clicked", G_CALLBACK(on_filter), G);
    g_signal_connect(v, "destroy", G_CALLBACK(on_destroy), G);
    show_expl(G, -1);
    gtk_label_set_text(GTK_LABEL(G->status), "The logs are read when this page is shown.");
    g_signal_connect(v, "map", G_CALLBACK(on_first_map), G);
    return v;
}
