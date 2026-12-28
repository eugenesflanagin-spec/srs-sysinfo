/* memtest_gui.c - the Memory Test tab (SRS 4.0); see memtest_gui.h. It only drives the controller (memtest.h): every number
 * and every sentence about a run comes from mtest_tick / mtest_record_get / mtest_verdict / mtest_render.
 *
 * Threads: all mtest_* calls come from the GTK main thread, except mtest_stop, which runs in a thread of its own (it waits
 * for the engine, usually 1 to 3 s, at most about 6.5 s). While that thread runs, the main thread calls only mtest_active();
 * the thread's end is handled in an idle callback on the main thread (or by memtest_tab_shutdown when the main loop has
 * already ended). Starting does only the quick checks on the main thread: the controller's own thread does the slow work.
 *
 * Records: a DAMAGED record is offered for discard (with its reason), a FOREIGN one (another PC or user) is never touched,
 * a LIVE one (another SRS window) only says so; a CRASH / ABORTED / UNSURE record gets the banner with Resume / Start over /
 * Dismiss. A damaged or foreign record is never resumed.
 *
 * Tests (SRS_TESTING=1 only): SRS_TEST_MEMTEST_AUTOSTART=1 starts a run once the tab is built (only with SRS_TEST_MEMTEST_MB
 * and a made-up SRS_TEST_SYSFS_ROOT; SRS_TEST_MEMTEST_PROFILE=FILE names the profile), SRS_TEST_MEMTEST_SCRIPT=FILE +
 * SRS_TEST_MEMTEST_LOG=FILE drive the tab and write what it shows (commands: dump, press NAME, select TEXT, opt NAME VALUE,
 * details open|close, import FILE, import-text, import-press use|cancel, import-save FILE, tip N, wait-running S, wait-idle S,
 * wait-hold S, pause MS, force-start, menu-copy, close-window, quit); SRS_TEST_CONFIRM_ANSWER=yes|no answers the question
 * before Start with warnings and before Resume (said on standard error).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "memtest_gui.h"
#include "memtest.h"
#include "cpu_topo.h"
#include "load_gate.h"
#include "run_record.h"
#include "sec.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAXSEL 64
#define MAXW 16                 /* the warning slots (the controller's most is 13) */
#define NRECENT 10
enum { SK_BUILTIN, SK_EXTREME, SK_USER, SK_RECENT, SK_FILE, SK_OPEN_TM5, SK_OPEN_SRS };
enum { CK_GREY, CK_BLUE, CK_GREEN, CK_RED, CK_HATCH };
static const char *const ck_name[5] = { "grey", "blue", "green", "red", "hatched" };
static const char *const col_green = "#26a269", *const col_red = "#c01c28", *const col_orange = "#d9730d";

typedef struct { int kind, idx; char path[512], label[200]; } sel_t;
typedef struct { int num, test, ck; long long errors; char tip[420]; } cell_t;

enum { EC_N, EC_CYCLE, EC_STEP, EC_TEST, EC_WORKER, EC_CPU, EC_OFFSET, EC_ADDR, EC_READ, EC_EXPECT, EC_XOR, EC_BITS, EC_KIND, EC_SEEN, EC_COUNT };
static const char *const ecol[EC_COUNT] = { "#", "Cycle", "Step", "Test", "Worker", "CPU", "Offset", "Address", "Read", "Expected", "XOR", "Bits", "Kind", "Seen before" };

static struct {
    GtkWidget *page, *combo, *b_info, *b_open, *b_start, *b_stop, *opts, *mem_spin, *cyc_check, *cyc_spin, *stopfirst, *leaveone;
    GtkWidget *warn, *banner, *ban_text, *b_resume, *b_over, *b_dismiss, *b_discard, *grey_note;
    GtkWidget *proc, *mem, *cells, *cells_sw, *seq, *now, *stat, *logv, *det, *errv, *cyc, *bits, *mce, *edac, *map;
    GtkWidget *b_skip, *b_copy, *b_save, *b_guide, *verdict, *reasons, *hints, *status;
    GtkListStore *estore;
    GtkTextBuffer *logbuf;
    guint timer;
    int ticks;
    int mine, building;
    GThread *sth;
    int have, from_record, shown_errs;
    mtest_status st;
    mtest_profile *pcur, *pd;     /* the profile of the selection / the one the shown run belongs to (heap; text is malloc'd inside) */
    int have_pcur, have_pd;
    char pcur_why[300];
    sel_t sel[MAXSEL]; int nsel, cur;
    char set_profile[512];        /* SRSDEF.ini Profile */
    char recent[NRECENT][512]; int nrecent;
    int dirty;                    /* [Memory Test] has something to save */
    char note[500];               /* "Not started - ...": shown instead of the status until the next run */
    char saved[1100];             /* the report file Save report wrote */
    char *copied;
    int nw; char warn_txt[MAXW][200]; char pre_why[300]; mtest_size_out sz; int sz_ok;
    int log_from, log_nerr;
    cell_t cell[MTEST_MAX_ROWS]; int ncell;
    int verdict_color;
    int stopping_seen;
    char reasons_txt[2400];
    int dlg_open;
    GtkWidget *imp;               /* the import sheet (non-modal) */
    mtest_profile *imp_p; char imp_path[512]; char *imp_text;
    int ncores, nthr;
} G;
static memtest_hooks H;

static int testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }
void memtest_tab_hooks(const memtest_hooks *h) { if (h) H = *h; }

/* ---- SRSDEF.ini [Memory Test] ---- */
void memtest_settings_load(GKeyFile *kf)
{
    char key[40], *v;
    int i;
    v = g_key_file_get_string(kf, "Memory Test", "Profile", NULL);
    if (v) { snprintf(G.set_profile, sizeof G.set_profile, "%s", v); g_free(v); G.dirty = 1; }
    G.nrecent = 0;
    for (i = 1; i <= NRECENT; i++) {
        snprintf(key, sizeof key, "Recent TM5 %d", i);
        if ((v = g_key_file_get_string(kf, "Memory Test", key, NULL))) {
            if (*v && G.nrecent < NRECENT) snprintf(G.recent[G.nrecent++], sizeof G.recent[0], "%s", v);
            g_free(v);
            G.dirty = 1;
        }
    }
    G.nrecent = mtp_recent_prune(G.recent, G.nrecent);
}
void memtest_settings_save(GKeyFile *kf)
{
    char key[40];
    int i;
    if (!G.dirty) return;
    if (G.set_profile[0]) g_key_file_set_string(kf, "Memory Test", "Profile", G.set_profile);
    for (i = 1; i <= NRECENT; i++) {
        snprintf(key, sizeof key, "Recent TM5 %d", i);
        if (i <= G.nrecent) g_key_file_set_string(kf, "Memory Test", key, G.recent[i - 1]);
        else g_key_file_remove_key(kf, "Memory Test", key, NULL);
    }
}
static void settings_changed(void) { G.dirty = 1; if (H.save_settings) H.save_settings(); }

/* ---- small helpers ---- */
static void fmt_dur(double s, char *b, size_t n)
{
    long t = (long)(s + 0.5);
    if (s < 0) t = 0;
    if (t >= 3600) snprintf(b, n, "%ld h %ld m %ld s", t / 3600, t / 60 % 60, t % 60);
    else if (t >= 60) snprintf(b, n, "%ld m %ld s", t / 60, t % 60);
    else snprintf(b, n, "%ld s", t);
}
static void fmt_gb(long mib, char *b, size_t n)
{
    if (mib >= 1024) snprintf(b, n, "%.1f GB", mib / 1024.0);
    else snprintf(b, n, "%ld MB", mib);
}
static const char *tname(int t) { return t >= 0 && t < MT_NTESTS ? mtest_test_name[t] : "(not available)"; }
static const char *base_of(const char *p) { const char *b = strrchr(p, '/'); return b ? b + 1 : p; }
static void lbl_set(GtkWidget *l, const char *t) { if (l) gtk_label_set_text(GTK_LABEL(l), t); }
static GtkWidget *lbl(const char *t, const char *cls)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (cls) gtk_style_context_add_class(gtk_widget_get_style_context(l), cls);
    return l;
}
static GtkWidget *wrap_lbl(const char *t, const char *cls, int wchars)
{
    GtkWidget *l = lbl(t, cls);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 140);
    gtk_label_set_width_chars(GTK_LABEL(l), wchars);
    return l;
}
static GtkWidget *btn(const char *label, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    gtk_widget_set_tooltip_text(b, tip);
    if (cb) g_signal_connect(b, "clicked", cb, NULL);
    return b;
}
static void color_label(GtkWidget *l, const char *hex, int is_bold)
{
    PangoAttrList *a = pango_attr_list_new();
    GdkRGBA rgba;
    if (is_bold) pango_attr_list_insert(a, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    if (hex && gdk_rgba_parse(&rgba, hex))
        pango_attr_list_insert(a, pango_attr_foreground_new((guint16)(rgba.red * 65535), (guint16)(rgba.green * 65535), (guint16)(rgba.blue * 65535)));
    gtk_label_set_attributes(GTK_LABEL(l), a);
    pango_attr_list_unref(a);
}

/* ---- the profile drop-down ---- */
static int load_sel(const sel_t *s, mtest_profile *p, char *why, size_t n)
{
    static const char *const ids[] = { "quick", "light", "standard", "heavy", "extreme" };
    why[0] = 0;
    if (s->kind == SK_BUILTIN) { if (mtp_builtin(ids[s->idx], p)) { snprintf(why, n, "built-in profile missing"); return -1; } return 0; }
    if (s->kind == SK_EXTREME) { if (mtp_builtin("extreme", p)) { snprintf(why, n, "built-in profile missing"); return -1; } return 0; }
    return mtp_load(s->path, p, why, n);
}
static void sel_add(int kind, int idx, const char *path, const char *label)
{
    sel_t *s;
    if (G.nsel >= MAXSEL) return;
    s = &G.sel[G.nsel++];
    s->kind = kind; s->idx = idx;
    snprintf(s->path, sizeof s->path, "%s", path ? path : "");
    snprintf(s->label, sizeof s->label, "%s", label);
}
static int sel_find(const char *setting)
{
    int i;
    if (!setting || !*setting) return -1;
    for (i = 0; i < G.nsel; i++) {
        static const char *const ids[] = { "quick", "light", "standard", "heavy", "extreme" };
        if (G.sel[i].kind == SK_BUILTIN && !strcmp(ids[G.sel[i].idx], setting)) return i;
        if (G.sel[i].kind == SK_EXTREME && !strcmp("extreme-until-stop", setting)) return i;
        if ((G.sel[i].kind == SK_USER || G.sel[i].kind == SK_RECENT || G.sel[i].kind == SK_FILE) && !strcmp(G.sel[i].path, setting)) return i;
    }
    return -1;
}
static void sel_setting(const sel_t *s, char *b, size_t n)
{
    static const char *const ids[] = { "quick", "light", "standard", "heavy", "extreme" };
    if (s->kind == SK_BUILTIN) snprintf(b, n, "%s", ids[s->idx]);
    else if (s->kind == SK_EXTREME) snprintf(b, n, "extreme-until-stop");
    else snprintf(b, n, "%s", s->path);
}
static void pcur_reload(void);
static void on_combo(GtkComboBox *c, gpointer d);
static void combo_fill(const char *want_setting, const char *extra_file)
{
    static const char *const ids[] = { "quick", "light", "standard", "heavy", "extreme" };
    char (*paths)[512] = malloc(256 * sizeof *paths);
    int i, n, at;
    char lab[240];
    G.nsel = 0;
    for (i = 0; i < 5; i++) {
        mtest_profile p;
        if (mtp_builtin(ids[i], &p)) continue;
        snprintf(lab, sizeof lab, "%s (SRS)", p.name);
        sel_add(SK_BUILTIN, i, NULL, lab);
        if (i == 4) sel_add(SK_EXTREME, 0, NULL, "Extreme, until Stop");
        mtp_free(&p);
    }
    n = paths ? mtp_user_list(paths, 256) : 0;
    for (i = 0; i < n && i < 40; i++) {
        mtest_profile p;
        char why[200];
        if (mtp_load(paths[i], &p, why, sizeof why)) snprintf(lab, sizeof lab, "%s (my profile, not readable)", base_of(paths[i]));
        else { snprintf(lab, sizeof lab, "%s (my profile)", p.name[0] ? p.name : base_of(paths[i])); mtp_free(&p); }
        sel_add(SK_USER, 0, paths[i], lab);
    }
    free(paths);
    G.nrecent = mtp_recent_prune(G.recent, G.nrecent);
    for (i = 0; i < G.nrecent; i++) {
        snprintf(lab, sizeof lab, "%s (TM5)", base_of(G.recent[i]));
        sel_add(SK_RECENT, 0, G.recent[i], lab);
    }
    if (extra_file && *extra_file && sel_find(extra_file) < 0) {
        snprintf(lab, sizeof lab, "%s (file)", base_of(extra_file));
        sel_add(SK_FILE, 0, extra_file, lab);
    }
    sel_add(SK_OPEN_TM5, 0, NULL, "Open TM5 profile...");
    sel_add(SK_OPEN_SRS, 0, NULL, "Open SRS profile...");
    at = sel_find(want_setting);
    if (at < 0) at = sel_find("standard");
    g_signal_handlers_block_by_func(G.combo, on_combo, NULL);
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(G.combo));
    for (i = 0; i < G.nsel; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(G.combo), G.sel[i].label);
    G.cur = at;
    gtk_combo_box_set_active(GTK_COMBO_BOX(G.combo), at);
    g_signal_handlers_unblock_by_func(G.combo, on_combo, NULL);
}

/* ---- the settings under "More options" -> mtest_opts ---- */
static void opts_from_ui(mtest_opts *o)
{
    mtest_opts_default(o);
    gtk_spin_button_update(GTK_SPIN_BUTTON(G.mem_spin));
    gtk_spin_button_update(GTK_SPIN_BUTTON(G.cyc_spin));
    if (gtk_spin_button_get_value(GTK_SPIN_BUTTON(G.mem_spin)) > 0) o->total_mib = (long)(gtk_spin_button_get_value(GTK_SPIN_BUTTON(G.mem_spin)) * 1024.0 + 0.5);
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.cyc_check))) o->cycles = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(G.cyc_spin));
    else if (G.cur >= 0 && G.sel[G.cur].kind == SK_EXTREME) o->cycles = 0;   /* "Extreme, until Stop" */
    o->stop_on_error = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.stopfirst));
    o->leave_one = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.leaveone));
}

/* ---- the idle boxes and the warnings (what the controller's precheck says about the shown choice) ---- */
static void facts_update(void)
{
    char t[1400], a[40], b[40], c[200], tmp[200], x[40], y[40];
    mtest_edac e;
    long total = mtest_memtotal_mib(), avail = mtest_memavail_mib();
    int dimms = mtest_dimm_count(), temp = mtest_dimm_temp_c();
    const mtest_status *st = G.have ? &G.st : NULL;
    int workers = st && st->workers > 0 ? st->workers : G.sz_ok ? G.sz.workers : 0;
    unsigned long long llc = st && st->llc_bytes ? st->llc_bytes : mtest_llc_bytes();
    if (!G.page) return;
    mtest_cpu_line(c, sizeof c);
    if (!c[0]) snprintf(c, sizeof c, "%s", sys_cpu_name() ? sys_cpu_name() : "CPU");
    if (G.ncores > 0) snprintf(tmp, sizeof tmp, "%d core%s, %d thread%s", G.ncores, G.ncores == 1 ? "" : "s", G.nthr, G.nthr == 1 ? "" : "s");
    else snprintf(tmp, sizeof tmp, "the cores cannot be read");
    if (workers > 0) snprintf(a, sizeof a, "%d", workers); else snprintf(a, sizeof a, "-");
    snprintf(t, sizeof t, "%s\n%s\nWorkers: %s     Vector: %s\nLast-level cache: %llu MB", c, tmp, a, mtest_isa_name(mtest_resolve_isa(0, NULL, 0)), llc >> 20);
    lbl_set(G.proc, t);
    if (total > 0) fmt_gb(total, a, sizeof a); else snprintf(a, sizeof a, "not read");
    if (avail > 0) fmt_gb(avail, b, sizeof b); else snprintf(b, sizeof b, "not read");
    snprintf(t, sizeof t, "Installed: %s", a);
    if (dimms > 0) snprintf(t + strlen(t), sizeof t - strlen(t), "  %d DIMM%s", dimms, dimms == 1 ? "" : "s");
    snprintf(t + strlen(t), sizeof t - strlen(t), "     Free now: %s\n", b);
    mtest_timings_line(tmp, sizeof tmp);
    if (st && st->timings[0]) snprintf(tmp, sizeof tmp, "%s", st->timings);
    if (tmp[0]) snprintf(t + strlen(t), sizeof t - strlen(t), "Timings: %s\n", tmp);
    if (temp > 0) snprintf(a, sizeof a, "%d C", temp); else snprintf(a, sizeof a, "-");
    snprintf(t + strlen(t), sizeof t - strlen(t), "DIMM temperature: %s\n", a);
    if (st && st->size_line[0]) snprintf(t + strlen(t), sizeof t - strlen(t), "Testing: %s\n", st->size_line);
    else if (G.sz_ok && G.sz.total_mib > 0) {
        fmt_gb(G.sz.total_mib, x, sizeof x);
        fmt_gb(G.sz.headroom_mib, y, sizeof y);
        snprintf(t + strlen(t), sizeof t - strlen(t), "Testing: %d x %ld MB = %s (%s left free)\n", G.sz.workers, G.sz.per_mib, x, y);
    }
    if (st && (st->locked_mib > 0 || st->total_mib > 0)) {
        char was[100];
        mtest_lock_was(st, ", ", "", was, sizeof was);   /* F1: the areas still tested; the start's lock said apart */
        snprintf(t + strlen(t), sizeof t - strlen(t), "Locked: %s (%ld of %ld MB%s)     Huge pages: %d %%\n", st->lock_partial ? "not fully" : "all",
                 st->locked_mib, st->total_mib, was, st->huge_pct);
    }
    if (st && st->shrink_line[0]) snprintf(t + strlen(t), sizeof t - strlen(t), "%s\n", st->shrink_line);
    if (st && st->edac_line[0]) snprintf(t + strlen(t), sizeof t - strlen(t), "%s", st->edac_line);
    else if (!G.mine && !G.sth) {
        memset(&e, 0, sizeof e);
        mtest_edac_read(&e, 1);
        if (e.present) snprintf(t + strlen(t), sizeof t - strlen(t), "EDAC: present (%d module%s watched)", e.n, e.n == 1 ? "" : "s");
        else snprintf(t + strlen(t), sizeof t - strlen(t), "EDAC: not present (memory without ECC)");
    } else snprintf(t + strlen(t), sizeof t - strlen(t), "EDAC: reading...");
    lbl_set(G.mem, t);
}
static void warn_show(void)
{
    char *m = g_strdup(""), *n;
    int i;
    for (i = 0; i < G.nw; i++) {
        char *e = g_markup_escape_text(G.warn_txt[i], -1);
        n = g_strdup_printf("%s%s<span background=\"#f6d32d\" foreground=\"#1e1e1e\"> \xE2\x9A\xA0 %s </span>", m, i ? "\n" : "", e);
        g_free(e); g_free(m); m = n;
    }
    if (G.pre_why[0]) {
        char *e = g_markup_escape_text(G.pre_why, -1);
        n = g_strdup_printf("%s%s<span background=\"#e5a50a\" foreground=\"#1e1e1e\"> Cannot start with this choice: %s </span>", m, G.nw ? "\n" : "", e);
        g_free(e); g_free(m); m = n;
    }
    gtk_label_set_markup(GTK_LABEL(G.warn), m);
    gtk_widget_set_visible(G.warn, G.nw > 0 || G.pre_why[0]);
    g_free(m);
}
static void precheck_now(void)
{
    mtest_opts o;
    int n;
    if (!G.page) return;
    G.nw = 0; G.pre_why[0] = 0; G.sz_ok = 0;
    if (G.have_pcur && !G.mine && !G.sth && mtest_available()) {
        opts_from_ui(&o);
        memset(&G.sz, 0, sizeof G.sz);
        n = mtest_precheck(G.pcur, &o, &G.sz, G.warn_txt, MAXW, G.pre_why, sizeof G.pre_why);
        if (n < 0) { G.nw = 0; } else { G.nw = n; G.sz_ok = 1; G.pre_why[0] = 0; }
    } else if (!G.have_pcur) snprintf(G.pre_why, sizeof G.pre_why, "%s", G.pcur_why);
    warn_show();
    facts_update();
}
static void pcur_reload(void)
{
    if (G.have_pcur) { mtp_free(G.pcur); G.have_pcur = 0; }
    G.pcur_why[0] = 0;
    if (G.cur >= 0 && G.cur < G.nsel && G.sel[G.cur].kind < SK_OPEN_TM5) {
        memset(G.pcur, 0, sizeof *G.pcur);
        if (!load_sel(&G.sel[G.cur], G.pcur, G.pcur_why, sizeof G.pcur_why)) G.have_pcur = 1;
        else if (!G.pcur_why[0]) snprintf(G.pcur_why, sizeof G.pcur_why, "the profile could not be read");
    }
}

/* ---- what the Tests box and the table show ---- */
static int cell_ck(const mtest_row *r, const mtest_profile *p)
{
    if (r->state == MTR_SKIP || r->test < 0 || (p && r->step >= 0 && r->step < p->nstep && p->step[r->step].unavailable[0])) return CK_HATCH;
    if (r->state == MTR_CRASH || r->state == MTR_FAIL || r->errors > 0) return CK_RED;
    if (r->state == MTR_RUN) return CK_BLUE;
    if (r->state == MTR_DONE) return CK_GREEN;
    return CK_GREY;
}
static void cell_tip(cell_t *c, const mtest_profile *p, int step, const mtest_row *r)
{
    const mtest_step *s = p && step >= 0 && step < p->nstep ? &p->step[step] : NULL;
    snprintf(c->tip, sizeof c->tip, "%d  %s", c->num, tname(c->test));
    if (s && s->src_line[0]) snprintf(c->tip + strlen(c->tip), sizeof c->tip - strlen(c->tip), "\nTM5: %s  ->  SRS: %s", s->src_line, s->srs_line[0] ? s->srs_line : "-");
    if (s && s->unavailable[0]) snprintf(c->tip + strlen(c->tip), sizeof c->tip - strlen(c->tip), "\nNot available: %s", s->unavailable);
    if (r && r->why[0]) snprintf(c->tip + strlen(c->tip), sizeof c->tip - strlen(c->tip), "\n%s", r->why);
    if (r && r->errors) snprintf(c->tip + strlen(c->tip), sizeof c->tip - strlen(c->tip), "\nErrors: %lld (%lld read, %lld stored wrong)", r->errors, r->read_errs, r->stored_errs);
}
static void cells_build(void)
{
    int i;
    G.ncell = 0;
    if (G.have && G.st.nrows > 0) {
        const mtest_profile *p = G.have_pd ? G.pd : NULL;
        for (i = 0; i < G.st.nrows && G.ncell < MTEST_MAX_ROWS; i++) {
            const mtest_row *r = &G.st.row[i];
            cell_t *c = &G.cell[G.ncell++];
            c->num = p && r->step >= 0 && r->step < p->nstep ? p->step[r->step].num : i + 1;
            c->test = r->test;
            c->ck = cell_ck(r, p);
            c->errors = r->errors;
            cell_tip(c, p, r->step, r);
        }
    } else if (G.have_pcur) {
        const mtest_profile *p = G.pcur;
        for (i = 0; i < p->nseq && G.ncell < MTEST_MAX_ROWS; i++) {
            int s = p->seq[i];
            cell_t *c = &G.cell[G.ncell++];
            if (s < 0 || s >= p->nstep) { memset(c, 0, sizeof *c); c->ck = CK_HATCH; continue; }
            c->num = p->step[s].num;
            c->test = p->step[s].test;
            c->ck = p->step[s].unavailable[0] || p->step[s].test < 0 ? CK_HATCH : CK_GREY;
            c->errors = 0;
            cell_tip(c, p, s, NULL);
        }
    }
}
static void cell_rect(int i, int width, int *x, int *y, int *w, int *h)
{
    int cw = 44, gap = 8, rowh = 54, cols = (width - gap) / (cw + gap);
    if (cols < 1) cols = 1;
    *x = gap + (i % cols) * (cw + gap);
    *y = 4 + (i / cols) * rowh;
    *w = cw; *h = 26;
}
static void rgb(cairo_t *cr, int ck)
{
    static const double c[5][3] = { { 0.60, 0.60, 0.58 }, { 0.21, 0.52, 0.89 }, { 0.15, 0.64, 0.41 }, { 0.75, 0.11, 0.16 }, { 0.75, 0.75, 0.74 } };
    cairo_set_source_rgb(cr, c[ck][0], c[ck][1], c[ck][2]);
}
static gboolean cells_draw(GtkWidget *w, cairo_t *cr, gpointer d)
{
    int i, width = gtk_widget_get_allocated_width(w);
    GtkStyleContext *sc = gtk_widget_get_style_context(w);
    GdkRGBA fg;
    PangoLayout *lay;
    (void)d;
    gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &fg);
    lay = pango_cairo_create_layout(cr);
    for (i = 0; i < G.ncell; i++) {
        int x, y, cw, ch;
        char t[40];
        cell_rect(i, width, &x, &y, &cw, &ch);
        rgb(cr, G.cell[i].ck);
        cairo_rectangle(cr, x, y, cw, ch);
        cairo_fill(cr);
        if (G.cell[i].ck == CK_HATCH) {
            int k;
            cairo_set_source_rgb(cr, 0.45, 0.45, 0.45);
            cairo_set_line_width(cr, 1.0);
            for (k = -ch; k < cw; k += 6) { cairo_move_to(cr, x + k, y + ch); cairo_line_to(cr, x + k + ch, y); }
            cairo_save(cr);
            cairo_rectangle(cr, x, y, cw, ch);
            cairo_clip(cr);
            cairo_stroke(cr);
            cairo_restore(cr);
        }
        snprintf(t, sizeof t, "%d", G.cell[i].num);
        pango_layout_set_text(lay, t, -1);
        {
            int tw, th;
            pango_layout_get_pixel_size(lay, &tw, &th);
            cairo_set_source_rgb(cr, 1, 1, 1);
            if (G.cell[i].ck == CK_HATCH || G.cell[i].ck == CK_GREY) cairo_set_source_rgb(cr, 0.1, 0.1, 0.1);
            cairo_move_to(cr, x + (cw - tw) / 2.0, y + (ch - th) / 2.0);
            pango_cairo_show_layout(cr, lay);
        }
        snprintf(t, sizeof t, "%lld", G.cell[i].errors);
        pango_layout_set_text(lay, t, -1);
        {
            int tw, th;
            pango_layout_get_pixel_size(lay, &tw, &th);
            gdk_cairo_set_source_rgba(cr, &fg);
            if (G.cell[i].errors) cairo_set_source_rgb(cr, 0.75, 0.11, 0.16);
            cairo_move_to(cr, x + (cw - tw) / 2.0, y + ch + 2);
            pango_cairo_show_layout(cr, lay);
        }
    }
    g_object_unref(lay);
    return FALSE;
}
static void cells_size(GtkWidget *w, GdkRectangle *a, gpointer d)
{
    int x, y, cw, ch, need = 60, cur = 0;
    (void)d;
    if (G.ncell > 0) { cell_rect(G.ncell - 1, a->width, &x, &y, &cw, &ch); need = y + ch + 24; }
    gtk_widget_get_size_request(w, NULL, &cur);
    if (cur != need) gtk_widget_set_size_request(w, 200, need);
}
static gboolean cells_tip(GtkWidget *w, gint x, gint y, gboolean kb, GtkTooltip *t, gpointer d)
{
    int i, width = gtk_widget_get_allocated_width(w);
    (void)kb; (void)d;
    for (i = 0; i < G.ncell; i++) {
        int cx, cy, cw, ch;
        cell_rect(i, width, &cx, &cy, &cw, &ch);
        if (x >= cx && x < cx + cw && y >= cy && y < cy + ch + 18) { gtk_tooltip_set_text(t, G.cell[i].tip); return TRUE; }
    }
    return FALSE;
}
static gboolean bits_draw(GtkWidget *w, cairo_t *cr, gpointer d)
{
    unsigned long long mx = 0;
    int i;
    (void)d; (void)w;
    for (i = 0; i < 64; i++) if (G.st.bit[i] > mx) mx = G.st.bit[i];
    for (i = 0; i < 64; i++) {
        int col = i % 16, row = i / 16, x = 4 + col * 26, y = 4 + row * 26;
        double f = G.have && mx ? (double)G.st.bit[i] / (double)mx : 0.0;
        cairo_set_source_rgb(cr, 0.93 - 0.55 * f, 0.93 - 0.85 * f, 0.93 - 0.85 * f);
        if (G.have && G.st.bit[i]) cairo_set_source_rgb(cr, 0.85 - 0.6 * f, 0.45 - 0.4 * f, 0.4 - 0.35 * f);
        cairo_rectangle(cr, x, y, 22, 22);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, 0.5, 0.5, 0.5);
        cairo_set_line_width(cr, 0.5);
        cairo_rectangle(cr, x + 0.5, y + 0.5, 21, 21);
        cairo_stroke(cr);
    }
    return FALSE;
}
static gboolean bits_tip(GtkWidget *w, gint x, gint y, gboolean kb, GtkTooltip *t, gpointer d)
{
    char s[160];
    int col = (x - 4) / 26, row = (y - 4) / 26, i;
    (void)w; (void)kb; (void)d;
    if (x < 4 || y < 4 || col > 15 || row > 3) return FALSE;
    i = row * 16 + col;
    snprintf(s, sizeof s, "Bit %d: %llu error%s (a lane of the 64-bit word as the CPU sees it, not a chip)", i, G.have ? G.st.bit[i] : 0, G.have && G.st.bit[i] == 1 ? "" : "s");
    gtk_tooltip_set_text(t, s);
    return TRUE;
}

/* ---- the log ---- */
static void log_clear(void)
{
    if (G.logbuf) gtk_text_buffer_set_text(G.logbuf, "", -1);
    G.log_from = 0;
    G.log_nerr = 0;
}
static void log_sync(void)
{
    char lines[16][240];
    int n, total;
    GtkTextIter it;
    if (!G.page || !G.logbuf) return;
    while ((n = mtest_log(lines, G.log_from, 16, &total)) > 0) {
        int i;
        for (i = 0; i < n; i++) {
            const char *body = strlen(lines[i]) > 10 ? lines[i] + 10 : lines[i];
            gtk_text_buffer_get_end_iter(G.logbuf, &it);
            if (!strncmp(body, "ERROR", 5)) { gtk_text_buffer_insert_with_tags_by_name(G.logbuf, &it, lines[i], -1, "err", NULL); G.log_nerr++; }
            else gtk_text_buffer_insert(G.logbuf, &it, lines[i], -1);
            gtk_text_buffer_insert(G.logbuf, &it, "\n", 1);
        }
        G.log_from += n;
    }
    if (G.have && G.st.errors > 0 && G.log_nerr == 0 && !G.mine) { /* a record: no log kept, the table below has the records */ }
}
static void log_scroll(void)
{
    GtkTextIter it;
    GtkTextMark *m;
    if (!G.page || !G.logbuf) return;
    gtk_text_buffer_get_end_iter(G.logbuf, &it);
    m = gtk_text_buffer_create_mark(G.logbuf, NULL, &it, FALSE);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(G.logv), m);
    gtk_text_buffer_delete_mark(G.logbuf, m);
}

/* ---- the report, the verdict, the reasons ---- */
static char *report_text(void)
{
    char *buf = NULL, *r;
    size_t len = 0;
    FILE *f;
    srs_out o;
    if (!G.have || !(f = open_memstream(&buf, &len))) return NULL;
    so_text_init(&o, f);
    mtest_render(&o, &G.st);
    if (o.col) fputc('\n', f);
    fclose(f);
    r = g_strdup(buf ? buf : "");
    free(buf);
    return r;
}
/* the lines the report prints under "What makes this result less certain" (the controller's own list: orange reasons, always
   shown, also under a red verdict) */
static void reasons_from(const char *rep)
{
    const char *h = rep ? strstr(rep, "What makes this result less certain") : NULL;
    G.reasons_txt[0] = 0;
    if (!h) return;
    h = strchr(h, '\n');
    while (h && *h) {
        const char *e;
        h++;
        while (*h == '\n') h++;
        if (strncmp(h, "- ", 2)) break;
        e = strchr(h, '\n');
        snprintf(G.reasons_txt + strlen(G.reasons_txt), sizeof G.reasons_txt - strlen(G.reasons_txt), "%s%.*s", G.reasons_txt[0] ? "\n" : "", (int)(e ? e - h : (long)strlen(h)), h);
        h = e;
    }
}
static void result_update(void)
{
    char s[700], lines[8][240], *t;
    int v, i, nl;
    if (G.mine || G.sth || !G.have) {
        gtk_widget_hide(G.verdict); gtk_widget_hide(G.reasons); gtk_widget_hide(G.hints);
        G.verdict_color = C_BLACK;
        G.reasons_txt[0] = 0;
        return;
    }
    v = mtest_verdict(&G.st, s, sizeof s);
    t = g_strdup_printf("Verdict: %s", s);
    lbl_set(G.verdict, t);
    g_free(t);
    G.verdict_color = mtest_verdict_color(&G.st);
    color_label(G.verdict, v == MTV_GREEN ? col_green : v == MTV_ORANGE ? col_orange : v == MTV_RED ? col_red : NULL, 1);
    gtk_widget_show(G.verdict);
    t = report_text();
    reasons_from(t);
    g_free(t);
    if (G.reasons_txt[0]) {
        lbl_set(G.reasons, G.reasons_txt);
        color_label(G.reasons, col_orange, 0);
        gtk_widget_show(G.reasons);
    } else gtk_widget_hide(G.reasons);
    nl = mtest_hints(&G.st, lines, 8);
    t = g_strdup("");
    for (i = 0; i < nl; i++) { char *n = g_strdup_printf("%s%s%s", t, i ? "\n" : "", lines[i]); g_free(t); t = n; }
    lbl_set(G.hints, t);
    gtk_widget_set_visible(G.hints, nl > 0);
    g_free(t);
}

/* ---- the status, the boxes ---- */
static void status_update(void)
{
    char t[1800], dur[40], eta[60] = "-", left[160] = "", cyc[60];
    const mtest_status *st = &G.st;
    if (G.sth) {
        snprintf(t, sizeof t, "Stopping... (the engine ends the step it is in and gives the memory back; usually 1 to 3 s, at most about 6.5 s)");
        lbl_set(G.status, t);
    } else if (G.note[0]) lbl_set(G.status, G.note);
    else if (!G.have) lbl_set(G.status, "Not run yet. Choose a profile, then press Start. Nothing runs until you press Start.");
    else if (G.saved[0]) { snprintf(t, sizeof t, "%s Report saved to %s", st->status, G.saved); lbl_set(G.status, t); }
    else lbl_set(G.status, st->status);
    if (G.have && !G.sth) {
        fmt_dur(st->elapsed_s, dur, sizeof dur);
        if (st->eta_s > 0 && G.mine) { if (st->eta_s >= 90) snprintf(eta, sizeof eta, "about %.0f min", st->eta_s / 60.0); else snprintf(eta, sizeof eta, "about %.0f s", st->eta_s); }
        if (G.mine && st->phase == 2) snprintf(left, sizeof left, "\nWaiting for late errors: %.0f s left", st->late_left_s);
        else if (G.mine && st->hold_left_s > 0) snprintf(left, sizeof left, "\nRefresh hold: waiting %.0f s", st->hold_left_s);
        if (st->cycles) snprintf(cyc, sizeof cyc, "%d of %d", st->cycle, st->cycles);
        else snprintf(cyc, sizeof cyc, "%d, until Stop", st->cycle);
        snprintf(t, sizeof t, "Time: %s\nCycle: %s\nErrors: %lld\nLeft: %s%s", dur, cyc, st->errors, eta, left);
        lbl_set(G.stat, t);
    } else if (!G.have) lbl_set(G.stat, "Time: -\nCycle: -\nErrors: 0\nLeft: -");
    {
        char sq[900] = "Sequence:";
        int i;
        for (i = 0; i < G.ncell && strlen(sq) < 800; i++) snprintf(sq + strlen(sq), sizeof sq - strlen(sq), " %d", G.cell[i].num);
        if (!G.ncell) snprintf(sq, sizeof sq, "Sequence: -");
        lbl_set(G.seq, sq);
    }
    if (G.have && G.mine && G.st.cur_seq >= 0 && G.st.cur_seq < G.ncell) {
        const cell_t *c = &G.cell[G.st.cur_seq];
        const mtest_step *s = G.have_pd && G.st.row[G.st.cur_seq].step >= 0 && G.st.row[G.st.cur_seq].step < G.pd->nstep ? &G.pd->step[G.st.row[G.st.cur_seq].step] : NULL;
        char ch[40] = "whole-area chunks";
        if (s && s->chunk_mb > 0) snprintf(ch, sizeof ch, "%ld MB chunks", s->chunk_mb);
        snprintf(t, sizeof t, "Now: %d %s - %s - %.0f %%", c->num, tname(c->test), ch, G.st.cur_pct);
        lbl_set(G.now, t);
    } else lbl_set(G.now, "Now: -");
}

static void banner_show(const char *text, int crash, int discard)
{
    lbl_set(G.ban_text, text);
    gtk_widget_set_visible(G.b_resume, crash);
    gtk_widget_set_visible(G.b_over, crash);
    gtk_widget_set_visible(G.b_discard, discard);
    gtk_widget_show(G.banner);
}

static void details_update(int force)
{
    mtest_err buf[256];
    int n, i;
    GtkTreeIter it;
    char t[4000] = "";
    if (!G.page) return;
    if (!G.have || G.st.errors_listed == 0) {
        if (G.shown_errs) gtk_list_store_clear(G.estore);
        G.shown_errs = 0;
    }
    if (G.have && G.st.errors_listed < G.shown_errs) { gtk_list_store_clear(G.estore); G.shown_errs = 0; }
    while (G.have && G.shown_errs < G.st.errors_listed && G.shown_errs < MTEST_MAX_ERRS) {
        n = G.from_record ? mtest_record_errors(buf, G.shown_errs, 256) : mtest_errors(buf, G.shown_errs, 256);
        if (n <= 0) break;
        for (i = 0; i < n; i++) {
            const mtest_err *e = &buf[i];
            unsigned long long x = e->read ^ e->expect;
            char c[EC_COUNT][160], bits[120] = "";
            int bt, nb = 0, j;
            for (bt = 0; bt < 64; bt++) if (x >> bt & 1) { if (nb++ < 6) snprintf(bits + strlen(bits), sizeof bits - strlen(bits), "%s%d(%s)", nb > 1 ? "," : "", bt, (e->read >> bt & 1) ? "0>1" : "1>0"); }
            if (nb > 6) snprintf(bits + strlen(bits), sizeof bits - strlen(bits), ",...");
            snprintf(c[EC_N], sizeof c[0], "%d", G.shown_errs + i + 1);
            snprintf(c[EC_CYCLE], sizeof c[0], "%d", e->cycle + 1);
            snprintf(c[EC_STEP], sizeof c[0], "%d", G.have_pd && e->step >= 0 && e->step < G.pd->nstep ? G.pd->step[e->step].num : e->step);
            snprintf(c[EC_TEST], sizeof c[0], "%s", tname(e->test));
            snprintf(c[EC_WORKER], sizeof c[0], "%d", e->worker);
            snprintf(c[EC_CPU], sizeof c[0], "%d", e->cpu);
            snprintf(c[EC_OFFSET], sizeof c[0], "0x%llX", e->offset);
            snprintf(c[EC_ADDR], sizeof c[0], "0x%llX", e->vaddr);
            snprintf(c[EC_READ], sizeof c[0], "0x%016llX", e->read);
            snprintf(c[EC_EXPECT], sizeof c[0], "0x%016llX", e->expect);
            snprintf(c[EC_XOR], sizeof c[0], "0x%016llX", x);
            snprintf(c[EC_BITS], sizeof c[0], "%s", bits);
            snprintf(c[EC_KIND], sizeof c[0], "%s", e->kind == MTE_READ ? "read error (re-read OK)" : "stored wrong");
            snprintf(c[EC_SEEN], sizeof c[0], "-");
            gtk_list_store_append(G.estore, &it);
            for (j = 0; j < EC_COUNT; j++) gtk_list_store_set(G.estore, &it, j, c[j], -1);
        }
        G.shown_errs += n;
    }
    (void)force;
    /* errors per test x cycle */
    if (G.have) {
        int r;
        for (r = 0; r < G.st.nrows && strlen(t) < 3400; r++) {
            long long cy[MTEST_CYCLES_KEPT];
            int m = G.from_record ? mtest_record_cycle_errors(r, cy, MTEST_CYCLES_KEPT) : mtest_cycle_errors(r, cy, MTEST_CYCLES_KEPT), k, any = 0;
            for (k = 0; k < m; k++) any |= cy[k] != 0;
            if (!any) continue;
            snprintf(t + strlen(t), sizeof t - strlen(t), "%s%d %s:", t[0] ? "\n" : "", G.cell[r].num, tname(G.st.row[r].test));
            for (k = 0; k < m && strlen(t) < 3600; k++) snprintf(t + strlen(t), sizeof t - strlen(t), " cycle %d: %lld;", k + 1 + (G.st.cycle > m ? G.st.cycle - m : 0), cy[k]);
        }
    }
    lbl_set(G.cyc, t[0] ? t : "Errors per test and cycle: none");
    if (G.have) {
        const mtest_status *st = &G.st;
        if (!st->errors_checked) snprintf(t, sizeof t, "Machine-check errors: not checked (the kernel log could not be read)");
        else if (st->mce[0] + st->mce[1] + st->mce[2] + st->mce[3] == 0 && !st->memfail) snprintf(t, sizeof t, "Machine-check errors: none");
        else snprintf(t, sizeof t, "Machine-check errors: memory controller %d, fabric or cache %d, CPU core %d, not tied to anything %d%s%s", st->mce[MCE_C_MEM], st->mce[MCE_C_FABRIC],
                      st->mce[MCE_C_CORE], st->mce[MCE_C_UNTIED], st->mce_line[0] ? "\n" : "", st->mce_line);
        lbl_set(G.mce, t);
        lbl_set(G.edac, st->edac_line[0] ? st->edac_line : "EDAC: not read");
    } else { lbl_set(G.mce, "Machine-check errors: no run yet"); lbl_set(G.edac, "EDAC: no run yet"); }
    {
        const mtest_profile *p = G.have && G.have_pd ? G.pd : G.have_pcur ? G.pcur : NULL;
        int i;
        t[0] = 0;
        for (i = 0; p && i < p->nnote && strlen(t) < 3000; i++) snprintf(t + strlen(t), sizeof t - strlen(t), "%s%s", t[0] ? "\n" : "", p->note[i]);
        for (i = 0; p && p->kind == MTK_TM5 && i < p->nstep && strlen(t) < 3000; i++)
            if (p->step[i].mapping != MTM_MAPPED && p->step[i].src_line[0])
                snprintf(t + strlen(t), sizeof t - strlen(t), "%s%s %s -> %s", t[0] ? "\n" : "", p->step[i].mapping == MTM_APPROX ? "approximated:" : "not used:", p->step[i].src_line, p->step[i].srs_line);
        lbl_set(G.map, t[0] ? t : "Mapping notes: none");
    }
    gtk_widget_queue_draw(G.bits);
}

static const char *memtest_gui_blocked(char *tip, size_t n);
static void sens(void)
{
    int stopping = G.sth != NULL, running = G.mine, idle = !running && !stopping, avail = mtest_available();
    char tip[400];
    const char *other = idle && avail ? memtest_gui_blocked(tip, sizeof tip) : NULL;
    gtk_widget_set_sensitive(G.b_start, idle && avail && !other);
    gtk_widget_set_tooltip_text(G.b_start, other ? tip : "Start the memory test with this profile (asks first when something needs your OK)");
    gtk_widget_set_tooltip_text(G.b_resume, other ? tip : "Go on with that run: the steps it finished keep their results (asks first)");
    gtk_widget_set_tooltip_text(G.b_over, other ? tip : "Forget that run and start a new one with the profile above (asks first)");
    gtk_widget_set_sensitive(G.b_stop, running && !stopping);
    gtk_widget_set_sensitive(G.b_skip, running && !stopping && G.have && G.st.phase == 2);
    gtk_widget_set_sensitive(G.b_copy, G.have);
    gtk_widget_set_sensitive(G.b_save, G.have && !running && !stopping);
    gtk_widget_set_sensitive(G.b_resume, idle && avail && !other);
    gtk_widget_set_sensitive(G.b_over, idle && avail && !other);
    gtk_widget_set_sensitive(G.combo, idle && avail);
    gtk_widget_set_sensitive(G.b_open, idle && avail);
    gtk_widget_set_sensitive(G.b_info, G.have_pcur || G.have_pd);
    gtk_widget_set_sensitive(G.opts, idle && avail);
}
static const char *memtest_gui_blocked(char *tip, size_t n)
{
    const char *other = H.other_load ? H.other_load() : NULL;
    char gw[300];
    if (other && strcmp(other, "Memory Test")) snprintf(tip, n, "%s is running - wait for it or press Stop on its page", other);
    else if (lg_blocked(LG_MEMTEST, gw, sizeof gw)) {
        gw[0] = (char)toupper((unsigned char)gw[0]);
        snprintf(tip, n, "%s", gw);
    } else if (rr_lock_busy("memtest.lock")) snprintf(tip, n, "A memory test is running in another SRS window or terminal - stop it there first (one run per PC)");
    else return NULL;
    return tip;
}

static void refresh(void)
{
    if (!G.page) return;
    cells_build();
    status_update();
    facts_update();
    details_update(0);
    gtk_widget_queue_resize(G.cells);
    gtk_widget_queue_draw(G.cells);
    result_update();
    sens();
}

/* ---- a run ends ---- */
static void finish_run(int gui)
{
    if (!G.mine) return;
    log_sync();
    mtest_tick(&G.st);   /* running is 0: the final record has been written */
    G.mine = 0;
    G.have = 1;
    G.from_record = 0;
    if (gui && H.changed) H.changed(0);
    if (gui && G.page) { log_sync(); log_scroll(); refresh(); precheck_now(); }
}
static gpointer stop_main(gpointer d);
static gboolean stop_done(gpointer d)
{
    (void)d;
    if (!G.sth) return G_SOURCE_REMOVE;   /* memtest_tab_shutdown got there first */
    g_thread_join(G.sth);
    G.sth = NULL;
    finish_run(1);
    return G_SOURCE_REMOVE;
}
static gpointer stop_main(gpointer d)
{
    (void)d;
    mtest_stop();   /* waits for the engine; the record then says "stopped" */
    g_idle_add(stop_done, NULL);
    return NULL;
}
void memtest_tab_stop(void)
{
    if (!G.mine || G.sth) return;   /* nothing going, or a Stop already under way */
    G.sth = g_thread_new("srs-mt-stop", stop_main, NULL);
    if (G.page) { status_update(); sens(); }
}
int memtest_tab_busy(void) { return G.mine && !G.sth; }
int memtest_tab_running(void) { return G.mine || G.sth != NULL; }
void memtest_tab_shutdown(void)
{
    if (G.sth) { g_thread_join(G.sth); G.sth = NULL; finish_run(0); }
    else if (G.mine) { mtest_stop(); finish_run(0); }   /* the main loop has ended: nothing on screen to keep answering */
}

static gboolean tick(gpointer d)
{
    (void)d;
    if (!G.page) { G.timer = 0; return G_SOURCE_REMOVE; }
    G.ticks++;
    if (G.sth) { status_update(); sens(); return G_SOURCE_CONTINUE; }   /* only mtest_active() while mtest_stop runs */
    if (G.mine) {
        if (!mtest_tick(&G.st)) finish_run(1);
        else { G.have = 1; log_sync(); log_scroll(); cells_build(); status_update(); facts_update(); details_update(0); gtk_widget_queue_draw(G.cells); gtk_widget_queue_resize(G.cells); sens(); }
    } else if (gtk_widget_get_mapped(G.page)) {   /* not on screen: on_page_map does it */
        sens();
        if (G.ticks % 20 == 0) precheck_now();
    }
    return G_SOURCE_CONTINUE;
}

/* ---- the questions ---- */
static int confirm(const char *title, const char *msg_body, const char *go)
{
    GtkWidget *top = gtk_widget_get_toplevel(G.page), *d;
    const char *ans = testing() ? getenv("SRS_TEST_CONFIRM_ANSWER") : NULL;
    int ok;
    if (ans) {   /* tests only: the question's answer, said on standard error */
        fprintf(stderr, "SRS-TEST: confirm: %s: %s -> %s\n", title, msg_body, ans);
        return !strcmp(ans, "yes");
    }
    if (testing() && getenv("SRS_TEST_NOCONFIRM")) return 1;   /* tests only */
    /* MNEMONIC-MENU: memtest-confirm */
    d = gtk_message_dialog_new(GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s", msg_body);
    gtk_dialog_add_button(GTK_DIALOG(d), "Cancel", GTK_RESPONSE_CANCEL);
    gtk_dialog_add_button(GTK_DIALOG(d), go, GTK_RESPONSE_OK);
    /* MNEMONIC-END */
    gtk_window_set_title(GTK_WINDOW(d), title);
    ok = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK;
    gtk_widget_destroy(d);
    return ok;
}

/* ---- Start, Resume, Start over ---- */
static const char *const risk_words = "The memory test fills most of the free memory and runs every CPU thread hard for the whole time. A setting that is not stable "
    "can freeze or restart the PC: save your work and close other programs first. If the PC does restart, open Memory Test again - it says which step it was and can resume.";
static void rec_check(mtest_status *rec, int *have, int *crashed)
{
    memset(rec, 0, sizeof *rec);
    *crashed = 0;
    *have = mtest_record_get(rec, NULL, crashed);
}
/* mode 0 = Start with the profile shown, 1 = Resume, 2 = Start over (forgets the interrupted run) */
static void do_start(int mode, int ask)
{
    GtkWidget *top;
    char why[400], body[3000];
    mtest_status rec;
    mtest_opts o;
    int have, crashed, i, nw;
    if (!G.page || G.mine || G.sth || !mtest_available()) return;
    top = gtk_widget_get_toplevel(G.page);
    G.note[0] = 0;
    rec_check(&rec, &have, &crashed);
    if (have && rec.rec_kind == MT_REC_FOREIGN) {
        snprintf(G.note, sizeof G.note, "Not started - %s SRS does not touch it.", rec.status);
        banner_show(rec.status, 0, 0);
        status_update();
        return;
    }
    if (have && rec.rec_kind == MT_REC_DAMAGED) {
        snprintf(G.note, sizeof G.note, "Not started - %s Press Discard to remove it.", rec.status);
        banner_show(rec.status, 0, 1);
        status_update();
        return;
    }
    if (have && rec.rec_kind == MT_REC_LIVE) {
        snprintf(G.note, sizeof G.note, "Not started - A memory test is running in another SRS window. Stop it there first (one run per PC).");
        status_update();
        return;
    }
    if (mode == 0 && have && crashed) {
        snprintf(G.note, sizeof G.note, "Not started - an interrupted memory test is waiting: press Resume to go on with it, or Start over to forget it.");
        banner_show(rec.status, 1, 0);
        status_update();
        return;
    }
    if (mode == 1 && !(have && crashed)) {
        snprintf(G.note, sizeof G.note, "Not started - there is no interrupted memory test to resume.");
        gtk_widget_hide(G.banner);
        status_update();
        return;
    }
    if (H.may_start && !H.may_start(GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, why, sizeof why)) {
        snprintf(G.note, sizeof G.note, "Not started - %s", why);
        status_update();
        return;
    }
    if (mode == 1) {
        if (ask) {   /* the same warnings as a Start, for the record's profile and sizes and what the PC is doing now (I-2) */
            nw = mtest_resume_precheck(G.warn_txt, MAXW, why, sizeof why);
            if (nw < 0) { snprintf(G.note, sizeof G.note, "Not started - %s", why); status_update(); return; }
            G.nw = nw; G.pre_why[0] = 0;
            warn_show();
            snprintf(body, sizeof body, "This continues the run that was cut short. The steps that finished keep their results. If the PC restarted during a step, that step stays red; if only SRS closed during a step, that step runs again. SRS works out the amount of memory to test again.\n\n%s", risk_words);
            if (nw > 0) {
                snprintf(body + strlen(body), sizeof body - strlen(body), "\n\nThese need your OK. The test can still run:\n");
                for (i = 0; i < nw; i++) snprintf(body + strlen(body), sizeof body - strlen(body), "\n- %s", G.warn_txt[i]);
            }
            snprintf(body + strlen(body), sizeof body - strlen(body), "\n\nResume now?");
            if (!confirm("Resume the memory test?", body, "Resume")) return;
        }
        log_clear();
        if (mtest_resume(why, sizeof why)) { snprintf(G.note, sizeof G.note, "Not started - %s", why); status_update(); return; }
        if (G.have_pd) { mtp_free(G.pd); G.have_pd = 0; }
        memset(G.pd, 0, sizeof *G.pd);
        {   /* the profile saved in the record: the numbers and names of the cells */
            mtest_status tmp;
            int cr = 0;
            memset(&tmp, 0, sizeof tmp);
            mtest_record_get(&tmp, G.pd, &cr);
            G.have_pd = G.pd->nstep > 0;
        }
    } else {
        if (!G.have_pcur) { snprintf(G.note, sizeof G.note, "Not started - %s", G.pcur_why[0] ? G.pcur_why : "choose a profile first."); status_update(); return; }
        opts_from_ui(&o);
        nw = mtest_precheck(G.pcur, &o, &G.sz, G.warn_txt, MAXW, why, sizeof why);
        if (nw < 0) { snprintf(G.note, sizeof G.note, "Not started - %s", why); status_update(); return; }
        G.nw = nw; G.pre_why[0] = 0; G.sz_ok = 1;
        warn_show();
        if (ask && (mode == 2 || nw > 0)) {   /* Start over shows the same warnings as a Start (I-2) */
            if (mode == 2) snprintf(body, sizeof body, "This forgets the interrupted memory test (its results and its record) and starts a new one with the profile shown.\n\n%s", risk_words);
            else snprintf(body, sizeof body, "%s", risk_words);
            if (nw > 0) {
                snprintf(body + strlen(body), sizeof body - strlen(body), "\n\nThese need your OK. The test can still run:\n");
                for (i = 0; i < nw; i++) snprintf(body + strlen(body), sizeof body - strlen(body), "\n- %s", G.warn_txt[i]);
            }
            snprintf(body + strlen(body), sizeof body - strlen(body), mode == 2 ? "\n\nStart over?" : "\n\nStart now?");
            if (!confirm(mode == 2 ? "Start over?" : "Start the memory test?", body, mode == 2 ? "Start over" : "Start anyway")) return;
        }
        /* Start over does not touch the interrupted run's record before the new run is accepted: mtest_start replaces it, and a
           refused start (lock, load gate, interlock) leaves it for Resume */
        log_clear();
        if (mtest_start(G.pcur, &o, why, sizeof why)) { snprintf(G.note, sizeof G.note, "Not started - %s", why); status_update(); return; }
        if (G.have_pd) { mtp_free(G.pd); G.have_pd = 0; }
        memset(G.pd, 0, sizeof *G.pd);
        if (!load_sel(&G.sel[G.cur], G.pd, why, sizeof why)) G.have_pd = 1;
    }
    G.mine = G.have = 1;
    G.from_record = 0;
    G.saved[0] = 0;
    G.shown_errs = 0;
    gtk_list_store_clear(G.estore);
    gtk_widget_hide(G.banner);
    if (H.changed) H.changed(1);
    mtest_tick(&G.st);
    log_sync();
    refresh();
}
static void on_start(GtkWidget *b, gpointer d) { (void)b; (void)d; do_start(0, 1); }
static void on_resume(GtkWidget *b, gpointer d) { (void)b; (void)d; do_start(1, 1); }
static void on_over(GtkWidget *b, gpointer d) { (void)b; (void)d; do_start(2, 1); }
static void on_stop(GtkWidget *b, gpointer d) { (void)b; (void)d; memtest_tab_stop(); }
static void on_skip(GtkWidget *b, gpointer d) { (void)b; (void)d; if (G.mine && !G.sth) mtest_skip_late_wait(); }
static void on_dismiss(GtkWidget *b, gpointer d) { (void)b; (void)d; gtk_widget_hide(G.banner); }
static void on_discard(GtkWidget *b, gpointer d)
{
    char why[400];
    (void)b; (void)d;
    if (!confirm("Discard the damaged record?", "The record of the last memory test is damaged (cut off or does not match its profile), so it cannot be shown or resumed. "
                 "Discarding removes that file; nothing else changes.\n\nDiscard it?", "Discard")) return;
    if (mtest_record_discard(why, sizeof why)) snprintf(G.note, sizeof G.note, "%s", why);
    else { G.note[0] = 0; gtk_widget_hide(G.banner); G.have = 0; memset(&G.st, 0, sizeof G.st); }
    refresh();
}
static void on_guide(GtkWidget *b, gpointer d) { (void)b; (void)d; if (H.guide) H.guide(); }
void memtest_tab_copy(void)
{
    char *t = G.page ? report_text() : NULL;
    if (!t) return;
    if (H.copy_text) H.copy_text(t);   /* the window's own Copy: Options > Redact masking, kept after SRS quits */
    else {
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), t, -1);
        gtk_clipboard_store(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
    }
    g_free(G.copied);
    G.copied = t;
}
static void on_copy(GtkWidget *b, gpointer d) { (void)b; (void)d; memtest_tab_copy(); }
/* the text for the saved file: the window's own masking (Options > Redact). With no hook the text is masked anyway with SRS's own
   redaction - never saved unmasked - and the global srs_redact is put back as it was */
static char *save_masked(const char *t)
{
    int hook = H.redacted && !(testing() && getenv("SRS_TEST_MEMTEST_NOREDACTHOOK"));
    char *r;
    int prev;
    if (testing() && getenv("SRS_TEST_MEMTEST_MASKFAIL")) return NULL;   /* tests: the masking fails */
    if (hook) return H.redacted(t);
    prev = srs_redact;
    srs_redact = 1;
    r = srs_redact_text(t);
    srs_redact = prev;
    if (r) return r;
    /* srs_redact_text gives NULL both for "nothing to mask" and when it ran out of memory: tell them apart with a copy of our own;
       if even that fails the text is not saved (never saved unmasked on a doubt) */
    {
        void *probe = g_try_malloc(1);
        if (!probe) return NULL;
        g_free(probe);
    }
    return g_strdup(t);
}
static void on_save(GtkWidget *b, gpointer d)
{
    char path[1100];
    (void)b; (void)d;
    char *t, *r;
    if (!G.have || !(t = report_text())) return;
    r = save_masked(t);   /* the saved file follows Options > Redact, as Copy does (fails closed: see save_masked) */
    g_free(t);
    if (!r) snprintf(G.note, sizeof G.note, "Could not mask the report, so it was not saved.");
    else if (mtest_save_text(r, path, sizeof path) == 0) snprintf(G.saved, sizeof G.saved, "%s", path);
    else snprintf(G.note, sizeof G.note, "The report could not be saved (no ~/.cache/srs folder to write in).");
    free(r);
    status_update();
}

/* ---- the last run, when the tab opens ---- */
static void record_show(void)
{
    mtest_status st;
    mtest_profile *p = calloc(1, sizeof *p);
    int crashed = 0;
    memset(&st, 0, sizeof st);
    if (!p) return;
    if (!mtest_record_get(&st, p, &crashed)) { free(p); return; }
    G.st = st;
    G.have = 1;
    G.from_record = 1;
    if (G.have_pd) { mtp_free(G.pd); G.have_pd = 0; }
    if (p->nstep > 0) { *G.pd = *p; G.have_pd = 1; } else mtp_free(p);
    free(p);
    if (st.rec_kind == MT_REC_LIVE) {
        char t[500];
        snprintf(t, sizeof t, "A memory test is running in another SRS window. %s Stop it there first: one memory test at a time per PC.", st.status);
        banner_show(t, 0, 0);
    } else if (st.rec_kind == MT_REC_DAMAGED) { banner_show(st.status, 0, 1); G.have = 0; memset(&G.st, 0, sizeof G.st); }
    else if (st.rec_kind == MT_REC_FOREIGN) { banner_show(st.status, 0, 0); G.have = 0; memset(&G.st, 0, sizeof G.st); }
    else if (crashed) banner_show(st.status, 1, 0);   /* the controller's own words: the step, the cycle, the CPU caveat */
}

/* ---- the profile (i), the import sheet, Duplicate ---- */
static char *profile_sheet(const mtest_profile *p)
{
    char *b = malloc(65536);
    int cpus[MTEST_MAX_WORKERS], n = mtest_cpus_allowed(cpus, MTEST_MAX_WORKERS);
    if (!b) return NULL;
    mtp_summary(p, n > 0 ? n : 1, mtest_isa_name(mtest_resolve_isa(0, NULL, 0)), b, 65536);
    return b;
}
static GtkWidget *sheet_view(const char *text)
{
    GtkWidget *tv = gtk_text_view_new(), *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(tv), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), text ? text : "", -1);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(sw, 640, 360);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    g_object_set_data(G_OBJECT(sw), "view", tv);
    return sw;
}
static int user_save(const mtest_profile *p, char *path, size_t n)
{
    char dir[512], nm[160];
    char *txt = mtp_to_srs(p);
    FILE *f;
    int i, k;
    if (!txt) return -1;
    if (mtp_user_dir(dir, sizeof dir, 1)) { free(txt); return -1; }
    snprintf(nm, sizeof nm, "%s", p->name[0] ? p->name : "profile");
    for (i = 0; nm[i]; i++) if (!isalnum((unsigned char)nm[i]) && nm[i] != '-') nm[i] = '-';
    for (k = 0; k < 100; k++) {
        if (k) snprintf(path, n, "%s/%s-%d.srsmt", dir, nm, k + 1); else snprintf(path, n, "%s/%s.srsmt", dir, nm);
        if (access(path, F_OK) != 0) break;
    }
    if (!(f = fopen(path, "wx"))) { free(txt); return -1; }
    fputs(txt, f);
    i = fclose(f);
    free(txt);
    return i ? -1 : 0;
}
static void select_setting(const char *setting)
{
    int at = sel_find(setting);
    if (at < 0) return;
    G.cur = at;
    g_signal_handlers_block_by_func(G.combo, on_combo, NULL);
    gtk_combo_box_set_active(GTK_COMBO_BOX(G.combo), at);
    g_signal_handlers_unblock_by_func(G.combo, on_combo, NULL);
    sel_setting(&G.sel[at], G.set_profile, sizeof G.set_profile);
    pcur_reload();
    G.have = G.have && (G.mine || G.sth);
    refresh();
    precheck_now();
    settings_changed();
}
static void info_response(GtkDialog *d, gint r, gpointer u)
{
    char path[700];
    mtest_profile *p = u;
    if (r == 1 && p) {   /* Duplicate */
        if (user_save(p, path, sizeof path) == 0) {
            combo_fill(path, NULL);
            select_setting(path);
            snprintf(G.note, sizeof G.note, "Copied to %s. Edit that file to change it (or Open folder).", path);
        } else snprintf(G.note, sizeof G.note, "The profile could not be copied into ~/.config/srs/memtest/.");
        status_update();
        return;
    }
    if (r == 2) {   /* Open folder */
        char dir[512], *uri;
        if (!mtp_user_dir(dir, sizeof dir, 1) && !(testing() && getenv("SRS_TEST_MEMTEST_SCRIPT"))) {
            uri = g_filename_to_uri(dir, NULL, NULL);
            if (uri) { g_app_info_launch_default_for_uri(uri, NULL, NULL); g_free(uri); }
        }
        return;
    }
    (void)p;
    gtk_widget_destroy(GTK_WIDGET(d));
}
static void on_info_destroy(GtkWidget *w, gpointer u)
{
    mtest_profile *p = u;
    (void)w;
    if (p) { mtp_free(p); free(p); }
    G.dlg_open = 0;
}
static void on_info(GtkWidget *b, gpointer d)
{
    GtkWidget *top, *dlg, *sw;
    mtest_profile *p = calloc(1, sizeof *p);
    char why[300], *txt, title[260];
    int ok = 0;
    (void)b; (void)d;
    if (!p || !G.page || G.dlg_open) { free(p); return; }
    top = gtk_widget_get_toplevel(G.page);
    if ((G.mine || G.sth) && G.have_pd && G.pd->text) {   /* a run goes: its own profile (the copy it began with) */
        char *tx = strndup(G.pd->text, G.pd->textlen);
        ok = tx && !mtp_parse_srs(tx, G.pd->textlen, G.pd->source, p, why, sizeof why);
        free(tx);
        if (!ok) { memset(p, 0, sizeof *p); ok = G.have_pcur && G.cur >= 0 && !load_sel(&G.sel[G.cur], p, why, sizeof why); }
    } else ok = G.cur >= 0 && G.cur < G.nsel && G.sel[G.cur].kind < SK_OPEN_TM5 && !load_sel(&G.sel[G.cur], p, why, sizeof why);
    if (!ok) { free(p); return; }
    txt = profile_sheet(p);
    snprintf(title, sizeof title, "%s - steps", p->name[0] ? p->name : "Profile");
    /* MNEMONIC-MENU: memtest-profile */
    dlg = gtk_dialog_new_with_buttons(title, GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, GTK_DIALOG_DESTROY_WITH_PARENT, "Duplicate", 1, "Open folder", 2, "Close", GTK_RESPONSE_CLOSE, NULL);
    /* MNEMONIC-END */
    sw = sheet_view(txt);
    free(txt);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dlg))), sw, TRUE, TRUE, 0);
    g_signal_connect(dlg, "response", G_CALLBACK(info_response), p);
    g_signal_connect(dlg, "destroy", G_CALLBACK(on_info_destroy), p);
    G.dlg_open = 1;
    gtk_widget_show_all(dlg);
}

static void import_close(void)
{
    if (G.imp) { gtk_widget_destroy(G.imp); G.imp = NULL; }
    if (G.imp_p) { mtp_free(G.imp_p); free(G.imp_p); G.imp_p = NULL; }
    free(G.imp_text);
    G.imp_text = NULL;
}
static void import_save_as(const char *path)
{
    FILE *f;
    char *txt;
    if (!G.imp_p || !path || !*path) return;
    txt = mtp_to_srs(G.imp_p);
    if (!txt) return;
    if ((f = fopen(path, "wx"))) {
        fputs(txt, f);
        fclose(f);
        snprintf(G.note, sizeof G.note, "Saved as %s (an SRS profile; it is listed under your profiles when it is in ~/.config/srs/memtest/).", path);
    } else snprintf(G.note, sizeof G.note, "Could not save %s: %s", path, strerror(errno));
    free(txt);
    status_update();
}
static void import_use(void)
{
    char path[512];
    if (!G.imp_path[0]) return;
    snprintf(path, sizeof path, "%s", G.imp_path);
    G.nrecent = mtp_recent_push(G.recent, G.nrecent, NRECENT, path);
    G.dirty = 1;
    combo_fill(path, NULL);
    select_setting(path);
    import_close();
}
static void import_response(GtkDialog *d, gint r, gpointer u)
{
    (void)d; (void)u;
    if (r == 1) { import_use(); return; }
    if (r == 2) {   /* Save as SRS profile... */
        GtkWidget *fc = gtk_file_chooser_dialog_new("Save as SRS profile", GTK_WINDOW(G.imp), GTK_FILE_CHOOSER_ACTION_SAVE, "Cancel", GTK_RESPONSE_CANCEL, "Save", GTK_RESPONSE_ACCEPT, NULL);
        char dir[512], nm[200];
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
        if (!mtp_user_dir(dir, sizeof dir, 1)) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), dir);
        snprintf(nm, sizeof nm, "%s.srsmt", G.imp_p && G.imp_p->name[0] ? G.imp_p->name : "imported");
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), nm);
        if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
            char *f = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
            if (f) { import_save_as(f); g_free(f); }
        }
        gtk_widget_destroy(fc);
        return;
    }
    import_close();   /* Cancel */
}
/* the sheet for a TM5 .cfg (spec 6.4): how SRS reads each setting; [Use it] selects the file and remembers it */
static void import_open(const char *path)
{
    GtkWidget *top, *sw;
    char why[400];
    mtest_profile *p;
    if (!G.page) return;
    import_close();
    p = calloc(1, sizeof *p);
    if (!p) return;
    if (mtp_load(path, p, why, sizeof why)) {
        snprintf(G.note, sizeof G.note, "Cannot open %s: %s", path, why);
        free(p);
        status_update();
        return;
    }
    G.imp_p = p;
    snprintf(G.imp_path, sizeof G.imp_path, "%s", path);
    G.imp_text = profile_sheet(p);
    top = gtk_widget_get_toplevel(G.page);
    /* MNEMONIC-MENU: memtest-import */
    G.imp = gtk_dialog_new_with_buttons(p->kind == MTK_TM5 ? "Open TM5 profile" : "Open profile", GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, GTK_DIALOG_DESTROY_WITH_PARENT,
                                        "Use it", 1, "Save as SRS profile...", 2, "Cancel", GTK_RESPONSE_CANCEL, NULL);
    /* MNEMONIC-END */
    sw = sheet_view(G.imp_text);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(G.imp))), sw, TRUE, TRUE, 0);
    g_signal_connect(G.imp, "response", G_CALLBACK(import_response), NULL);
    g_signal_connect(G.imp, "destroy", G_CALLBACK(gtk_widget_destroyed), &G.imp);
    gtk_widget_show_all(G.imp);
}
static void open_file_dialog(int tm5)
{
    GtkWidget *top = gtk_widget_get_toplevel(G.page), *fc;
    GtkFileFilter *ff = gtk_file_filter_new();
    char *f = NULL;
    /* MNEMONIC-MENU: memtest-open */
    fc = gtk_file_chooser_dialog_new(tm5 ? "Open TM5 profile" : "Open SRS profile", GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, GTK_FILE_CHOOSER_ACTION_OPEN, "Cancel", GTK_RESPONSE_CANCEL,
                                     "Open", GTK_RESPONSE_ACCEPT, NULL);
    /* MNEMONIC-END */
    gtk_file_filter_set_name(ff, tm5 ? "TM5 profiles (*.cfg)" : "SRS profiles (*.srsmt)");
    gtk_file_filter_add_pattern(ff, tm5 ? "*.cfg" : "*.srsmt");
    gtk_file_filter_add_pattern(ff, tm5 ? "*.CFG" : "*.SRSMT");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) f = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!f) return;
    if (tm5) import_open(f);
    else {
        mtest_profile p;
        char why[300];
        if (mtp_load(f, &p, why, sizeof why)) { snprintf(G.note, sizeof G.note, "Cannot open %s: %s", f, why); status_update(); }
        else {
            mtp_free(&p);
            combo_fill(f, f);
            select_setting(f);
        }
    }
    g_free(f);
}
static void on_open(GtkWidget *b, gpointer d) { (void)b; (void)d; if (!G.mine && !G.sth) open_file_dialog(1); }
static void on_combo(GtkComboBox *c, gpointer d)
{
    int at = gtk_combo_box_get_active(c);
    (void)d;
    if (at < 0 || at >= G.nsel || G.building) return;
    if (G.sel[at].kind == SK_OPEN_TM5 || G.sel[at].kind == SK_OPEN_SRS) {
        int tm5 = G.sel[at].kind == SK_OPEN_TM5;
        g_signal_handlers_block_by_func(c, on_combo, NULL);
        gtk_combo_box_set_active(c, G.cur);   /* back to the profile in use until a file is chosen */
        g_signal_handlers_unblock_by_func(c, on_combo, NULL);
        open_file_dialog(tm5);
        return;
    }
    G.cur = at;
    sel_setting(&G.sel[at], G.set_profile, sizeof G.set_profile);
    pcur_reload();
    if (!G.mine && !G.sth) { G.have = 0; memset(&G.st, 0, sizeof G.st); G.from_record = 0; G.note[0] = 0; }
    refresh();
    precheck_now();
    settings_changed();
}
static void on_option(GtkWidget *w, gpointer d) { (void)w; (void)d; if (!G.building) precheck_now(); }
/* ---- tests ---- */
static FILE *g_tlog;
static char **g_ts;
static int g_tl;
static GtkWidget *first_label(GtkWidget *w)
{
    GList *l, *k;
    GtkWidget *r = NULL;
    if (!w) return NULL;
    if (GTK_IS_LABEL(w)) return w;
    if (!GTK_IS_CONTAINER(w)) return NULL;
    l = gtk_container_get_children(GTK_CONTAINER(w));
    for (k = l; k && !r; k = k->next) r = first_label(k->data);
    g_list_free(l);
    return r;
}
static GtkWidget *nb_page(GtkNotebook **nb)
{
    GtkWidget *w = G.page;
    while (w && gtk_widget_get_parent(w) && !GTK_IS_NOTEBOOK(gtk_widget_get_parent(w))) w = gtk_widget_get_parent(w);
    if (!w || !gtk_widget_get_parent(w)) return NULL;
    *nb = GTK_NOTEBOOK(gtk_widget_get_parent(w));
    return w;
}
static const char *tab_name(GtkNotebook *nb, GtkWidget *pg)
{
    GtkWidget *l = pg ? first_label(gtk_notebook_get_tab_label(nb, pg)) : NULL;
    return l ? gtk_label_get_text(GTK_LABEL(l)) : "?";
}
static const char *g_cs_page = "?";
static void count_starts(GtkWidget *w, gpointer d)
{
    int *n = d;
    if (GTK_IS_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w))) {
        const char *t = gtk_button_get_label(GTK_BUTTON(w));
        if (!strcmp(t, "_Run") || !strcmp(t, "S_tart")) {
            n[0]++;
            n[1] += gtk_widget_is_sensitive(w);
            if (gtk_widget_is_sensitive(w) && g_tlog) fprintf(g_tlog, "pressable: %s on %s\n", t, g_cs_page);
        }
    }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), count_starts, d);
}
static void find_tip(GtkWidget *w, gpointer d)
{
    char **out = d;
    if (*out) return;
    if (GTK_IS_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w)) && (!strcmp(gtk_button_get_label(GTK_BUTTON(w)), "_Run") || !strcmp(gtk_button_get_label(GTK_BUTTON(w)), "S_tart")) &&
        !gtk_widget_is_sensitive(w) && gtk_widget_get_tooltip_text(w)) { *out = gtk_widget_get_tooltip_text(w); return; }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), find_tip, d);
}
static void tdump(void)
{
    GtkNotebook *nb = NULL;
    GtkWidget *pg = nb_page(&nb), *top = gtk_widget_get_toplevel(G.page);
    GtkTextIter a, b;
    char *tx, *tip;
    int i, at, cnt[2] = { 0, 0 };
    fprintf(g_tlog, "tab: %s\n", pg ? tab_name(nb, pg) : "?");
    at = pg ? gtk_notebook_page_num(nb, pg) : -1;
    fprintf(g_tlog, "before: %s\n", at > 0 ? tab_name(nb, gtk_notebook_get_nth_page(nb, at - 1)) : "-");
    fprintf(g_tlog, "in view: %d\n", pg && gtk_notebook_get_current_page(nb) == at);
    fprintf(g_tlog, "boxes: Processor | Memory | Tests | Status\n");
    tx = g_strdelimit(g_strdup(gtk_label_get_text(GTK_LABEL(G.proc))), "\n", '|');
    fprintf(g_tlog, "processor: %s\n", tx);
    g_free(tx);
    tx = g_strdelimit(g_strdup(gtk_label_get_text(GTK_LABEL(G.mem))), "\n", '|');
    fprintf(g_tlog, "memory: %s\n", tx);
    g_free(tx);
    {
        char *t = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(G.combo));
        fprintf(g_tlog, "profile-choice: %s\n", t ? t : "-");
        g_free(t);
    }
    fprintf(g_tlog, "profile-list:");
    for (i = 0; i < G.nsel; i++) fprintf(g_tlog, "%s %s", i ? " ||" : "", G.sel[i].label);
    fprintf(g_tlog, "\n");
    fprintf(g_tlog, "setting: %s\n", G.set_profile[0] ? G.set_profile : "-");
    fprintf(g_tlog, "options: memory=%s cycles=%s cycles-value=%d stop-first=%d leave-one=%d expanded=%d\n", gtk_spin_button_get_value(GTK_SPIN_BUTTON(G.mem_spin)) > 0 ? gtk_entry_get_text(GTK_ENTRY(G.mem_spin)) : "Auto",
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.cyc_check)) ? "on" : "off", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(G.cyc_spin)),
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.stopfirst)), gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.leaveone)),
            gtk_expander_get_expanded(GTK_EXPANDER(G.opts)));
    fprintf(g_tlog, "buttons: start=%d stop=%d copy=%d save=%d combo=%d open=%d info=%d skip=%d\n", gtk_widget_is_sensitive(G.b_start), gtk_widget_is_sensitive(G.b_stop),
            gtk_widget_is_sensitive(G.b_copy), gtk_widget_is_sensitive(G.b_save), gtk_widget_is_sensitive(G.combo), gtk_widget_is_sensitive(G.b_open), gtk_widget_is_sensitive(G.b_info), gtk_widget_is_sensitive(G.b_skip));
    fprintf(g_tlog, "guide-row: %s\n", gtk_widget_get_parent(G.b_guide) == gtk_widget_get_parent(G.b_open) ? "top, next to Open TM5 profile" : "other");
    tip = gtk_widget_get_tooltip_text(G.b_start);
    fprintf(g_tlog, "start-tip: %s\n", tip ? tip : "-");
    g_free(tip);
    fprintf(g_tlog, "warnings: %d\n", G.nw);
    for (i = 0; i < G.nw; i++) fprintf(g_tlog, "warning %d: %s\n", i + 1, G.warn_txt[i]);
    fprintf(g_tlog, "cannot-start: %s\n", G.pre_why[0] ? G.pre_why : "-");
    fprintf(g_tlog, "banner: %s\n", gtk_widget_get_visible(G.banner) ? "shown" : "hidden");
    if (gtk_widget_get_visible(G.banner))
        fprintf(g_tlog, "banner-text: %s\nbanner-buttons: resume=%s start-over=%s dismiss=%s discard=%s\n", gtk_label_get_text(GTK_LABEL(G.ban_text)),
                gtk_widget_get_visible(G.b_resume) ? "shown" : "hidden", gtk_widget_get_visible(G.b_over) ? "shown" : "hidden",
                gtk_widget_get_visible(G.b_dismiss) ? "shown" : "hidden", gtk_widget_get_visible(G.b_discard) ? "shown" : "hidden");
    fprintf(g_tlog, "cells: %d\n", G.ncell);
    for (i = 0; i < G.ncell; i++) fprintf(g_tlog, "cell %d: num=%d test=%s state=%s errors=%lld\n", i, G.cell[i].num, tname(G.cell[i].test), ck_name[G.cell[i].ck], G.cell[i].errors);
    tx = g_strdelimit(g_strdup(gtk_label_get_text(GTK_LABEL(G.stat))), "\n", '|');
    fprintf(g_tlog, "status-box: %s\n", tx);
    g_free(tx);
    fprintf(g_tlog, "%s\n%s\n", gtk_label_get_text(GTK_LABEL(G.seq)), gtk_label_get_text(GTK_LABEL(G.now)));
    fprintf(g_tlog, "status: %s\n", gtk_label_get_text(GTK_LABEL(G.status)));
    fprintf(g_tlog, "running: mine=%d stopping=%d phase=%d hold=%.0f engine-pid=%d\n", G.mine, G.sth != NULL, G.have ? G.st.phase : -1, G.have ? G.st.hold_left_s : 0.0, mtest_engine_pid());
    gtk_text_buffer_get_bounds(G.logbuf, &a, &b);
    tx = gtk_text_buffer_get_text(G.logbuf, &a, &b, FALSE);
    {
        char **ls = g_strsplit(tx, "\n", -1);
        int n = 0;
        for (i = 0; ls[i]; i++) if (*ls[i]) n++;
        fprintf(g_tlog, "log: %d lines, %d error lines\n", n, G.log_nerr);
        for (i = 0; ls[i]; i++) if (*ls[i]) fprintf(g_tlog, "log %d: %s\n", i, ls[i]);
        g_strfreev(ls);
    }
    g_free(tx);
    fprintf(g_tlog, "verdict: %s\n", gtk_widget_get_visible(G.verdict) ? gtk_label_get_text(GTK_LABEL(G.verdict)) : "-");
    if (gtk_widget_get_visible(G.verdict))
        fprintf(g_tlog, "verdict-color: %s\n", G.verdict_color == C_GREEN ? "green" : G.verdict_color == C_ORANGE ? "orange" : G.verdict_color == C_RED ? "red" : "black");
    fprintf(g_tlog, "reasons: %s\n", gtk_widget_get_visible(G.reasons) ? gtk_label_get_text(GTK_LABEL(G.reasons)) : "-");
    fprintf(g_tlog, "hints: %s\n", gtk_widget_get_visible(G.hints) ? gtk_label_get_text(GTK_LABEL(G.hints)) : "-");
    fprintf(g_tlog, "details: %s\n", gtk_expander_get_expanded(GTK_EXPANDER(G.det)) ? "open" : "closed");
    {
        int n = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(G.estore), NULL);
        GtkTreeIter it;
        unsigned long long mx = 0;
        int dark = -1, nz = 0;
        fprintf(g_tlog, "error-table: %d rows; columns:", n);
        for (i = 0; i < EC_COUNT; i++) fprintf(g_tlog, " [%s]", gtk_tree_view_column_get_title(gtk_tree_view_get_column(GTK_TREE_VIEW(G.errv), i)));
        fprintf(g_tlog, "\n");
        for (i = 0; i < n && i < 3 && gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(G.estore), &it, NULL, i); i++) {
            int c;
            fprintf(g_tlog, "error %d:", i);
            for (c = 0; c < EC_COUNT; c++) {
                char *v = NULL;
                gtk_tree_model_get(GTK_TREE_MODEL(G.estore), &it, c, &v, -1);
                fprintf(g_tlog, "%s %s", c ? " |" : "", v ? v : "");
                g_free(v);
            }
            fprintf(g_tlog, "\n");
        }
        for (i = 0; i < 64; i++) { if (G.have && G.st.bit[i] > mx) { mx = G.st.bit[i]; dark = i; } if (G.have && G.st.bit[i]) nz++; }
        fprintf(g_tlog, "bit-chart: cells=64 darkest=%d (%llu) lanes-with-errors=%d\n", dark, mx, nz);
    }
    tx = g_strdelimit(g_strdup(gtk_label_get_text(GTK_LABEL(G.cyc))), "\n", '|');
    fprintf(g_tlog, "per-cycle: %s\n", tx);
    g_free(tx);
    tx = g_strdelimit(g_strdup(gtk_label_get_text(GTK_LABEL(G.mce))), "\n", '|');
    fprintf(g_tlog, "mce: %s\n", tx);
    g_free(tx);
    fprintf(g_tlog, "edac: %s\n", gtk_label_get_text(GTK_LABEL(G.edac)));
    tx = g_strdelimit(g_strdup(gtk_label_get_text(GTK_LABEL(G.map))), "\n", '|');
    fprintf(g_tlog, "mapping: %s\n", tx);
    g_free(tx);
    fprintf(g_tlog, "srs-redact: %d\n", srs_redact);
    fprintf(g_tlog, "import-sheet: %s\n", G.imp ? "open" : "none");
    for (i = 0; nb && i < gtk_notebook_get_n_pages(nb); i++)
        if (gtk_notebook_get_nth_page(nb, i) != pg) { g_cs_page = tab_name(nb, gtk_notebook_get_nth_page(nb, i)); count_starts(gtk_notebook_get_nth_page(nb, i), cnt); }
    fprintf(g_tlog, "others: %d start buttons, %d can be pressed\n", cnt[0], cnt[1]);
    tip = NULL;
    for (i = 0; nb && i < gtk_notebook_get_n_pages(nb) && !tip; i++)
        if (gtk_notebook_get_nth_page(nb, i) != pg) find_tip(gtk_notebook_get_nth_page(nb, i), &tip);
    fprintf(g_tlog, "others-tip: %s\n", tip ? tip : "-");
    g_free(tip);
    fprintf(g_tlog, "copied: %zu bytes%s\n", G.copied ? strlen(G.copied) : (size_t)0, G.copied && strstr(G.copied, "Verdict") ? " (with the verdict)" : "");
    if (G.copied) {
        char *c = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
        fprintf(g_tlog, "clipboard: %zu bytes%s\n", c ? strlen(c) : (size_t)0, c && strstr(c, "Memory Test") && strstr(c, "Verdict") ? " (the Memory Test report)" : "");
        g_free(c);
    }
    if (GTK_IS_WINDOW(top)) {
        int w = 0, h = 0, mn = 0, nat = 0;
        gtk_window_get_size(GTK_WINDOW(top), &w, &h);
        gtk_widget_get_preferred_width(top, &mn, &nat);
        fprintf(g_tlog, "window width: %d (smallest %d, natural %d)\n", w, mn, nat);
        gtk_widget_get_preferred_width(G.page, &mn, &nat);
        fprintf(g_tlog, "tab width: smallest %d, natural %d\n", mn, nat);
    }
    fprintf(g_tlog, "end dump\n");
}
static gboolean script_tick(gpointer d)
{
    char *l, cmd[32] = "", a1[300] = "", a2[200] = "";
    static int tries;
    static gint64 until;
    (void)d;
    if (!(l = g_ts[g_tl])) { fprintf(g_tlog, "script: end\n"); fflush(g_tlog); memtest_tab_shutdown(); exit(0); }
    g_tl++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%31s %299s %199s", cmd, a1, a2);
    if (!strcmp(cmd, "pause")) {
        if (!until) until = g_get_monotonic_time() + (gint64)atoi(a1) * 1000;
        if (g_get_monotonic_time() < until) { g_tl--; return G_SOURCE_CONTINUE; }
        until = 0;
        return G_SOURCE_CONTINUE;
    }
    if (!strcmp(cmd, "wait-running") || !strcmp(cmd, "wait-idle") || !strcmp(cmd, "wait-hold") || !strcmp(cmd, "wait-step") || !strcmp(cmd, "wait-late")) {   /* at most a1 (a2) seconds */
        int secs = atoi(!strcmp(cmd, "wait-step") ? a2 : a1), done;
        if (!strcmp(cmd, "wait-running")) done = G.mine && !G.sth && G.have && G.st.phase >= 1;
        else if (!strcmp(cmd, "wait-idle")) done = !G.mine && !G.sth;
        else if (!strcmp(cmd, "wait-hold")) done = G.mine && G.have && G.st.hold_left_s > 0;
        else if (!strcmp(cmd, "wait-late")) done = G.mine && !G.sth && G.have && G.st.phase == 2;
        else done = G.mine && G.have && atoi(a1) >= 0 && atoi(a1) < G.st.nrows && G.st.row[atoi(a1)].state == MTR_RUN;
        if (!done && tries++ < secs * 5) { g_tl--; return G_SOURCE_CONTINUE; }
        fprintf(g_tlog, "%s: %s after %.1f s\n", l, done ? "yes" : "NO (timed out)", tries / 5.0);
        tries = 0;
        fflush(g_tlog);
        return G_SOURCE_CONTINUE;
    }
    fprintf(g_tlog, "> %s\n", l);
    if (!G.page && strcmp(cmd, "quit")) fprintf(g_tlog, "%s: the tab is gone\n", cmd);
    else if (!strcmp(cmd, "dump")) tdump();
    else if (!strcmp(cmd, "press")) {
        static const char *const nm[] = { "start", "stop", "copy", "save", "resume", "start-over", "dismiss", "discard", "info", "open", "skip" };
        GtkWidget *bt[] = { G.b_start, G.b_stop, G.b_copy, G.b_save, G.b_resume, G.b_over, G.b_dismiss, G.b_discard, G.b_info, G.b_open, G.b_skip };
        size_t i;
        for (i = 0; i < sizeof nm / sizeof nm[0] && strcmp(nm[i], a1); i++) ;
        if (!strcmp(a1, "guide")) { gtk_button_clicked(GTK_BUTTON(G.b_guide)); fprintf(g_tlog, "press guide: pressed\n"); }
        else if (i == sizeof nm / sizeof nm[0]) fprintf(g_tlog, "press: no button %s\n", a1);
        else if (!gtk_widget_is_visible(bt[i])) fprintf(g_tlog, "press %s: hidden\n", a1);
        else if (!gtk_widget_is_sensitive(bt[i])) fprintf(g_tlog, "press %s: greyed\n", a1);
        else {
            gtk_button_clicked(GTK_BUTTON(bt[i]));
            fprintf(g_tlog, "press %s: pressed\n", a1);
            if (!strcmp(a1, "stop")) fprintf(g_tlog, "after stop: %s\n", gtk_label_get_text(GTK_LABEL(G.status)));
        }
    } else if (!strcmp(cmd, "force-start")) { do_start(0, 1); fprintf(g_tlog, "force-start: done\n"); }
    else if (!strcmp(cmd, "set-redact")) { srs_redact = atoi(a1); fprintf(g_tlog, "set-redact: %d\n", srs_redact); }
    else if (!strcmp(cmd, "force-over")) { do_start(2, 1); fprintf(g_tlog, "force-over: done\n"); }
    else if (!strcmp(cmd, "select")) {
        int i, hit = -1;
        const char *what = strstr(l, " ") ? strstr(l, " ") + 1 : "";
        for (i = 0; i < G.nsel && hit < 0; i++) if (strstr(G.sel[i].label, what)) hit = i;
        if (hit < 0 || G.sel[hit].kind >= SK_OPEN_TM5) fprintf(g_tlog, "select: no profile '%s'\n", what);
        else { gtk_combo_box_set_active(GTK_COMBO_BOX(G.combo), hit); fprintf(g_tlog, "select: %s\n", G.sel[hit].label); }
    } else if (!strcmp(cmd, "opt")) {
        if (!strcmp(a1, "memory")) gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.mem_spin), atof(a2));
        else if (!strcmp(a1, "cycles")) { gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(G.cyc_check), TRUE); gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.cyc_spin), atof(a2)); }
        else if (!strcmp(a1, "cycles-off")) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(G.cyc_check), FALSE);
        else if (!strcmp(a1, "stop-first")) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(G.stopfirst), !strcmp(a2, "on"));
        else if (!strcmp(a1, "leave-one")) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(G.leaveone), !strcmp(a2, "on"));
        else fprintf(g_tlog, "opt: unknown %s\n", a1);
    } else if (!strcmp(cmd, "details")) gtk_expander_set_expanded(GTK_EXPANDER(G.det), !strcmp(a1, "open"));
    else if (!strcmp(cmd, "options")) gtk_expander_set_expanded(GTK_EXPANDER(G.opts), !strcmp(a1, "open"));
    else if (!strcmp(cmd, "import")) { import_open(a1); fprintf(g_tlog, "import: %s\n", G.imp ? "sheet open" : "not opened"); }
    else if (!strcmp(cmd, "import-text")) {
        if (!G.imp_text) fprintf(g_tlog, "import-text: no sheet\n");
        else fprintf(g_tlog, "import-text:\n%s\nimport-text end\n", G.imp_text);
    } else if (!strcmp(cmd, "import-press")) {
        if (!G.imp) fprintf(g_tlog, "import-press: no sheet\n");
        else if (!strcmp(a1, "use")) { import_use(); fprintf(g_tlog, "import-press use: done\n"); }
        else { import_close(); fprintf(g_tlog, "import-press %s: closed\n", a1); }
    } else if (!strcmp(cmd, "import-save")) { import_save_as(a1); fprintf(g_tlog, "import-save: %s\n", G.note); }
    else if (!strcmp(cmd, "info-text")) {   /* (i) for the profile shown */
        char *tx = G.have_pcur ? profile_sheet(G.pcur) : NULL;
        fprintf(g_tlog, "info-text:\n%s\ninfo-text end\n", tx ? tx : "(none)");
        free(tx);
    } else if (!strcmp(cmd, "tip")) {
        int i = atoi(a1);
        fprintf(g_tlog, "tip %d: %s\n", i, i >= 0 && i < G.ncell ? G.cell[i].tip : "(no such cell)");
    } else if (!strcmp(cmd, "menu-copy")) {
        g_free(G.copied);
        G.copied = NULL;
        fprintf(g_tlog, "menu-copy: %s\n", H.menu_copy && H.menu_copy() ? "activated" : "no Copy This Tab entry");
    } else if (!strcmp(cmd, "close-window")) {
        GtkWidget *top = gtk_widget_get_toplevel(G.page);
        fprintf(g_tlog, "close-window: sent\n");
        fflush(g_tlog);
        if (GTK_IS_WINDOW(top) && gtk_widget_get_window(top)) {
            GdkEvent *ev = gdk_event_new(GDK_DELETE);
            ev->any.window = g_object_ref(gtk_widget_get_window(top));
            ev->any.send_event = TRUE;
            gtk_main_do_event(ev);
            gdk_event_free(ev);
        }
        return G_SOURCE_CONTINUE;
    } else if (!strcmp(cmd, "quit")) { fprintf(g_tlog, "script: quit\n"); fflush(g_tlog); memtest_tab_shutdown(); exit(0); }
    else fprintf(g_tlog, "script: unknown command %s\n", cmd);
    fflush(g_tlog);
    return G_SOURCE_CONTINUE;
}
static void script_start(void)
{
    const char *s = getenv("SRS_TEST_MEMTEST_SCRIPT"), *lg = getenv("SRS_TEST_MEMTEST_LOG");
    char *txt = NULL;
    if (g_ts || !s || !lg || !testing()) return;
    if (!g_file_get_contents(s, &txt, NULL, NULL) || !(g_tlog = fopen(lg, "w"))) { g_free(txt); return; }
    g_ts = g_strsplit(txt, "\n", -1);
    g_free(txt);
    g_timeout_add(200, script_tick, NULL);
}
/* SRS_TEST_MEMTEST_AUTOSTART=1: no question - only on a made-up PC and a made-up size */
static gboolean autostart(gpointer d)
{
    const char *root = getenv("SRS_TEST_SYSFS_ROOT"), *mb = getenv("SRS_TEST_MEMTEST_MB"), *pf = getenv("SRS_TEST_MEMTEST_PROFILE");
    (void)d;
    if (!G.page || !testing() || !mb || atoi(mb) < 16 || atoi(mb) > 64 || !root || !*root || !strcmp(root, "/")) return G_SOURCE_REMOVE;
    if (pf && *pf) {
        if (sel_find(pf) < 0) { combo_fill(pf, pf); }
        select_setting(pf);
    }
    do_start(0, 0);
    return G_SOURCE_REMOVE;
}

/* ---- the tab ---- */
static void on_page_map(GtkWidget *w, gpointer d)
{
    (void)d;
    if (w != G.page || G.mine || G.sth) return;
    sens();
    precheck_now();
}
static void on_page_destroy(GtkWidget *w, gpointer d)
{
    (void)d;
    if (w != G.page) return;
    if (G.timer) g_source_remove(G.timer);
    G.timer = 0;
    G.page = NULL;
    import_close();
    if (G.estore) g_object_unref(G.estore);
    G.estore = NULL;
    /* the widgets go with the page: the controller side (stop_done, memtest_tab_shutdown) must never touch them again */
    G.logbuf = NULL; G.logv = NULL; G.cells = NULL; G.cells_sw = NULL; G.bits = NULL; G.errv = NULL; G.combo = NULL;
    G.proc = G.mem = G.seq = G.now = G.stat = G.status = G.verdict = G.reasons = G.hints = G.cyc = G.mce = G.edac = G.map = NULL;
    G.b_start = G.b_stop = G.b_skip = G.b_copy = G.b_save = G.b_guide = G.b_info = G.b_open = G.opts = G.det = NULL;
    memtest_tab_stop();   /* closing the tab ends its run, as Stop does */
}
static GtkWidget *frame_with(const char *title, GtkWidget *inner)
{
    GtkWidget *f = gtk_frame_new(title);
    gtk_widget_set_margin_start(inner, 6);
    gtk_widget_set_margin_end(inner, 6);
    gtk_widget_set_margin_top(inner, 4);
    gtk_widget_set_margin_bottom(inner, 4);
    gtk_container_add(GTK_CONTAINER(f), inner);
    return f;
}

GtkWidget *memtest_tab_build(void)
{
    GtkWidget *page, *ctl, *sc, *row, *hb, *grid, *sw, *dbox, *tv, *brow;
    ct_core all[CT_MAX_CORES];
    int i;
    if (G.page && G.timer) { g_source_remove(G.timer); G.timer = 0; }
    if (G.estore) { g_object_unref(G.estore); G.estore = NULL; }
    if (!G.pcur) { G.pcur = calloc(1, sizeof *G.pcur); G.pd = calloc(1, sizeof *G.pd); }
    G.ncores = ct_cores(all, CT_MAX_CORES);
    G.nthr = 0;
    for (i = 0; i < G.ncores; i++) G.nthr += all[i].ncpu;
    G.shown_errs = 0;
    page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(page), 4);
    G.page = page;
    ctl = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);   /* the controls scroll sideways in a narrow window instead of widening it */

    /* MNEMONIC-MENU: memory-test, benchmarks-page (the page's launchers and SRS Burner share the window and take every letter
       of these buttons' names: they have no Alt+letter rather than one that would only move the focus) */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), lbl("Profile", NULL), FALSE, FALSE, 0);
    G.combo = gtk_combo_box_text_new();
    {
        GList *cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(G.combo));
        if (cells) g_object_set(cells->data, "ellipsize", PANGO_ELLIPSIZE_END, "width-chars", 28, NULL);
        g_list_free(cells);
    }
    gtk_widget_set_tooltip_text(G.combo, "The test to run: SRS's built-in profiles, your own .srsmt files, recent TestMem5 files, or open a file. "
                                         "A change takes effect at once while idle; it is greyed while a test runs.");
    gtk_box_pack_start(GTK_BOX(row), G.combo, FALSE, FALSE, 0);
    G.b_info = btn("(i)", "Show the profile's steps (and, for a TestMem5 file, how SRS reads each setting); Duplicate makes an editable copy", G_CALLBACK(on_info));
    G.b_open = btn("Open TM5 profile...", "Read a TestMem5 .cfg file: a sheet shows how SRS maps it before you use it", G_CALLBACK(on_open));
    G.b_start = btn("Start", NULL, G_CALLBACK(on_start));
    G.b_stop = btn("Stop", "Stop the test: the results so far are kept (the step being tested shows as stopped)", G_CALLBACK(on_stop));
    G.b_guide = btn("Guide", "Open the user guide at Memory Test (F1)", G_CALLBACK(on_guide));
    gtk_box_pack_start(GTK_BOX(row), G.b_info, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_open, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_guide, FALSE, FALSE, 0);   /* the top row, next to Open TM5 profile (owner, 2026-12-07: easier to find) */
    G.b_skip = btn("Skip the wait", "After the last step SRS waits up to min(check interval, 5 min) for errors the kernel reports late; this ends the wait now. "
                   "The result is then orange at best (late-error wait skipped: errors the kernel logs later are not counted)", G_CALLBACK(on_skip));
    gtk_box_pack_end(GTK_BOX(row), G.b_skip, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(row), G.b_stop, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(row), G.b_start, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctl), row, FALSE, FALSE, 0);

    G.opts = gtk_expander_new("More options");
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), lbl("Memory to test, GB (0 = Auto):", NULL), FALSE, FALSE, 0);
    G.mem_spin = gtk_spin_button_new_with_range(0, 4096, 0.5);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(G.mem_spin), 1);
    g_signal_connect(G.mem_spin, "value-changed", G_CALLBACK(on_option), NULL);
    gtk_widget_set_tooltip_text(G.mem_spin, "0 = Auto: the free memory minus a margin for the desktop. A figure above that asks for your OK (the desktop may freeze).");
    gtk_box_pack_start(GTK_BOX(row), G.mem_spin, FALSE, FALSE, 0);
    G.cyc_check = gtk_check_button_new_with_label("Cycles:");
    gtk_widget_set_tooltip_text(G.cyc_check, "Run this many cycles instead of the profile's own number (0 = until you press Stop)");
    g_signal_connect(G.cyc_check, "toggled", G_CALLBACK(on_option), NULL);
    gtk_box_pack_start(GTK_BOX(row), G.cyc_check, FALSE, FALSE, 0);
    G.cyc_spin = gtk_spin_button_new_with_range(0, 9999, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.cyc_spin), 1);
    g_signal_connect(G.cyc_spin, "value-changed", G_CALLBACK(on_option), NULL);
    gtk_box_pack_start(GTK_BOX(row), G.cyc_spin, FALSE, FALSE, 0);
    G.stopfirst = gtk_check_button_new_with_label("Stop at first error");
    gtk_widget_set_tooltip_text(G.stopfirst, "End the test as soon as one wrong value is found (off: the test goes on and counts them all)");
    g_signal_connect(G.stopfirst, "toggled", G_CALLBACK(on_option), NULL);
    gtk_box_pack_start(GTK_BOX(row), G.stopfirst, FALSE, FALSE, 0);
    G.leaveone = gtk_check_button_new_with_label("Leave one thread for the desktop");
    gtk_widget_set_tooltip_text(G.leaveone, "Use one worker fewer, so the desktop stays more responsive");
    g_signal_connect(G.leaveone, "toggled", G_CALLBACK(on_option), NULL);
    gtk_box_pack_start(GTK_BOX(row), G.leaveone, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(G.opts), row);
    gtk_box_pack_start(GTK_BOX(ctl), G.opts, FALSE, FALSE, 0);

    G.warn = lbl("", NULL);
    gtk_label_set_line_wrap(GTK_LABEL(G.warn), TRUE);
    gtk_label_set_width_chars(GTK_LABEL(G.warn), 30);
    gtk_label_set_max_width_chars(GTK_LABEL(G.warn), 160);
    gtk_widget_set_no_show_all(G.warn, TRUE);
    gtk_box_pack_start(GTK_BOX(ctl), G.warn, FALSE, FALSE, 0);

    sc = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sc), TRUE);
    gtk_container_add(GTK_CONTAINER(sc), ctl);
    gtk_box_pack_start(GTK_BOX(page), sc, FALSE, FALSE, 0);
    g_object_set_data(G_OBJECT(page), "srs-controls", ctl);

    /* the last run ended in a crash (or SRS ended without Stop), or the record is damaged / foreign / live */
    G.banner = gtk_frame_new(NULL);
    hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(hb), 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_image_new_from_icon_name("dialog-warning-symbolic", GTK_ICON_SIZE_LARGE_TOOLBAR), FALSE, FALSE, 0);
    G.ban_text = wrap_lbl("", NULL, 30);
    gtk_box_pack_start(GTK_BOX(hb), G.ban_text, TRUE, TRUE, 0);
    G.b_resume = btn("Resume", "Go on with that run: the steps it finished keep their results (asks first)", G_CALLBACK(on_resume));
    G.b_over = btn("Start over", "Forget that run and start a new one with the profile above (asks first)", G_CALLBACK(on_over));
    G.b_discard = btn("Discard", "Remove the damaged record (asks first); nothing else changes", G_CALLBACK(on_discard));
    G.b_dismiss = btn("Dismiss", "Hide this message (it comes back the next time the tab opens, until a new run starts)", G_CALLBACK(on_dismiss));
    for (i = 0; i < 4; i++) {
        GtkWidget *b = i == 0 ? G.b_resume : i == 1 ? G.b_over : i == 2 ? G.b_discard : G.b_dismiss;
        gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
        gtk_box_pack_start(GTK_BOX(hb), b, FALSE, FALSE, 0);
    }
    gtk_container_add(GTK_CONTAINER(G.banner), hb);
    gtk_widget_show_all(hb);
    gtk_widget_set_no_show_all(G.banner, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.banner, FALSE, FALSE, 0);

    /* the four boxes */
    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), FALSE);
    G.proc = wrap_lbl("", NULL, 24);
    G.mem = wrap_lbl("", NULL, 24);
    gtk_widget_set_hexpand(G.mem, TRUE);
    gtk_grid_attach(GTK_GRID(grid), frame_with("Processor", G.proc), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), frame_with("Memory", G.mem), 1, 0, 1, 1);
    {
        GtkWidget *tb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        G.cells = gtk_drawing_area_new();
        gtk_widget_set_size_request(G.cells, 200, 60);
        gtk_widget_set_has_tooltip(G.cells, TRUE);
        g_signal_connect(G.cells, "draw", G_CALLBACK(cells_draw), NULL);
        g_signal_connect(G.cells, "size-allocate", G_CALLBACK(cells_size), NULL);
        g_signal_connect(G.cells, "query-tooltip", G_CALLBACK(cells_tip), NULL);
        sw = gtk_scrolled_window_new(NULL, NULL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), 66);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sw), 150);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sw), TRUE);
        gtk_container_add(GTK_CONTAINER(sw), G.cells);
        G.cells_sw = sw;
        gtk_box_pack_start(GTK_BOX(tb), sw, FALSE, FALSE, 0);
        G.seq = wrap_lbl("Sequence: -", NULL, 24);
        G.now = wrap_lbl("Now: -", NULL, 24);
        gtk_box_pack_start(GTK_BOX(tb), G.seq, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(tb), G.now, FALSE, FALSE, 0);
        gtk_widget_set_hexpand(tb, TRUE);
        gtk_grid_attach(GTK_GRID(grid), frame_with("Tests", tb), 0, 1, 1, 1);
    }
    G.stat = wrap_lbl("", NULL, 24);
    gtk_grid_attach(GTK_GRID(grid), frame_with("Status", G.stat), 1, 1, 1, 1);
    gtk_box_pack_start(GTK_BOX(page), grid, FALSE, FALSE, 0);

    /* the log */
    G.logv = gtk_text_view_new();
    G.logbuf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(G.logv));
    gtk_text_buffer_create_tag(G.logbuf, "err", "foreground", col_red, "weight", PANGO_WEIGHT_BOLD, NULL);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(G.logv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(G.logv), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(G.logv), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(G.logv), GTK_WRAP_WORD_CHAR);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), 90);
    gtk_container_add(GTK_CONTAINER(sw), G.logv);
    gtk_box_pack_start(GTK_BOX(page), frame_with("Log", sw), TRUE, TRUE, 0);

    /* Details */
    G.det = gtk_expander_new("Details");
    dbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    G.estore = gtk_list_store_new(EC_COUNT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                  G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(G.estore));
    for (i = 0; i < EC_COUNT; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(ecol[i], r, "text", i, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    }
    G.errv = tv;
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), 110);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_box_pack_start(GTK_BOX(dbox), lbl("Errors (the first 4096 are listed; the rest are counted)", "dim-label"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(dbox), sw, TRUE, TRUE, 0);
    G.cyc = wrap_lbl("", NULL, 30);
    gtk_box_pack_start(GTK_BOX(dbox), G.cyc, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(dbox), lbl("Bit lanes (64 cells; darker = more errors on that bit of the 64-bit word, a lane as the CPU sees it, not a chip)", "dim-label"), FALSE, FALSE, 0);
    G.bits = gtk_drawing_area_new();
    gtk_widget_set_size_request(G.bits, 16 * 26 + 8, 4 * 26 + 8);
    gtk_widget_set_halign(G.bits, GTK_ALIGN_START);
    gtk_widget_set_has_tooltip(G.bits, TRUE);
    g_signal_connect(G.bits, "draw", G_CALLBACK(bits_draw), NULL);
    g_signal_connect(G.bits, "query-tooltip", G_CALLBACK(bits_tip), NULL);
    gtk_box_pack_start(GTK_BOX(dbox), G.bits, FALSE, FALSE, 0);
    G.mce = wrap_lbl("", NULL, 30);
    G.edac = wrap_lbl("", NULL, 30);
    G.map = wrap_lbl("", NULL, 30);
    gtk_box_pack_start(GTK_BOX(dbox), G.mce, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(dbox), G.edac, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(dbox), G.map, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(G.det), dbox);
    gtk_box_pack_start(GTK_BOX(page), G.det, FALSE, FALSE, 0);

    /* the status line, the verdict and the reasons, then the bottom row */
    G.status = wrap_lbl("", NULL, 30);
    gtk_box_pack_start(GTK_BOX(page), G.status, FALSE, FALSE, 0);
    G.reasons = wrap_lbl("", NULL, 30);
    gtk_widget_set_no_show_all(G.reasons, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.reasons, FALSE, FALSE, 0);
    G.hints = wrap_lbl("", NULL, 30);
    gtk_widget_set_no_show_all(G.hints, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.hints, FALSE, FALSE, 0);
    brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    G.b_copy = btn("Copy report", "Copy the report as text (with Options > Redact masking)", G_CALLBACK(on_copy));
    G.b_save = btn("Save report", "Save the report to ~/.cache/srs/memtest-DATE-TIME.txt", G_CALLBACK(on_save));
    gtk_box_pack_start(GTK_BOX(brow), G.b_copy, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(brow), G.b_save, FALSE, FALSE, 0);
    G.verdict = wrap_lbl("", NULL, 30);   /* the whole verdict sentence, wrapped, on its own full-width row (never cut off) */
    gtk_label_set_selectable(GTK_LABEL(G.verdict), TRUE);
    gtk_widget_set_no_show_all(G.verdict, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.verdict, FALSE, FALSE, 0);
    /* MNEMONIC-END */
    gtk_box_pack_start(GTK_BOX(page), brow, FALSE, FALSE, 0);
    G.grey_note = NULL;

    g_signal_connect(page, "destroy", G_CALLBACK(on_page_destroy), NULL);
    g_signal_connect(G.combo, "changed", G_CALLBACK(on_combo), NULL);
    G.building = 1;
    combo_fill(G.set_profile, NULL);
    G.building = 0;
    G.cur = gtk_combo_box_get_active(GTK_COMBO_BOX(G.combo));
    if (G.cur >= 0) sel_setting(&G.sel[G.cur], G.set_profile, sizeof G.set_profile);
    pcur_reload();
    if (!mtest_available()) {   /* i686 and aarch64: the tab is there but greyed */
        lbl_set(G.status, "Memory Test needs an x86-64 CPU");
        gtk_widget_set_sensitive(G.b_start, FALSE);
    }
    if (!G.mine && !G.sth) record_show();
    g_signal_connect(page, "map", G_CALLBACK(on_page_map), NULL);
    refresh();
    precheck_now();
    if (!mtest_available()) { lbl_set(G.status, "Memory Test needs an x86-64 CPU"); gtk_widget_set_sensitive(page, FALSE); }
    G.timer = g_timeout_add(500, tick, NULL);
    if (testing()) {
        static int auto_done;
        script_start();
        if (!auto_done && getenv("SRS_TEST_MEMTEST_AUTOSTART") && !strcmp(getenv("SRS_TEST_MEMTEST_AUTOSTART"), "1")) {
            auto_done = 1;
            g_timeout_add(800, autostart, NULL);
        }
    }
    return page;
}
