/* bootcheck_gui.c - srs-gui's Boot Check page and its Overview row (SRS 4.3). See bootcheck_gui.h.
 *
 * The page (Operating system > Boot Check, --gui-open=bootcheck, the notification's "Open Boot Check"): the state of this
 * start-up's reading, how the last start-up ended (its last warnings in an expander), the changes since the good settings
 * as a table (Setting | Good settings | This start-up | Keep), "These are my good settings" ("Mark as my good settings?"
 * while there are none), "Show older boots..." (any stored start-up against the one before it), "Read again", the two
 * notification options (boot-check.conf, saved only when clicked), the changes since the previous start-up and every item
 * of this start-up. The words are the command line's (bootcheck_render.c), the reading and the storing too
 * (bootcheck_state.c: bc_read_now, bc_view, bc_accept_say, bc_keep_say, bc_parts_notes).
 *
 * Opening the page stores nothing, makes no folder and tells nothing (no bc_due, no bc_mark_notified: viewing is not
 * telling). Only the buttons store: "These are my good settings" and Keep store this start-up's parts first, as
 * `sysreport-search boot-check --accept` / `--keep` do (the user part only when no login step is at work), then mark.
 * Every reading runs in a worker thread, one at a time (the buttons are greyed while one runs; bc_read_now's own lock
 * keeps the report item from reading at the same moment); GTK is touched on the main thread only. Identifiers are hidden
 * as in the command's output (srs_redact_text); boot IDs are never shown.
 *
 * Tests (SRS_TESTING=1 only): SRS_TEST_BOOTCHECK_DUMP=FILE writes the page's rows and labels as text once its reading (and
 * the click below) is done, then srs-gui ends (with a last line for Options > Check each boot and tell me what changed);
 * SRS_TEST_BOOTCHECK_CLICK=accept | keep:KEY | older | clean | software | opt:on | opt:off | tray:on | tray:off | hint:on |
 * hint:close presses that button, checkbox or Options entry first (opt: Check each boot and tell me what changed; tray:
 * Start with the desktop; hint: the line "Check at login is off."); SRS_TEST_BOOTCHECK_BOOTROOT=0|1 stands in for "Refresh root data at boot" (here and for the Options
 * switch's default in gui_gtk.c);
 * SRS_TEST_BOOTCHECK_ROOT_LATE=1 makes the page's reading miss srs-root's data (as if it came later; the buttons find it).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include <gtk/gtk.h>
#include "gpu_tune.h"   /* gtune_badge_pci: the card-name list loaded first (bootcheck_page_new) */
#include "bootcheck_gui.h"
#include "explain.h"
#include "sec.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int (*bootcheck_bootroot_on)(void);
int (*bootcheck_login_hint)(int what);
void (*bootcheck_option_test)(int which, int click, char *out, size_t n);

#define BCG_BOOTROOT_OFF "Refresh root data at boot is off: BIOS, memory timings and the last start-up's ending need it"
#define BCG_AGAIN "Press \"These are my good settings\" again"
/* the one-time line for an install from before 4.3 (the login check is on by default on new installs only) */
#define BCG_HINT "Check at login is off."
#define BCG_HINT_FAILED "The login entry could not be written (~/.config/autostart/srs-boot-check.desktop), so the check at login stays off."

/* the page's labels; it sits under the tab's own button row (Re_fresh, _Copy, _Guide, Open in _window), so its letters
   are checked with that row's */
/* MNEMONIC-MENU: bootcheck-page */
static const char *const LBL_ACCEPT[2] = { "_Mark as my good settings?", "_These are my good settings" };
static const char *const LBL_OLDER = "Show _older boots...";
static const char *const LBL_AGAIN = "_Read again";
static const char *const LBL_CHECK[2] = { "Also tell me after a normal _shutdown", "Also tell me about _kernel and boot-option changes" };
static const char *const LBL_HINT_ON = "Tur_n it on";
/* MNEMONIC-END */

static int testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }

enum { J_READ, J_ACCEPT, J_KEEP, J_OLDER };

typedef struct {
    int refs, alive, busy;
    GtkWidget *root, *status, *hint, *busy_lbl, *st[3], *ending, *end_src, *tail_exp, *tail_lbl, *changes, *prev_box, *items_exp,
              *items_box, *accept, *older, *again, *ck[2], *msg;
    gulong ck_h[2];
    bc_snap *read;    /* this start-up as read (the readers' parts bits): what the buttons store */
    bc_snap *view, *good, *prev;
    int have_read, have_good, have_prev, bootroot;   /* bootroot -1 = not known */
    bc_opts op;
    char message[4096];
    GString *dump;    /* tests: the page as text, built with the widgets */
    const char *click;
    int clicked;
} page;

typedef struct {
    page *p;
    int kind;
    char key[BC_KEY];
    bc_snap *read, *view, *good, *prev, *hist;
    int have_read, have_good, have_prev, bootroot, nh;
    bc_opts op;
    char msg[4096];
} job;

static void page_unref(page *p)
{
    if (--p->refs > 0) return;
    free(p->read); free(p->view); free(p->good); free(p->prev);
    if (p->dump) g_string_free(p->dump, TRUE);
    g_free(p);
}

/* shown text: identifiers hidden as in the command's output (always on here: the page is not a report the user saves).
   srs_redact_text masks nothing while srs_redact is off (it is off in srs-gui except around a save or a copy), so the flag
   is set around the call and put back, as explain_gui.c and cpu_tuning_gui.c do; main thread only, like those */
static void red(char *s, size_t n)
{
    int was = srs_redact;
    srs_redact = 1;
    bc_redact(s, n);
    srs_redact = was;
}

/* the same for the previous start-up's journal text (the ending's sentence, a line of the last warnings): IP addresses
   and the user's name are hidden too, as on the Problems page (bc_redact_journal) */
static void red_journal(char *s, size_t n)
{
    int was = srs_redact;
    srs_redact = 1;
    bc_redact_journal(s, n);
    srs_redact = was;
}

static void dumpf(page *p, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void dumpf(page *p, const char *fmt, ...)
{
    va_list ap;
    if (!p->dump) return;
    va_start(ap, fmt);
    g_string_append_vprintf(p->dump, fmt, ap);
    va_end(ap);
    g_string_append_c(p->dump, '\n');
}

static void when(long long t, char *b, size_t n)
{
    time_t tt = (time_t)t;
    struct tm tm;
    if (t <= 0 || !localtime_r(&tt, &tm) || !strftime(b, n, "%Y-%m-%d %H:%M", &tm)) snprintf(b, n, "time not known");
}

/* ---- the worker ------------------------------------------------------------------------------------------------------ */
static gboolean job_done(gpointer d);

static gpointer job_run(gpointer d)
{
    job *j = d;
    char id[33], rc[1100], why[300];
    j->msg[0] = 0;
    if (j->kind == J_OLDER) {
        if ((j->hist = calloc(BC_HISTORY_MAX, sizeof *j->hist))) j->nh = bc_history(j->hist, BC_HISTORY_MAX);
        g_idle_add(job_done, j);
        return NULL;
    }
    if (j->kind == J_READ) {
        const char *br = testing() ? getenv("SRS_TEST_BOOTCHECK_BOOTROOT") : NULL;
        if (bc_boot_id(id)) snprintf(j->msg, sizeof j->msg, "This start-up's ID could not be read, so Boot Check cannot tell which start-up this is.");
        else {
            const char *late = testing() ? getenv("SRS_TEST_BOOTCHECK_ROOT_LATE") : NULL;
            bc_root_cache(rc, sizeof rc);
            if (late && atoi(late)) rc[0] = 0;   /* tests: srs-root's data comes after this reading */
            bc_read_now(j->read, id, rc[0] ? rc : "/nonexistent", 1, 1);   /* (the journal as the user when srs-root's data is not there) */
            j->have_read = 1;
            memcpy(j->view, j->read, sizeof *j->view);
            bc_view(j->view);   /* stored + read now; nothing stored, no folder made */
        }
        j->bootroot = br ? atoi(br) != 0 : bootcheck_bootroot_on ? bootcheck_bootroot_on() : -1;
    } else {   /* These are my good settings / Keep: this start-up's parts are stored first, as the command line does */
        int user = !bc_login_running();
        /* srs-root's data can come after the page was read (srs-root run by hand, or its boot unit late): read its part
           now, or the press would store the start-up without it and the note to press again would come back every time.
           Its values are fixed at boot, so nothing the user saw changes; the page keeps the new reading (job_done) */
        bc_root_cache(rc, sizeof rc);
        if (bc_read_root(j->read, rc[0] ? rc : "/nonexistent") > 0) j->have_read = 1;
        memcpy(j->view, j->read, sizeof *j->view);
        if (bc_update(j->view, BC_PART_ROOT | BC_PART_END | (user ? BC_PART_USER : 0), why, sizeof why) < 0) {
            snprintf(j->msg, sizeof j->msg, "Boot Check could not store this start-up: %s.", why);
            memcpy(j->view, j->read, sizeof *j->view);
            bc_view(j->view);
        } else if (j->kind == J_ACCEPT) {
            int r = bc_accept_say(j->view, j->msg, sizeof j->msg);
            if (r) {   /* the command line's sentence, as a sentence */
                size_t l = strlen(j->msg);
                j->msg[0] = (char)g_ascii_toupper(j->msg[0]);
                if (l && l + 1 < sizeof j->msg && j->msg[l - 1] != '.') { j->msg[l] = '.'; j->msg[l + 1] = 0; }
            } else {
                size_t l = strlen(j->msg);
                if (l + 1 < sizeof j->msg) { j->msg[l++] = '\n'; j->msg[l] = 0; }
                bc_parts_notes(j->view, user, 1, BCG_AGAIN, j->msg + l, sizeof j->msg - l);
            }
        } else {
            const char *keys[1] = { j->key };
            if (bc_good(j->good)) snprintf(j->msg, sizeof j->msg, "There are no good settings yet to keep a change in: mark them first.");
            else {
                int r = bc_keep_say(j->view, j->good, keys, 1, j->msg, sizeof j->msg);
                if (r == -1) g_strlcat(j->msg, "The good settings could not be saved.", sizeof j->msg);
                else if (r) snprintf(j->msg, sizeof j->msg, "Out of memory.");
            }
        }
    }
    j->have_good = bc_good(j->good) == 0;
    j->have_prev = bc_prev(j->view, j->prev) == 0;
    bc_opts_load(&j->op);
    g_idle_add(job_done, j);
    return NULL;
}

static void set_busy(page *p, int busy)
{
    p->busy = busy;
    gtk_widget_set_visible(p->busy_lbl, busy);
    gtk_widget_set_sensitive(p->accept, !busy && p->have_read);
    gtk_widget_set_sensitive(p->older, !busy);
    gtk_widget_set_sensitive(p->again, !busy);
    gtk_widget_set_sensitive(p->changes, !busy);
    for (int i = 0; i < 2; i++) gtk_widget_set_sensitive(p->ck[i], !busy);
}

/* one job at a time: a press while one runs is refused (the buttons are greyed then anyway) */
static int job_start(page *p, int kind, const char *key)
{
    job *j;
    GThread *th;
    if (p->busy) return -1;
    if ((kind == J_ACCEPT || kind == J_KEEP) && !p->have_read) return -1;
    j = g_new0(job, 1);
    j->p = p;
    j->kind = kind;
    if (key) g_strlcpy(j->key, key, sizeof j->key);
    if (kind != J_OLDER) {
        j->read = calloc(1, sizeof *j->read); j->view = calloc(1, sizeof *j->view);
        j->good = calloc(1, sizeof *j->good); j->prev = calloc(1, sizeof *j->prev);
        if (!j->read || !j->view || !j->good || !j->prev) {
            free(j->read); free(j->view); free(j->good); free(j->prev); g_free(j);
            g_strlcpy(p->message, "Out of memory.", sizeof p->message);
            gtk_label_set_text(GTK_LABEL(p->msg), p->message);
            return -1;
        }
        if (kind != J_READ) memcpy(j->read, p->read, sizeof *j->read);   /* what the page shows is what is stored */
    }
    p->refs++;
    set_busy(p, 1);
    gtk_label_set_text(GTK_LABEL(p->busy_lbl), kind == J_READ ? "Reading this start-up (this can take up to a minute)..." : kind == J_OLDER
                       ? "Reading the stored start-ups..." : "Storing this start-up...");
    if (!(th = g_thread_try_new("srs-bootcheck", job_run, j, NULL))) {
        g_strlcpy(j->msg, "No worker thread could be started to read Boot Check.", sizeof j->msg);
        if (kind == J_READ) memset(j->view, 0, sizeof *j->view);
        g_idle_add(job_done, j);
        return 0;
    }
    g_thread_unref(th);
    return 0;
}

/* ---- the page's parts -------------------------------------------------------------------------------------------------- */
static GtkWidget *lbl(const char *text, const char *cls)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    if (cls) {
        char **v = g_strsplit(cls, " ", -1);
        for (char **q = v; *q; q++) gtk_style_context_add_class(gtk_widget_get_style_context(l), *q);
        g_strfreev(v);
    }
    return l;
}

static void clear_box(GtkWidget *box)
{
    GList *ch = gtk_container_get_children(GTK_CONTAINER(box));
    for (GList *l = ch; l; l = l->next) gtk_widget_destroy(l->data);
    g_list_free(ch);
}

static GtkWidget *grid_new(void)
{
    GtkWidget *g = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(g), 18);
    gtk_grid_set_row_spacing(GTK_GRID(g), 3);
    return g;
}

static void grid_head(GtkWidget *g, const char *const *h, int n)
{
    for (int i = 0; i < n; i++) gtk_grid_attach(GTK_GRID(g), lbl(h[i], "dim-label"), i, 0, 1, 1);
}

static void on_keep(GtkButton *b, gpointer d)
{
    page *p = d;
    const char *key = g_object_get_data(G_OBJECT(b), "key");
    if (key) job_start(p, J_KEEP, key);
}

/* changes as rows (diff_rows' order: settings and measured, identity, software). keep: a Keep button per row. tag: the
   dump's line name ("row", "prev-row", "older-row") */
static int diff_grid(page *p, GtkWidget *box, const bc_diffs *d, const char *was_head, int keep, const char *tag)
{
    const char *head[4] = { "Setting", was_head, "This start-up", keep ? "Keep" : NULL };
    GtkWidget *g = grid_new();
    int r = 1;
    grid_head(g, head, keep ? 4 : 3);
    for (int grp = 0; grp < 3; grp++)
        for (int i = 0; i < d->n; i++) {
            const bc_diff *x = &d->d[i];
            char lab[96], was[BC_VAL + 64], now[BC_VAL + 64], note[64];
            if (bc_diff_group(x) != grp) continue;
            bc_diff_words(d, x, lab, sizeof lab, was, sizeof was, now, sizeof now, note, sizeof note);
            red(was, sizeof was);
            red(now, sizeof now);
            if (note[0]) {
                g_strlcat(now, " (", sizeof now);
                g_strlcat(now, note, sizeof now);
                g_strlcat(now, ")", sizeof now);
            }
            gtk_grid_attach(GTK_GRID(g), lbl(lab, NULL), 0, r, 1, 1);
            gtk_grid_attach(GTK_GRID(g), lbl(was, "dim-label"), 1, r, 1, 1);
            gtk_grid_attach(GTK_GRID(g), lbl(now, grp == 2 ? NULL : "srs-warn"), 2, r, 1, 1);
            if (keep) {
                char tip[300];
                GtkWidget *b = gtk_button_new_with_label("Keep");
                g_object_set_data_full(G_OBJECT(b), "key", g_strdup(x->key), g_free);
                snprintf(tip, sizeof tip, "Keep this change: %s becomes %s in your good settings (only this setting)", lab, now);
                gtk_widget_set_tooltip_text(b, tip);
                atk_object_set_name(gtk_widget_get_accessible(b), tip);
                g_signal_connect(b, "clicked", G_CALLBACK(on_keep), p);
                gtk_grid_attach(GTK_GRID(g), b, 3, r, 1, 1);
            }
            dumpf(p, "%s %s|%s|%s|%s%s", tag, x->key, lab, was, now, keep ? "|keep" : "");
            r++;
        }
    gtk_box_pack_start(GTK_BOX(box), g, FALSE, FALSE, 0);
    return r - 1;
}

static void note_line(page *p, GtkWidget *box, const char *text)
{
    gtk_box_pack_start(GTK_BOX(box), lbl(text, "dim-label"), FALSE, FALSE, 0);
    dumpf(p, "note %s", text);
}

static void show_changes(page *p)
{
    char b[400];
    bc_diffs *d = calloc(1, sizeof *d);
    clear_box(p->changes);
    clear_box(p->prev_box);
    if (!d) { gtk_box_pack_start(GTK_BOX(p->changes), lbl("Out of memory.", NULL), FALSE, FALSE, 0); return; }
    if (!p->have_good) {
        gtk_box_pack_start(GTK_BOX(p->changes), lbl(BCW_NO_GOOD, NULL), FALSE, FALSE, 0);
        dumpf(p, "none %s", BCW_NO_GOOD);
    } else {
        bc_compare(p->good, p->view, d);
        if (!d->n) {
            gtk_box_pack_start(GTK_BOX(p->changes), lbl(BCW_SAME_GOOD, "srs-ok"), FALSE, FALSE, 0);
            dumpf(p, "none %s", BCW_SAME_GOOD);
        } else {
            diff_grid(p, p->changes, d, "Good settings", 1, "row");
            if (d->n - bc_worth(d, NULL) && !p->op.notify_software) note_line(p, p->changes, BCW_SOFTWARE);
        }
        if (d->unreadable) { bc_not_compared_words(d->unreadable, b, sizeof b); note_line(p, p->changes, b); }
    }
    if (!p->have_prev) {
        gtk_box_pack_start(GTK_BOX(p->prev_box), lbl(BCW_NO_PREV, "dim-label"), FALSE, FALSE, 0);
        dumpf(p, "prev-none %s", BCW_NO_PREV);
    } else {
        bc_compare(p->prev, p->view, d);
        if (!d->n) { gtk_box_pack_start(GTK_BOX(p->prev_box), lbl(BCW_SAME_PREV, NULL), FALSE, FALSE, 0); dumpf(p, "prev-none %s", BCW_SAME_PREV); }
        else diff_grid(p, p->prev_box, d, "Previous start-up", 0, "prev-row");
    }
    free(d);
    gtk_widget_show_all(p->changes);
    gtk_widget_show_all(p->prev_box);
}

static void show_items(page *p)
{
    static const int order[] = { BC_SETTING, BC_MEASURED, BC_IDENTITY, BC_SOFTWARE };
    GtkWidget *g = grid_new();
    int r = 0;
    char t[80];
    clear_box(p->items_box);
    for (int k = 0; k < 4; k++) {
        int first = 1;
        for (int i = 0; i < p->view->n; i++) {
            const bc_item *it = &p->view->it[i];
            char lab[96], v[BC_VAL + 64];
            if (bc_item_kind(it) != order[k]) continue;
            if (first) { gtk_grid_attach(GTK_GRID(g), lbl(bc_kind_head(order[k]), "dim-label"), 0, r++, 2, 1); first = 0; }
            bc_item_label(it->key, lab, sizeof lab);
            bc_item_words(it, v, sizeof v);
            red(v, sizeof v);
            gtk_grid_attach(GTK_GRID(g), lbl(lab, NULL), 0, r, 1, 1);
            gtk_grid_attach(GTK_GRID(g), lbl(v, it->ok ? NULL : "dim-label"), 1, r, 1, 1);
            dumpf(p, "item %s|%s|%s", it->key, lab, v);
            r++;
        }
    }
    if (!p->view->n) gtk_grid_attach(GTK_GRID(g), lbl("Nothing was read.", "dim-label"), 0, 0, 2, 1);
    gtk_box_pack_start(GTK_BOX(p->items_box), g, FALSE, FALSE, 0);
    snprintf(t, sizeof t, "This start-up's settings (%d)", p->view->n);
    gtk_expander_set_label(GTK_EXPANDER(p->items_exp), t);
    gtk_widget_show_all(p->items_box);
}

static void set_label_class(GtkWidget *w, const char *cls)
{
    GtkStyleContext *sc = gtk_widget_get_style_context(w);
    gtk_style_context_remove_class(sc, "srs-ok");
    gtk_style_context_remove_class(sc, "srs-bad");
    gtk_style_context_remove_class(sc, "dim-label");
    if (cls) gtk_style_context_add_class(sc, cls);
}

static void plain(const char *mn, char *out, size_t n)   /* a mnemonic label without its underscore */
{
    size_t o = 0;
    for (const char *s = mn; *s && o + 1 < n; s++) if (*s != '_') out[o++] = *s;
    out[o] = 0;
}

static void show_all(page *p)
{
    static const char *const stn[3] = { "boot", "login", "good" };
    static const char *const stw[3] = { "Boot settings", "Login settings", "Good settings" };
    char b[1400], t[64];
    const be_result *e = &p->view->end;
    if (p->dump) g_string_truncate(p->dump, 0);
    /* the boot unit */
    gtk_widget_set_visible(p->status, p->bootroot == 0);
    if (p->bootroot == 0) dumpf(p, "status %s", BCG_BOOTROOT_OFF);
    {   /* the one-time line about the login check (asked each time: the Options switch may have answered it) */
        int hint = bootcheck_login_hint && bootcheck_login_hint(0);
        gtk_widget_set_visible(p->hint, hint);
        if (hint) { plain(LBL_HINT_ON, b, sizeof b); dumpf(p, "login-hint %s|%s", BCG_HINT, b); }
    }
    /* what is stored */
    for (int i = 0; i < 3; i++) {
        int stored = bc_state_words(p->view, p->have_good ? p->good : NULL, i, b, sizeof b);
        char *s = g_strdup_printf("%s: %s", stw[i], b);
        gtk_label_set_text(GTK_LABEL(p->st[i]), s);
        set_label_class(p->st[i], stored ? NULL : "dim-label");
        g_free(s);
        dumpf(p, "parts-%s %s", stn[i], b);
    }
    /* how the last start-up ended */
    be_sentence(e, b, sizeof b);
    red_journal(b, sizeof b);
    gtk_label_set_text(GTK_LABEL(p->ending), b);
    set_label_class(p->ending, e->cls == BE_NOT_KNOWN ? "dim-label" : e->cls == BE_CLEAN ? "srs-ok" : "srs-bad");
    dumpf(p, "ending %s", b);
    gtk_label_set_text(GTK_LABEL(p->end_src), bc_end_source(e) ? bc_end_source(e) : "");
    gtk_widget_set_visible(p->end_src, bc_end_source(e) != NULL);
    if (bc_end_source(e)) dumpf(p, "ending-from %s", bc_end_source(e));
    {
        GString *tl = g_string_new(NULL);
        int n = 0;
        for (int i = 0; i < e->ntail && i < BE_TAIL; i++) {
            char l[300];
            if (!e->tail[i][0]) continue;
            g_strlcpy(l, e->tail[i], sizeof l);
            red_journal(l, sizeof l);
            g_string_append_printf(tl, "%s%s", n ? "\n" : "", l);
            dumpf(p, "tail-line %s", l);
            n++;
        }
        gtk_label_set_text(GTK_LABEL(p->tail_lbl), tl->str);
        snprintf(t, sizeof t, "The last warnings it logged (%d)", n);
        gtk_expander_set_label(GTK_EXPANDER(p->tail_exp), t);
        gtk_widget_set_visible(p->tail_exp, n > 0);
        dumpf(p, "tail %d", n);
        g_string_free(tl, TRUE);
    }
    /* the buttons and the options (set without saving) */
    {
        const char *al = LBL_ACCEPT[p->have_good ? 1 : 0];
        gtk_button_set_label(GTK_BUTTON(p->accept), al);
        plain(al, b, sizeof b);
        dumpf(p, "button-accept %s", b);
        plain(gtk_button_get_label(GTK_BUTTON(p->older)), b, sizeof b);
        dumpf(p, "button-older %s", b);
        for (int i = 0; i < 2; i++) {
            int on = i ? p->op.notify_software : p->op.notify_clean;
            g_signal_handler_block(p->ck[i], p->ck_h[i]);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p->ck[i]), on);
            g_signal_handler_unblock(p->ck[i], p->ck_h[i]);
            dumpf(p, "check-%s %d", i ? "software" : "clean", on);
        }
    }
    show_changes(p);
    show_items(p);
    gtk_label_set_text(GTK_LABEL(p->msg), p->message);
    gtk_widget_set_visible(p->msg, p->message[0] != 0);
    if (p->message[0]) {
        char **v = g_strsplit(p->message, "\n", -1);
        for (char **q = v; *q; q++) if (**q) dumpf(p, "message %s", *q);
        g_strfreev(v);
    }
    {
        int lv = bootcheck_overview_row(b, sizeof b);
        dumpf(p, "overview %d %s", lv, lv == -2 ? "hidden" : b);
    }
}

/* ---- Show older boots ------------------------------------------------------------------------------------------------ */
typedef struct { page *p; bc_snap *hist; int nh; GtkWidget *rows; } olderui;

static void older_show(olderui *o, int i)
{
    char b[1200];
    bc_diffs *d = calloc(1, sizeof *d);
    clear_box(o->rows);
    if (!d) return;
    if (o->hist[i].parts & BC_PART_END) {
        be_sentence(&o->hist[i].end, b, sizeof b);
        red_journal(b, sizeof b);
        gtk_box_pack_start(GTK_BOX(o->rows), lbl(b, NULL), FALSE, FALSE, 0);
        dumpf(o->p, "older-ending %s", b);
    }
    if (i + 1 >= o->nh) {
        gtk_box_pack_start(GTK_BOX(o->rows), lbl("No earlier start-up is stored to compare it with.", "dim-label"), FALSE, FALSE, 0);
        dumpf(o->p, "older-none oldest");
    } else {
        bc_compare(&o->hist[i + 1], &o->hist[i], d);
        if (!d->n) { gtk_box_pack_start(GTK_BOX(o->rows), lbl(BCW_SAME_PREV, NULL), FALSE, FALSE, 0); dumpf(o->p, "older-none %s", BCW_SAME_PREV); }
        else diff_grid(o->p, o->rows, d, "The start-up before", 0, "older-row");
        if (d->unreadable) { bc_not_compared_words(d->unreadable, b, sizeof b); gtk_box_pack_start(GTK_BOX(o->rows), lbl(b, "dim-label"), FALSE, FALSE, 0); }
    }
    free(d);
    gtk_widget_show_all(o->rows);
}

static void on_older_pick(GtkComboBox *c, gpointer d)
{
    int i = gtk_combo_box_get_active(c);
    if (i >= 0) older_show(d, i);
}

static void older_free(gpointer d)
{
    olderui *o = d;
    free(o->hist);
    page_unref(o->p);
    g_free(o);
}

static void older_label(const bc_snap *s, char *b, size_t n)
{
    char t[40];
    when(s->t_root > s->t_user ? s->t_root : s->t_user, t, sizeof t);
    snprintf(b, n, "Start-up %d - %s", s->seq, t);   /* by its number, never its boot ID */
}

static void older_open(page *p, bc_snap *hist, int nh)
{
    GtkWidget *top = gtk_widget_get_toplevel(p->root), *dlg, *ca, *combo, *sw;
    olderui *o = g_new0(olderui, 1);
    char b[120];
    o->p = p; p->refs++;
    o->hist = hist; o->nh = nh;
    for (int i = 0; i < nh; i++) { older_label(&hist[i], b, sizeof b); dumpf(p, "older-boot %d|%s", hist[i].seq, b); }
    if (p->dump) {   /* tests: the newest one against the one before it, then the page */
        o->rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        g_object_ref_sink(o->rows);
        if (nh) older_show(o, 0);
        g_object_unref(o->rows);
        older_free(o);
        return;
    }
    dlg = gtk_dialog_new_with_buttons("Boot Check - older start-ups", GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL,
                                      GTK_DIALOG_DESTROY_WITH_PARENT, "_Close", GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 760, 480);
    ca = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(ca), 10);
    gtk_box_set_spacing(GTK_BOX(ca), 8);
    if (!nh) gtk_box_pack_start(GTK_BOX(ca), lbl("No start-up is stored yet. The login step stores one at each start-up.", NULL), FALSE, FALSE, 0);
    else {
        gtk_box_pack_start(GTK_BOX(ca), lbl("Each stored start-up (newest first), compared with the one before it:", NULL), FALSE, FALSE, 0);
        combo = gtk_combo_box_text_new();
        for (int i = 0; i < nh; i++) { older_label(&hist[i], b, sizeof b); gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), b); }
        atk_object_set_name(gtk_widget_get_accessible(combo), "Start-up");
        gtk_box_pack_start(GTK_BOX(ca), combo, FALSE, FALSE, 0);
        sw = gtk_scrolled_window_new(NULL, NULL);
        gtk_widget_set_vexpand(sw, TRUE);
        o->rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
        gtk_container_add(GTK_CONTAINER(sw), o->rows);
        gtk_box_pack_start(GTK_BOX(ca), sw, TRUE, TRUE, 0);
        g_signal_connect(combo, "changed", G_CALLBACK(on_older_pick), o);
        gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
    }
    g_object_set_data_full(G_OBJECT(dlg), "older", o, older_free);
    g_signal_connect(dlg, "response", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_widget_show_all(dlg);
}

/* ---- the end of a job -------------------------------------------------------------------------------------------------- */
static void dump_write(page *p)
{
    const char *fn = getenv("SRS_TEST_BOOTCHECK_DUMP");
    FILE *f;
    if (!fn || !(f = fopen(fn, "w"))) exit(3);
    if (bootcheck_option_test) {   /* the two Options switches as they are now (a menu built afresh) */
        char o[1024];
        bootcheck_option_test(0, -1, o, sizeof o);
        g_string_append_printf(p->dump, "%s\n", o);
        bootcheck_option_test(1, -1, o, sizeof o);
        g_string_append_printf(p->dump, "%s\n", o);
    }
    fputs(p->dump->str, f);
    fclose(f);
    exit(0);
}

static void test_click(page *p);

static gboolean job_done(gpointer d)
{
    job *j = d;
    page *p = j->p;
    if (p->alive) {
        if (j->kind == J_OLDER) {
            set_busy(p, 0);
            if (p->dump) g_string_truncate(p->dump, 0);
            older_open(p, j->hist, j->nh);   /* (it frees hist) */
            j->hist = NULL;
            if (p->dump) {   /* tests: the page as it is, then the list and its rows */
                GString *older = g_string_new(p->dump->str);
                show_all(p);
                g_string_append(p->dump, older->str);
                g_string_free(older, TRUE);
                dump_write(p);
            }
        } else {
            bc_snap *t;
            if (j->have_read) { t = p->read; p->read = j->read; j->read = t; p->have_read = 1; }
            t = p->view; p->view = j->view; j->view = t;
            t = p->good; p->good = j->good; j->good = t;
            t = p->prev; p->prev = j->prev; j->prev = t;
            p->have_good = j->have_good;
            p->have_prev = j->have_prev;
            p->op = j->op;
            if (j->kind == J_READ) p->bootroot = j->bootroot;
            g_strlcpy(p->message, j->msg, sizeof p->message);
            set_busy(p, 0);
            show_all(p);
            if (p->dump) {
                if (p->click && !p->clicked) test_click(p);
                else dump_write(p);
            }
        }
    }
    free(j->read); free(j->view); free(j->good); free(j->prev); free(j->hist);
    page_unref(p);
    g_free(j);
    return G_SOURCE_REMOVE;
}

/* ---- the buttons ----------------------------------------------------------------------------------------------------- */
static void on_accept(GtkButton *b, gpointer d) { (void)b; job_start(d, J_ACCEPT, NULL); }
static void on_older(GtkButton *b, gpointer d) { (void)b; job_start(d, J_OLDER, NULL); }
static void on_again(GtkButton *b, gpointer d) { page *p = d; (void)b; p->message[0] = 0; job_start(p, J_READ, NULL); }

static void on_check(GtkToggleButton *t, gpointer d)
{
    page *p = d;
    int on = gtk_toggle_button_get_active(t);
    if (GTK_WIDGET(t) == p->ck[0]) p->op.notify_clean = on;
    else p->op.notify_software = on;
    g_strlcpy(p->message, bc_opts_save(&p->op) ? "The option could not be saved." : "", sizeof p->message);
    show_all(p);   /* (the software note follows the option) */
}

/* the line "Check at login is off.": its button writes the login entry as the Options switch does; its close button only
   puts the line away. Either way it is never shown again (gui_gtk.c keeps that in SRSDEF.ini) */
static void on_hint_on(GtkButton *b, gpointer d)
{
    page *p = d;
    (void)b;
    g_strlcpy(p->message, bootcheck_login_hint && bootcheck_login_hint(1) ? "" : BCG_HINT_FAILED, sizeof p->message);
    show_all(p);
}

static void on_hint_close(GtkButton *b, gpointer d)
{
    page *p = d;
    (void)b;
    if (bootcheck_login_hint) bootcheck_login_hint(2);
    show_all(p);
}

static void test_click(page *p)
{
    p->clicked = 1;
    if (!strcmp(p->click, "accept")) on_accept(NULL, p);
    else if (!strncmp(p->click, "keep:", 5)) job_start(p, J_KEEP, p->click + 5);
    else if (!strcmp(p->click, "older")) on_older(NULL, p);
    else if (!strncmp(p->click, "opt:", 4) && bootcheck_option_test) bootcheck_option_test(0, !strcmp(p->click + 4, "on"), NULL, 0);
    else if (!strncmp(p->click, "tray:", 5) && bootcheck_option_test) bootcheck_option_test(1, !strcmp(p->click + 5, "on"), NULL, 0);
    else if (!strcmp(p->click, "hint:on")) { if (gtk_widget_get_visible(p->hint)) on_hint_on(NULL, p); }
    else if (!strcmp(p->click, "hint:close")) { if (gtk_widget_get_visible(p->hint)) on_hint_close(NULL, p); }
    else if (!strcmp(p->click, "clean") || !strcmp(p->click, "software")) {
        GtkToggleButton *t = GTK_TOGGLE_BUTTON(p->ck[p->click[0] == 's']);
        gtk_toggle_button_set_active(t, !gtk_toggle_button_get_active(t));
    }
    if (!p->busy) dump_write(p);   /* (nothing started: the page as it is) */
}

static void on_destroy(GtkWidget *w, gpointer d)
{
    page *p = d;
    (void)w;
    p->alive = 0;
    page_unref(p);
}

static gboolean first_read(gpointer d)
{
    page *p = d;
    if (p->alive) job_start(p, J_READ, NULL);
    page_unref(p);
    return G_SOURCE_REMOVE;
}

static GtkWidget *heading(const char *text) { return lbl(text, "srs-h2"); }

GtkWidget *bootcheck_page_new(void)
{
    page *p = g_new0(page, 1);
    GtkWidget *sw, *v, *row;
    char err[300];
    char gb[64];
    ex_builtin(err, sizeof err);   /* explain's list, loaded here on the main thread before the worker's journal reading */
    /* the worker's desktop reading (bc_collect_user -> gtune_read) uses gpu_tune.c's card-name list, which is loaded once
       (under pthread_once, so the worker and the GPU tabs cannot load it at the same time): loading it here first only
       keeps that file read out of the worker's first reading. This reads the cards' own files and LACT's file only: no
       GPU service, no card woken (the PCI address is none) */
    gtune_badge_pci("0000:00:00.0", gb, sizeof gb);
    p->refs = 1;
    p->alive = 1;
    p->bootroot = -1;
    p->read = calloc(1, sizeof *p->read); p->view = calloc(1, sizeof *p->view);
    p->good = calloc(1, sizeof *p->good); p->prev = calloc(1, sizeof *p->prev);
    if (testing() && getenv("SRS_TEST_BOOTCHECK_DUMP")) {
        p->dump = g_string_new(NULL);
        p->click = getenv("SRS_TEST_BOOTCHECK_CLICK");
        if (p->click && !*p->click) p->click = NULL;
    }
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    p->root = sw;
    v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(v), 12);
    gtk_container_add(GTK_CONTAINER(sw), v);
    if (!p->read || !p->view || !p->good || !p->prev) {
        gtk_box_pack_start(GTK_BOX(v), lbl("Boot Check: out of memory.", NULL), FALSE, FALSE, 0);
        g_signal_connect(sw, "destroy", G_CALLBACK(on_destroy), p);
        gtk_widget_show_all(sw);
        return sw;
    }
    gtk_box_pack_start(GTK_BOX(v), lbl("What changed since your good settings (Curve Optimizer, PBO, FCLK, EXPO, memory speed and timings, BIOS, GPU "
                                       "tuning, ...) and how the last start-up ended. Read only: nothing here changes a setting.", "dim-label"), FALSE, FALSE, 0);
    p->status = lbl(BCG_BOOTROOT_OFF, "srs-warn");
    gtk_widget_set_tooltip_text(p->status, "Turn it on in the menu: Options > Refresh root data at boot (one password prompt). Without it, Boot Check "
                                           "reads these only when you use Run as root.");
    gtk_widget_set_no_show_all(p->status, TRUE);
    gtk_box_pack_start(GTK_BOX(v), p->status, FALSE, FALSE, 0);
    {   /* "Check at login is off." [Turn it on] [x]: shown once, to an install from before 4.3 (show_all asks gui_gtk.c) */
        GtkWidget *on = gtk_button_new_with_mnemonic(LBL_HINT_ON), *x = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_MENU);
        p->hint = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_pack_start(GTK_BOX(p->hint), lbl(BCG_HINT, "dim-label"), FALSE, FALSE, 0);
        gtk_widget_set_tooltip_text(on, "Options > Check each boot and tell me what changed: at each login, compare this start-up with your good "
                                        "settings and show one notification when something changed. You can turn it off again in Options.");
        g_signal_connect(on, "clicked", G_CALLBACK(on_hint_on), p);
        gtk_box_pack_start(GTK_BOX(p->hint), on, FALSE, FALSE, 0);
        gtk_button_set_relief(GTK_BUTTON(x), GTK_RELIEF_NONE);
        gtk_widget_set_tooltip_text(x, "Leave it off and do not show this line again (the switch stays in Options)");
        atk_object_set_name(gtk_widget_get_accessible(x), "Close: leave the check at login off");
        g_signal_connect(x, "clicked", G_CALLBACK(on_hint_close), p);
        gtk_box_pack_start(GTK_BOX(p->hint), x, FALSE, FALSE, 0);
        gtk_widget_show_all(p->hint);
        gtk_widget_hide(p->hint);
        gtk_widget_set_no_show_all(p->hint, TRUE);
        gtk_box_pack_start(GTK_BOX(v), p->hint, FALSE, FALSE, 0);
    }
    p->busy_lbl = lbl("", "dim-label");
    gtk_widget_set_no_show_all(p->busy_lbl, TRUE);
    gtk_box_pack_start(GTK_BOX(v), p->busy_lbl, FALSE, FALSE, 0);
    for (int i = 0; i < 3; i++) { p->st[i] = lbl("", "dim-label"); gtk_box_pack_start(GTK_BOX(v), p->st[i], FALSE, FALSE, 0); }

    gtk_box_pack_start(GTK_BOX(v), heading("How the last start-up ended"), FALSE, FALSE, 6);
    p->ending = lbl("Not read yet.", "dim-label");
    gtk_box_pack_start(GTK_BOX(v), p->ending, FALSE, FALSE, 0);
    p->end_src = lbl("", "dim-label srs-cap");
    gtk_widget_set_no_show_all(p->end_src, TRUE);
    gtk_box_pack_start(GTK_BOX(v), p->end_src, FALSE, FALSE, 0);
    p->tail_exp = gtk_expander_new("The last warnings it logged");
    p->tail_lbl = lbl("", "monospace");
    gtk_container_add(GTK_CONTAINER(p->tail_exp), p->tail_lbl);
    gtk_widget_set_no_show_all(p->tail_exp, TRUE);
    gtk_widget_show(p->tail_lbl);
    gtk_box_pack_start(GTK_BOX(v), p->tail_exp, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(v), heading("Changed since your good settings"), FALSE, FALSE, 6);
    p->changes = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_pack_start(GTK_BOX(v), p->changes, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    p->accept = gtk_button_new_with_mnemonic(LBL_ACCEPT[0]);
    gtk_widget_set_tooltip_text(p->accept, "Store this start-up's settings as your good settings: later start-ups are compared with them "
                                           "(sysreport-search boot-check --accept)");
    g_signal_connect(p->accept, "clicked", G_CALLBACK(on_accept), p);
    p->older = gtk_button_new_with_mnemonic(LBL_OLDER);
    gtk_widget_set_tooltip_text(p->older, "The stored start-ups (up to 30), each compared with the one before it");
    g_signal_connect(p->older, "clicked", G_CALLBACK(on_older), p);
    p->again = gtk_button_new_with_mnemonic(LBL_AGAIN);
    gtk_widget_set_tooltip_text(p->again, "Read this start-up again now (nothing is stored)");
    g_signal_connect(p->again, "clicked", G_CALLBACK(on_again), p);
    gtk_box_pack_start(GTK_BOX(row), p->accept, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), p->older, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), p->again, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), row, FALSE, FALSE, 4);
    p->msg = lbl("", NULL);
    gtk_widget_set_no_show_all(p->msg, TRUE);
    gtk_box_pack_start(GTK_BOX(v), p->msg, FALSE, FALSE, 0);
    p->ck[0] = gtk_check_button_new_with_mnemonic(LBL_CHECK[0]);
    gtk_widget_set_tooltip_text(p->ck[0], "The login notification also says how the last start-up ended when it ended normally");
    p->ck[1] = gtk_check_button_new_with_mnemonic(LBL_CHECK[1]);
    gtk_widget_set_tooltip_text(p->ck[1], "Software changes (kernel, command line, microcode, scheduler, firmware) also notify on their own");
    bc_opts_load(&p->op);   /* the saved options at once (set before the handlers: opening saves nothing) */
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p->ck[0]), p->op.notify_clean);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p->ck[1]), p->op.notify_software);
    for (int i = 0; i < 2; i++) {
        p->ck_h[i] = g_signal_connect(p->ck[i], "toggled", G_CALLBACK(on_check), p);
        gtk_box_pack_start(GTK_BOX(v), p->ck[i], FALSE, FALSE, 0);
    }

    gtk_box_pack_start(GTK_BOX(v), heading("Changed since the previous start-up"), FALSE, FALSE, 6);
    p->prev_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_pack_start(GTK_BOX(v), p->prev_box, FALSE, FALSE, 0);
    p->items_exp = gtk_expander_new("This start-up's settings");
    p->items_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_add(GTK_CONTAINER(p->items_exp), p->items_box);
    gtk_box_pack_start(GTK_BOX(v), p->items_exp, FALSE, FALSE, 6);

    g_signal_connect(sw, "destroy", G_CALLBACK(on_destroy), p);
    gtk_widget_show_all(sw);
    set_busy(p, 0);
    p->refs++;
    g_idle_add(first_read, p);   /* after the tab is built: the reading runs in the worker */
    return sw;
}

/* ---- the Overview row -------------------------------------------------------------------------------------------------- */
int bootcheck_overview_row(char *text, size_t n)
{
    char id[33];
    bc_snap *now, *good;
    bc_diffs *d;
    bc_opts op;
    int lv = -2;
    if (!text || !n) return -2;
    text[0] = 0;
    if (bc_boot_id(id)) return -2;
    now = calloc(1, sizeof *now); good = calloc(1, sizeof *good); d = calloc(1, sizeof *d);
    if (now && good && d && bc_snap_for_boot(id, now) == 0) {   /* stored only: never a reading, never a folder */
        const be_result *e = &now->end;
        int have_good = bc_good(good) == 0;
        bc_opts_load(&op);
        if (!have_good) { snprintf(text, n, "No good settings marked yet"); lv = -2; }   /* (hidden unless the ending is bad) */
        else {
            int c;
            bc_compare(good, now, d);
            c = bc_worth(d, &op);
            if (c) { snprintf(text, n, "%d setting%s changed since your good settings", c, c == 1 ? "" : "s"); lv = 1; }
            else { snprintf(text, n, "No changes"); lv = 0; }
        }
        if (now->parts & BC_PART_END) {
            size_t l = strlen(text);
            if (be_notifies(e, 0)) { snprintf(text + l, n - l, "; the last start-up did not end normally"); lv = 2; }
            else if (e->cls == BE_CLEAN && lv != -2) snprintf(text + l, n - l, "; the last start-up ended normally");
        }
    }
    free(now); free(good); free(d);
    return lv;
}
