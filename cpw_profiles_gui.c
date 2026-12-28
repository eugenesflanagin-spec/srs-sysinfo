/* cpw_profiles_gui.c - the CPU Tuning window's Profiles page, chain D's controls (SRS 4.0 "CPU writes", Task 15); see cpw_gui.h.
 *
 * Packed into chain C's Profiles tab under C's "Values in effect now" list (C's "Saved profiles arrive with CPU writes." line is
 * hidden by ctw_ro_hide, M9). The saved CPU profiles (cpu_profile.h, ~/.config/srs/cpu-profiles/NAME.srscpu) in a list, and:
 *
 *   Save current... / Save BIOS values...   the values now, or the start values (the open session's; with no live change in effect, the
 *                                            values now), as a new profile (cpw_prof_from_values: a positive start CO is saved as "not set",
 *                                            with the note, L2). Only files are written.
 *   Show / compare                           the command line's table (cpw_prof_compare_text: Setting | Profile | BIOS | Now) and the steps
 *                                            in the order Apply runs them (cpw_prof_plan, safe steps first). Nothing is sent.
 *   Apply                                    the comparison and the steps first, then cpw_apply_profile (cpw_gui.c's worker: the same
 *                                            questions as a manual Apply, then one step at a time, stopping at the first refusal or safety
 *                                            stop and naming the step). Greyed, with the reason, for a profile that does not fit: another
 *                                            CPU, a value outside the service's bounds (Tctl only lower than its start value), a kind that
 *                                            cannot be changed now (the other pages' gates, cpw_gate_why).
 *   Rename... / Delete...                    the file only.
 *   Load into the tables                     fills the Limits and Curve Optimizer tabs' Set to cells; sends nothing.
 *
 * Nothing here is ever applied at start-up: there is no autostart, unit or boot path for a profile (Q4a, R-15).
 * All reads here are of the view (cpw_view_get) and the other pages' cells: no ctune_* request runs on the GTK thread.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpw_gui.h"
#include "cpu_agree.h"
#include "cpu_pm.h"
#include "cpu_tuning_gui.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define STARTUP_WORDS "Profiles are applied only when you press Apply. Nothing is applied at start-up; to have these values at every start, type them into the BIOS."
#define PLAN_MAX CPW_PLAN_MAX

enum { COL_NAME, COL_FITS, COL_SAVED, NCOL };

static struct {
    GtkWidget *page, *view, *b_save_cur, *b_save_bios, *b_cmp, *b_apply, *b_ren, *b_del, *b_load, *reason, *info, *note, *cmp, *cmp_sw;
    GtkListStore *store;
    cpw_profile *list; int n, broken;
    char list_why[300];
    char sel[64];
    int dir_have; long long dir_ns;     /* the folder as last read (mtime in ns; dir_have 0 = no folder) */
    int cpu_seen;                       /* the CPU was identified when the list was filled */
    char note_t[1200]; int note_red;
    char cmp_t[9000];
    int filling;
} G;

static const cpw_view *VV(void) { return cpw_view_get(); }

static GtkWidget *lab(const char *t, int dim)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (dim) gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim-label");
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
static void page_note(int red, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void page_note(int red, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(G.note_t, sizeof G.note_t, fmt, ap);
    va_end(ap);
    G.note_red = red;
    cpwp_refresh();
}

/* ================================================================ the values (the view and the other pages' cells; never a request) */
/* start = the BIOS values (the open session's start values; with no session, the values now: no live change is in effect), now = the
   values in effect now (what this window's session set, else the start value) */
static void vals_get(ctune_values *st, ctune_values *nw)
{
    const cpw_view *v = VV();
    int core[CT_MAX_CORES], k = 0, i, x;
    ctune_values_clear(st);
    ctune_values_clear(nw);
    if (v->open && v->s.n > 0) {   /* (fix round 1, I-1 / M5) in a session: the worker's own "now" (cpw_values_now), so the preview plans what it will */
        const ctune_session *s = &v->s;
        cpw_values_now(s, nw);
        for (i = 0; i < s->n && i < CT_MAX_CORES; i++) {
            st->core[i] = s->core[i];
            if (s->core[i] >= 0 && s->core[i] < CT_MAX_CORES) st->co[s->core[i]] = s->start[i];
        }
        st->n = s->n;
        if (s->dinit && s->lim_ok) for (i = 0; i < CS_LIM_N; i++) st->lim[i] = s->v_start.lim[i];
        if (s->dinit && s->boost_ok) {
            st->boost = s->v_start.boost;
            snprintf(st->epp, sizeof st->epp, "%s", s->v_start.epp);
            for (i = 0; i < CT_MAX_CORES; i++) st->max_mhz[i] = s->v_start.max_mhz[i];
        }
        /* a kind the session has no part for (Apply is greyed then, cpw_gate_why): Save takes the values the window reads */
        for (i = 0; i < CS_LIM_N; i++) {
            if (nw->lim[i] == -1 && cpwl_now(i, &x)) nw->lim[i] = x;
            if (st->lim[i] == -1) st->lim[i] = cpwl_start(i);
        }
        if (!(s->dinit && s->boost_ok) && v->ps_ok) {
            st->boost = nw->boost = v->ps.boost;
            snprintf(st->epp, sizeof st->epp, "%s", v->ps.epp_mixed ? "" : v->ps.epp);
            snprintf(nw->epp, sizeof nw->epp, "%s", st->epp);
            for (i = 0; i < v->ps.n && i < CT_MAX_CORES; i++)
                if (v->ps.core[i] >= 0 && v->ps.core[i] < CT_MAX_CORES && v->ps.max_khz[i] > 0) st->max_mhz[v->ps.core[i]] = nw->max_mhz[v->ps.core[i]] = (int)((v->ps.max_khz[i] + 500) / 1000);
        }
        return;
    }
    /* no session: the values the window reads now (the start values of the next session) */
    if (v->co.state == COS_OK) for (i = 0; i < v->co.n && k < CT_MAX_CORES; i++) core[k++] = v->co.core[i];
    for (i = 0; i < k; i++) {
        int c = core[i];
        st->core[i] = nw->core[i] = c;
        if (c < 0 || c >= CT_MAX_CORES) continue;
        if (cpwc_start(c, &x)) st->co[c] = x;
        if (cpwc_now(c, &x)) nw->co[c] = x;
    }
    st->n = nw->n = k;
    for (i = 0; i < CS_LIM_N; i++) {
        st->lim[i] = cpwl_start(i);
        if (cpwl_now(i, &x)) nw->lim[i] = x;
    }
    if (v->ps_ok) {   /* the kernel's files as read now */
        st->boost = nw->boost = v->ps.boost;
        snprintf(st->epp, sizeof st->epp, "%s", v->ps.epp_mixed ? "" : v->ps.epp);
        snprintf(nw->epp, sizeof nw->epp, "%s", st->epp);
        for (i = 0; i < v->ps.n && i < CT_MAX_CORES; i++)
            if (v->ps.core[i] >= 0 && v->ps.core[i] < CT_MAX_CORES && v->ps.max_khz[i] > 0) st->max_mhz[v->ps.core[i]] = nw->max_mhz[v->ps.core[i]] = (int)((v->ps.max_khz[i] + 500) / 1000);
    }
}

/* EPP cannot take this word now (the service would refuse it at that step): why, or NULL */
static const char *epp_block(const char *word)
{
    const cpw_view *v = VV();
    if (!word || !word[0]) return NULL;
    if (v->open && v->s.dinit && v->s.epp_locked) return v->s.epp_why[0] ? v->s.epp_why : "it is locked";
    if (v->ps_ok && v->ps.epp_locked && !(v->ps.epp_lock_gov && !strcmp(word, "performance"))) return v->ps.epp_why[0] ? v->ps.epp_why : "it is locked";
    return NULL;
}

/* ================================================================ does the profile fit (Apply greyed with the reason) */
static const char *strip_grey(const char *g) { return !strncmp(g, "Changes are greyed: ", 20) ? g + 20 : g; }

/* 1 = Apply may go; 0 = why says why not */
static int fit_why(const cpw_profile *p, char *why, size_t n)
{
    static ctune_values s0, nw;
    const cpw_view *v = VV();
    const char *g;
    int i, lo, hi, st, fl, has_l = 0, has_b = 0, has_c = 0;
    why[0] = 0;
    vals_get(&s0, &nw);   /* a value equal to the value now gives no step (cpw_prof_plan): it is never sent, so it is not checked */
    if (!v->cpu_ok) {
        if (v->co_skip[0]) snprintf(why, n, "this CPU is not identified yet: its CO is not read while another SMU program runs (%s)", v->co_skip);
        else snprintf(why, n, "this CPU is not identified yet (SRS reads its CO first)");
        return 0;
    }
    if (!cpw_prof_fits(p, v->cpu_model, v->cpu_codename, v->cpu_ncores, why, n)) return 0;
    for (i = 0; i < CS_LIM_N; i++) if (p->v.lim[i] != -1) has_l = 1;
    for (i = 0; i < CT_MAX_CORES; i++) { if (p->v.co[i] != CS_CO_NONE) has_c = 1; if (p->v.max_mhz[i] != -1) has_b = 1; }
    if (p->v.boost != -1 || p->v.epp[0]) has_b = 1;
    /* the kinds the profile changes: the same gates as the Limits and Curve Optimizer tabs (a load, the service, the session's parts) */
    if (has_l && *(g = cpw_gate_why(0))) { snprintf(why, n, "%s", strip_grey(g)); return 0; }
    if (has_b && *(g = cpw_gate_why(1))) { snprintf(why, n, "%s", strip_grey(g)); return 0; }
    if (has_c && *(g = cpw_gate_why(2))) { snprintf(why, n, "%s", strip_grey(g)); return 0; }
    /* the service's bounds (L-decision 5): each limit within the service's range; Tctl only lower than its start value (no fused Tjmax) */
    for (i = 0; i < CS_LIM_N; i++) {
        int w = p->v.lim[i];
        if (w == -1 || w == nw.lim[i]) continue;
        if (v->open && v->s.dinit && (v->s.lim_ro & (1u << i))) { snprintf(why, n, "%s is read-only in this session", ctune_lim_name(i)); return 0; }
        st = cpwl_start(i);
        if (st < 0) {   /* no start value: nothing to return to, so the session would have no limits part (as the Limits tab) */
            const cpm_sample *cs = ctw_last_sample();
            snprintf(why, n, "the limits cannot be read now (%s), so SRS has no start value for %s", cs && cs->pm_why[0] ? cs->pm_why : "the PM table was not read", ctune_lim_name(i));
            return 0;
        }
        if (i == CS_LIM_TCTL && w > st) { snprintf(why, n, "Tctl %d C is above its start value %d C (SRS can only lower Tctl)", w, st); return 0; }
        if (cpwl_bounds(i, &lo, &hi)) { snprintf(why, n, "the limits' range is not known yet (SRS's service has not said it, or the limits cannot be read)"); return 0; }
        if (w < lo) { snprintf(why, n, "%s %d %s is below the lowest SRS's service allows (%d %s)", ctune_lim_name(i), w, ctune_lim_unit(i), lo, ctune_lim_unit(i)); return 0; }
        if (w > hi) { snprintf(why, n, "%s %d %s is above the highest SRS's service allows (%d %s)", ctune_lim_name(i), w, ctune_lim_unit(i), hi, ctune_lim_unit(i)); return 0; }
    }
    for (i = 0; i < CT_MAX_CORES; i++) {
        int w = p->v.co[i], hs;
        if (w == CS_CO_NONE || w == nw.co[i]) continue;
        hs = cpwc_start(i, &st);
        if (hs && w == st) continue;   /* a core's own start value: always (L2) */
        if (hs && st > 0) { snprintf(why, n, "core %d starts at +%d (positive): SRS never writes it", i, st); return 0; }
        if (cpwc_floor(&fl)) { snprintf(why, n, "the lowest CO is not known yet (SRS's service has not said it)"); return 0; }
        if (w < fl) { snprintf(why, n, "Core %d CO %d is below the lowest the administrator allows (%d)", i, w, fl); return 0; }
    }
    return 1;
}

/* the comparison and the plan, as the command line shows them (Show / compare, and Apply's question). The number of steps (-1 = refused) */
static int preview(const cpw_profile *p, char *b, size_t n, cpw_step *s)   /* s: PLAN_MAX steps (the plan), or NULL */
{
    static ctune_values st, nw;
    static cpw_step own[PLAN_MAX];
    char why[300];
    size_t l;
    int k;
    if (!s) s = own;
    vals_get(&st, &nw);
    cpw_prof_compare_text(p, &st, &nw, b, n);
    l = strlen(b);
    k = cpw_prof_plan(p, &nw, s, PLAN_MAX, why, sizeof why);
    if (l + 2 < n) { b[l++] = '\n'; b[l] = 0; }
    if (k < 0) snprintf(b + l, n - l, "The plan: refused - %s\n", why);
    else if (k == 0) snprintf(b + l, n - l, "Nothing to change: every value of the profile is already set.\n");
    else cpw_plan_text(s, k, b + l, n - l);
    return k;
}

/* ================================================================ the list */
static const cpw_profile *selected(void)
{
    int i;
    if (!G.sel[0]) return NULL;
    for (i = 0; i < G.n; i++) if (!strcmp(G.list[i].name, G.sel)) return &G.list[i];
    return NULL;
}
static void fits_text(const cpw_profile *p, char *b, size_t n)
{
    const cpw_view *v = VV();
    char w[240];
    if (!v->cpu_ok) snprintf(b, n, "this CPU is not identified yet");
    else if (cpw_prof_fits(p, v->cpu_model, v->cpu_codename, v->cpu_ncores, w, sizeof w)) snprintf(b, n, "fits this CPU");
    else snprintf(b, n, "NOT for this CPU: %s", w);   /* the command line's words (cpu-tune profile list) */
}
static void select_name(const char *name)
{
    GtkTreeModel *md = GTK_TREE_MODEL(G.store);
    GtkTreeIter it;
    int ok;
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(G.view));
    for (ok = gtk_tree_model_get_iter_first(md, &it); ok; ok = gtk_tree_model_iter_next(md, &it)) {
        char *s = NULL;
        int hit;
        gtk_tree_model_get(md, &it, COL_NAME, &s, -1);
        hit = s && !strcmp(s, name);
        g_free(s);
        if (hit) { gtk_tree_selection_select_iter(sel, &it); return; }
    }
}
static void list_fill(void)
{
    int i;
    char f[300], keep[64];
    snprintf(keep, sizeof keep, "%s", G.sel);
    G.filling = 1;
    gtk_list_store_clear(G.store);
    for (i = 0; i < G.n; i++) {
        GtkTreeIter it;
        fits_text(&G.list[i], f, sizeof f);
        gtk_list_store_append(G.store, &it);
        gtk_list_store_set(G.store, &it, COL_NAME, G.list[i].name, COL_FITS, f, COL_SAVED, G.list[i].saved, -1);
    }
    G.sel[0] = 0;
    if (keep[0]) select_name(keep);
    G.filling = 0;
    if (keep[0] && !selected()) { G.sel[0] = 0; G.cmp_t[0] = 0; }   /* the profile is gone */
    G.cpu_seen = VV()->cpu_ok;
}
static void list_reload(void)
{
    char d[600];
    struct stat st;
    const char *dir = cpw_prof_dir(d, sizeof d, 0);
    free(G.list);
    G.list = NULL;
    G.n = G.broken = 0;
    G.list_why[0] = 0;
    if (cpw_prof_list(&G.list, &G.n, &G.broken, G.list_why, sizeof G.list_why)) G.n = 0;
    G.dir_have = dir && !stat(dir, &st);
    G.dir_ns = G.dir_have ? (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec : 0;
    list_fill();
}
/* the folder changed (a profile saved by the command line, or by hand): read it again */
static void dir_poll(void)
{
    char d[600];
    struct stat st;
    const char *dir = cpw_prof_dir(d, sizeof d, 0);
    int have = dir && !stat(dir, &st);
    long long ns = have ? (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec : 0;
    if (have != G.dir_have || ns != G.dir_ns) list_reload();
    else if (G.cpu_seen != VV()->cpu_ok) list_fill();
}
static void on_sel(GtkTreeSelection *s, gpointer d)
{
    GtkTreeModel *md;
    GtkTreeIter it;
    char *name = NULL;
    (void)d;
    if (G.filling) { if (gtk_tree_selection_get_selected(s, &md, &it)) { gtk_tree_model_get(md, &it, COL_NAME, &name, -1); snprintf(G.sel, sizeof G.sel, "%s", name ? name : ""); g_free(name); } return; }
    if (gtk_tree_selection_get_selected(s, &md, &it)) gtk_tree_model_get(md, &it, COL_NAME, &name, -1);
    if (strcmp(G.sel, name ? name : "")) G.cmp_t[0] = 0;   /* another profile: its comparison is shown on Show / compare */
    snprintf(G.sel, sizeof G.sel, "%s", name ? name : "");
    g_free(name);
    cpwp_refresh();
}

/* ================================================================ the buttons */
/* Save is possible now: 1, else why */
static int save_ok(int bios, char *why, size_t n)
{
    const cpw_view *v = VV();
    why[0] = 0;
    if (!v->cpu_ok) { snprintf(why, n, "Save is greyed until SRS has identified this CPU (it reads its CO first)%s%s%s", v->co_skip[0] ? "; the CO is not read while " : "", v->co_skip, v->co_skip[0] ? " runs" : ""); return 0; }
    if (v->busy) { snprintf(why, n, "Save is greyed while a change is being applied (the values are moving)"); return 0; }   /* (fix round 1, M1) */
    if (bios && !v->open && v->have_svc && !v->svc_rc && v->sv.prev) {   /* (fix round 1, I-2) an earlier session's record: the CPU may still hold its test values */
        snprintf(why, n, "Save BIOS values is greyed: the PC went down while SRS had values set, so the values now may be test values, not the BIOS values. "
                         "A restart brings the BIOS values back; the next Apply also checks that the values are back");
        return 0;
    }
    if (bios && !v->open && (v->other || (v->have_svc && !v->svc_rc && v->sv.sess_open))) {
        snprintf(why, n, "Save BIOS values is greyed: another SRS window or command holds a live CPU session, so the values now are not the BIOS values");
        return 0;
    }
    return 1;
}

static void do_save(int bios)
{
    const cpw_view *v = VV();
    static cpw_profile p;
    static ctune_values st, nw;
    const ctune_values *src;
    char name[80], why[400], note[600] = "", miss[300] = "";
    int i, any;
    if (!save_ok(bios, why, sizeof why)) { page_note(0, "%s.", why); return; }
    if (!cpw_ask_name(bios ? "Save BIOS values" : "Save current values",
                      bios ? "Save the BIOS values as a new profile: the start values of the live session, or, with no live change in effect, the values the "
                             "CPU has now. A Curve Optimizer value above 0 is saved as \"not set\" (SRS never sets a CO above 0). Only a file is written. Name:"
                           : "Save the values in effect now (with this window's live changes) as a new profile. Only a file is written. Name:",
                      "Save", "", name, sizeof name))
        return;
    vals_get(&st, &nw);
    src = bios ? &st : &nw;
    memset(&p, 0, sizeof p);
    snprintf(p.name, sizeof p.name, "%s", name);
    snprintf(p.cpu, sizeof p.cpu, "%s", v->cpu_model);
    p.codename = v->cpu_codename;
    cpw_prof_from_values(src, &p, note, sizeof note);
    p.ncores = v->cpu_ncores;
    for (any = i = 0; i < CT_MAX_CORES; i++) any |= src->co[i] != CS_CO_NONE;
    if (!any) snprintf(miss + strlen(miss), sizeof miss - strlen(miss), "%sthe Curve Optimizer (not read)", miss[0] ? ", " : "");
    for (any = i = 0; i < CS_LIM_N; i++) any |= src->lim[i] != -1;
    if (!any) snprintf(miss + strlen(miss), sizeof miss - strlen(miss), "%sthe limits (not read)", miss[0] ? ", " : "");
    if (src->boost == -1 && !src->epp[0]) snprintf(miss + strlen(miss), sizeof miss - strlen(miss), "%sboost, EPP and the highest clocks (not read)", miss[0] ? ", " : "");
    if (cpw_prof_save(&p, 0, why, sizeof why)) { page_note(1, "Not saved - %s.", why); return; }
    list_reload();
    select_name(p.name);
    page_note(0, "Saved \"%s\" (%s). Nothing on the CPU was changed.%s%s%s%s%s", p.name, bios ? "the BIOS values" : "the values in effect now",
              note[0] ? " Not saved: " : "", note, note[0] ? "." : "", miss[0] ? " Not in the profile: " : "", miss);
}
static void on_save_cur(GtkButton *b, gpointer d) { (void)b; (void)d; do_save(0); }
static void on_save_bios(GtkButton *b, gpointer d) { (void)b; (void)d; do_save(1); }

static void on_compare(GtkButton *b, gpointer d)
{
    const cpw_profile *p = selected();
    size_t l;
    (void)b; (void)d;
    if (!p) return;
    preview(p, G.cmp_t, sizeof G.cmp_t, NULL);
    l = strlen(G.cmp_t);
    snprintf(G.cmp_t + l, sizeof G.cmp_t - l, "(BIOS = the start values: the live session's, or, with none, the values now. Nothing was changed.)");
    cpwp_refresh();
}

static void on_apply(GtkButton *b, gpointer d)
{
    static cpw_profile pp;
    const cpw_profile *p = selected();
    static char mono[9000];
    static cpw_step steps[PLAN_MAX];
    char why[400], text[900];
    int k;
    (void)b; (void)d;
    if (!p) return;
    pp = *p;
    if (!fit_why(&pp, why, sizeof why)) { page_note(0, "Not started - %s.", why); return; }
    k = preview(&pp, mono, sizeof mono, steps);
    if (k < 0) { page_note(1, "Not started - the profile's steps cannot be planned."); return; }
    if (k == 0) { page_note(0, "Nothing to change: every value of the profile is already set."); return; }
    snprintf(text, sizeof text, "Profile \"%s\": its values against the BIOS values and the values now, then the steps in the order they run (safe steps first). "
             "Apply asks the same questions as a manual Apply, then sends one step at a time; each is read back. It stops at the first refusal and says which "
             "step. The values stay live until Back to BIOS values, closing this window or quitting SRS, and never past a restart.", pp.name);
    if (!cpw_ask_mono("Apply profile", text, mono, "Cancel", "Apply")) { page_note(0, "Not started - cancelled."); return; }
    page_note(0, "%s", "");
    if (cpw_apply_profile(cpw_get(), &pp, steps, k, NULL)) page_note(0, "Not started - a change is already under way.");   /* the confirmed steps go with it (I-1) */
}

static void on_rename(GtkButton *b, gpointer d)
{
    const cpw_profile *p = selected();
    char old[64], nw[80], why[400];
    (void)b; (void)d;
    if (!p) return;
    snprintf(old, sizeof old, "%s", p->name);
    if (!cpw_ask_name("Rename profile", "A new name for this profile (only its file changes):", "Rename", old, nw, sizeof nw) || !strcmp(old, nw)) return;
    if (cpw_prof_rename(old, nw, why, sizeof why)) { page_note(1, "Not renamed - %s.", why); return; }
    list_reload();
    select_name(nw);
    page_note(0, "Renamed \"%s\" to \"%s\".", old, nw);
}

static void on_delete(GtkButton *b, gpointer d)
{
    const cpw_profile *p = selected();
    char name[64], why[400], t[300];
    (void)b; (void)d;
    if (!p) return;
    snprintf(name, sizeof name, "%s", p->name);
    snprintf(t, sizeof t, "Delete the profile \"%s\"? Its file is removed. Nothing on the CPU changes.", name);
    if (!cpw_ask_here("Delete profile", t, "Cancel", "Delete")) return;
    if (cpw_prof_delete(name, why, sizeof why)) { page_note(1, "Not deleted - %s.", why); return; }
    G.sel[0] = 0;
    G.cmp_t[0] = 0;
    list_reload();
    page_note(0, "Deleted \"%s\".", name);
}

static void on_load(GtkButton *b, gpointer d)
{
    const cpw_profile *p = selected();
    const cpw_view *v = VV();
    char sk[900] = "", w[240] = "";
    int k;
    (void)b; (void)d;
    if (!p) return;
    k = cpwl_load(&p->v, sk, sizeof sk) + cpwc_load(&p->v, sk, sizeof sk);
    if (!v->cpu_ok || cpw_prof_fits(p, v->cpu_model, v->cpu_codename, v->cpu_ncores, w, sizeof w)) w[0] = 0;   /* w: why it does not fit */
    page_note(0, "Loaded \"%s\" into the tables (%d value%s on the Limits and Curve Optimizer tabs). Nothing was sent: check the values there and press their Apply.%s%s%s%s%s",
              p->name, k, k == 1 ? "" : "s", w[0] ? " This profile was " : "", w, w[0] ? ": check each value." : "", sk[0] ? " Not loaded: " : "", sk);
}

/* ================================================================ the page */
GtkWidget *cpw_profiles_page(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6), *row, *sw, *hl, *intro;
    GtkCellRenderer *r;
    char *m;
    memset(&G, 0, sizeof G);
    G.page = box;
    g_object_add_weak_pointer(G_OBJECT(box), (gpointer *)&G.page);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    G.store = gtk_list_store_new(NCOL, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    G.view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(G.store));
    g_object_unref(G.store);
    r = gtk_cell_renderer_text_new();
    gtk_tree_view_append_column(GTK_TREE_VIEW(G.view), gtk_tree_view_column_new_with_attributes("Profile", r, "text", COL_NAME, NULL));
    gtk_tree_view_append_column(GTK_TREE_VIEW(G.view), gtk_tree_view_column_new_with_attributes("This CPU", r, "text", COL_FITS, NULL));
    gtk_tree_view_append_column(GTK_TREE_VIEW(G.view), gtk_tree_view_column_new_with_attributes("Saved", r, "text", COL_SAVED, NULL));
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(G.view)), GTK_SELECTION_SINGLE);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(G.view)), "changed", G_CALLBACK(on_sel), NULL);
    /* MNEMONIC-MENU: cpu-tuning-profiles */
    hl = gtk_label_new(NULL);
    m = g_markup_printf_escaped("<b>%s</b>", "Saved pro_files");
    gtk_label_set_markup_with_mnemonic(GTK_LABEL(hl), m);
    g_free(m);
    gtk_label_set_mnemonic_widget(GTK_LABEL(hl), G.view);
    gtk_label_set_xalign(GTK_LABEL(hl), 0);
    gtk_widget_set_margin_top(hl, 8);
    gtk_box_pack_start(GTK_BOX(box), hl, FALSE, FALSE, 0);
    intro = wrap();
    gtk_label_set_text(GTK_LABEL(intro), STARTUP_WORDS);
    gtk_box_pack_start(GTK_BOX(box), intro, FALSE, FALSE, 0);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    {   /* (release, owner 2026-12-10) at least 5 profiles and the header, measured from the list's own font (no fixed pixel count) */
        PangoLayout *pl = gtk_widget_create_pango_layout(G.view, "Xg");
        int pw = 0, ph = 0;
        pango_layout_get_pixel_size(pl, &pw, &ph);
        g_object_unref(pl);
        gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), (ph + 5) * 6 + 10);
    }
    gtk_container_add(GTK_CONTAINER(sw), G.view);
    gtk_box_pack_start(GTK_BOX(box), sw, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    G.b_save_cur = gtk_button_new_with_mnemonic("_Save current...");
    G.b_save_bios = gtk_button_new_with_mnemonic("Save BIOS _values...");
    G.b_cmp = gtk_button_new_with_mnemonic("Sho_w / compare");
    G.b_apply = gtk_button_new_with_mnemonic("_Apply");
    G.b_ren = gtk_button_new_with_mnemonic("Re_name...");
    G.b_del = gtk_button_new_with_mnemonic("_Delete...");
    G.b_load = gtk_button_new_with_mnemonic("Load into the _tables");
    /* MNEMONIC-END */
    gtk_widget_set_tooltip_text(G.b_save_cur, "Save the values in effect now as a new profile (only a file is written)");
    gtk_widget_set_tooltip_text(G.b_save_bios, "Save the BIOS values (the start values) as a new profile (only a file is written)");
    gtk_widget_set_tooltip_text(G.b_cmp, "The profile against the BIOS values and the values now, and the steps Apply would run (nothing is sent)");
    gtk_widget_set_tooltip_text(G.b_apply, "Apply the profile live, safe steps first (asks first; Back to BIOS values puts the start values back)");
    gtk_widget_set_tooltip_text(G.b_load, "Fill the Limits and Curve Optimizer tabs' Set to cells with the profile's values (nothing is sent)");
    gtk_box_pack_start(GTK_BOX(row), G.b_save_cur, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_save_bios, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_cmp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_apply, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_ren, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_del, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_load, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    G.reason = wrap();
    G.info = wrap();
    G.note = wrap();
    gtk_box_pack_start(GTK_BOX(box), G.reason, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), G.info, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), G.note, FALSE, FALSE, 0);
    G.cmp = lab("", 0);
    gtk_label_set_selectable(GTK_LABEL(G.cmp), TRUE);
    gtk_label_set_yalign(GTK_LABEL(G.cmp), 0);
    G.cmp_sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(G.cmp_sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(G.cmp_sw), 160);
    gtk_container_add(GTK_CONTAINER(G.cmp_sw), G.cmp);
    gtk_box_pack_start(GTK_BOX(box), G.cmp_sw, TRUE, TRUE, 0);
    g_signal_connect(G.b_save_cur, "clicked", G_CALLBACK(on_save_cur), NULL);
    g_signal_connect(G.b_save_bios, "clicked", G_CALLBACK(on_save_bios), NULL);
    g_signal_connect(G.b_cmp, "clicked", G_CALLBACK(on_compare), NULL);
    g_signal_connect(G.b_apply, "clicked", G_CALLBACK(on_apply), NULL);
    g_signal_connect(G.b_ren, "clicked", G_CALLBACK(on_rename), NULL);
    g_signal_connect(G.b_del, "clicked", G_CALLBACK(on_delete), NULL);
    g_signal_connect(G.b_load, "clicked", G_CALLBACK(on_load), NULL);
    gtk_widget_show_all(box);
    gtk_widget_set_no_show_all(G.reason, TRUE);
    gtk_widget_set_no_show_all(G.info, TRUE);
    gtk_widget_set_no_show_all(G.note, TRUE);
    gtk_widget_set_no_show_all(G.cmp_sw, TRUE);
    gtk_widget_hide(G.reason);
    gtk_widget_hide(G.info);
    gtk_widget_hide(G.note);
    gtk_widget_hide(G.cmp_sw);
    list_reload();
    cpwp_refresh();
    return box;
}

void cpwp_closed(void)
{
    G.page = NULL;
    free(G.list);
    G.list = NULL;
    G.n = 0;
    G.sel[0] = 0;
}

void cpwp_refresh(void)
{
    const cpw_view *v = VV();
    const cpw_profile *p;
    char why[500] = "", t[1400] = "", sw[400];
    int fits = 0, can_bios, can_cur;
    if (!G.page) return;
    dir_poll();
    p = selected();
    if (p) fits = fit_why(p, why, sizeof why);
    can_cur = save_ok(0, sw, sizeof sw);
    can_bios = save_ok(1, sw, sizeof sw);
    gtk_widget_set_sensitive(G.b_save_cur, can_cur);
    gtk_widget_set_sensitive(G.b_save_bios, can_bios);
    gtk_widget_set_sensitive(G.b_cmp, p != NULL);
    gtk_widget_set_sensitive(G.b_apply, p && fits && !v->busy && v->quiet <= 0);
    gtk_widget_set_sensitive(G.b_ren, p != NULL);
    gtk_widget_set_sensitive(G.b_del, p != NULL);
    gtk_widget_set_sensitive(G.b_load, p != NULL);
    /* the reason line: why Apply is greyed for this profile (or why Save is) */
    if (p && !fits) snprintf(t, sizeof t, "Apply is greyed: %s", why);
    else if (p && v->quiet > 0) snprintf(t, sizeof t, "%s", v->quiet_why);
    else if (!can_bios) snprintf(t, sizeof t, "%s", sw);
    else if (G.list_why[0]) snprintf(t, sizeof t, "The profiles cannot be read: %s", G.list_why);
    markup(G.reason, "#d9730d", t);
    /* the info line: what Apply asks first, and a step that will be refused */
    t[0] = 0;
    if (p && fits) {
        const char *eb = epp_block(p->v.epp);
        if (eb) snprintf(t, sizeof t, "EPP cannot be changed now (%s): Apply stops at that step, and the steps before it stay live until Back to BIOS values. ", eb);
        if (!v->agreed) snprintf(t + strlen(t), sizeof t - strlen(t), "Apply asks you to accept the CPU agreement (version %d) first.", CPU_AGREEMENT_VERSION);
        else if (v->have_svc && !v->svc_rc && v->sv.agreement != CPU_AGREEMENT_VERSION) snprintf(t + strlen(t), sizeof t - strlen(t), "Apply asks for the administrator's acceptance of the CPU agreement first (the administrator password).");
        else if (v->ask) snprintf(t + strlen(t), sizeof t - strlen(t), "Apply asks first: %s", v->ask_why);
        else if (v->quiet < 0) snprintf(t + strlen(t), sizeof t - strlen(t), "%s: Apply asks first.", v->quiet_why);
    }
    if (G.broken) snprintf(t + strlen(t), sizeof t - strlen(t), "%s%d file%s in the profiles folder cannot be used.", t[0] ? " " : "", G.broken, G.broken == 1 ? "" : "s");
    while (t[0] && t[strlen(t) - 1] == ' ') t[strlen(t) - 1] = 0;
    markup(G.info, NULL, t);
    markup(G.note, G.note_red ? "#c01c28" : NULL, G.note_t);
    if (G.cmp_t[0]) {
        char *m = g_markup_printf_escaped("<tt>%s</tt>", G.cmp_t);
        gtk_label_set_markup(GTK_LABEL(G.cmp), m);
        g_free(m);
        gtk_widget_show(G.cmp_sw);   /* (no_show_all: show, not show_all) */
    } else { gtk_label_set_text(GTK_LABEL(G.cmp), ""); gtk_widget_hide(G.cmp_sw); }
}

/* ================================================================ tests (SRS_TESTING=1 and gtd_test_hooks_ok(1), through cpw_gui.c's script) */
static const char *bstate(GtkWidget *b) { return gtk_widget_is_sensitive(b) ? "enabled" : "greyed"; }
void cpwp_dump(FILE *f)
{
    GtkTreeModel *md;
    GtkTreeIter it;
    int ok;
    if (!G.page) { fprintf(f, "profiles page: none\n"); return; }
    md = GTK_TREE_MODEL(G.store);
    fprintf(f, "prof list: %d\n", gtk_tree_model_iter_n_children(md, NULL));
    for (ok = gtk_tree_model_get_iter_first(md, &it); ok; ok = gtk_tree_model_iter_next(md, &it)) {
        char *a = NULL, *b = NULL, *c = NULL;
        gtk_tree_model_get(md, &it, COL_NAME, &a, COL_FITS, &b, COL_SAVED, &c, -1);
        fprintf(f, "prof row %s | %s | saved %s\n", a ? a : "", b ? b : "", c ? c : "");
        g_free(a); g_free(b); g_free(c);
    }
    fprintf(f, "prof selected: %s\n", G.sel);
    fprintf(f, "prof-save-current: %s\n", bstate(G.b_save_cur));
    fprintf(f, "prof-save-bios: %s\n", bstate(G.b_save_bios));
    fprintf(f, "prof-compare: %s\n", bstate(G.b_cmp));
    fprintf(f, "prof-apply: %s\n", bstate(G.b_apply));
    fprintf(f, "prof-rename: %s\n", bstate(G.b_ren));
    fprintf(f, "prof-delete: %s\n", bstate(G.b_del));
    fprintf(f, "prof-load: %s\n", bstate(G.b_load));
    fprintf(f, "prof-reason: %s\n", gtk_widget_get_visible(G.reason) ? gtk_label_get_text(GTK_LABEL(G.reason)) : "");
    fprintf(f, "prof-info: %s\n", gtk_widget_get_visible(G.info) ? gtk_label_get_text(GTK_LABEL(G.info)) : "");
    fprintf(f, "prof-note: %s\n", gtk_widget_get_visible(G.note) ? gtk_label_get_text(GTK_LABEL(G.note)) : "");
    if (G.cmp_t[0] && gtk_widget_get_visible(G.cmp_sw)) {
        char *t = g_strdup(gtk_label_get_text(GTK_LABEL(G.cmp))), *l, *sv = NULL;
        for (l = strtok_r(t, "\n", &sv); l; l = strtok_r(NULL, "\n", &sv)) fprintf(f, "prof-cmp: %s\n", l);
        g_free(t);
    }
}

int cpwp_script(const char *cmd, const char *a1, const char *rest, FILE *log)
{
    char name[300];
    if (strncmp(cmd, "prof-", 5)) return 0;
    if (!G.page) { fprintf(log, "%s: no Profiles page\n", cmd); return 1; }
    snprintf(name, sizeof name, "%s%s%s", a1, rest[0] ? " " : "", rest);
    if (!strcmp(cmd, "prof-reload")) { list_reload(); cpwp_refresh(); fprintf(log, "prof-reload: %d\n", G.n); return 1; }
    if (!strcmp(cmd, "prof-select")) {
        select_name(name);
        fprintf(log, "prof-select %s: %s\n", name, !strcmp(G.sel, name) ? "selected" : "no such profile");
        return 1;
    }
    if (!strcmp(cmd, "prof-press")) {
        GtkWidget *b = !strcmp(a1, "save-current") ? G.b_save_cur : !strcmp(a1, "save-bios") ? G.b_save_bios : !strcmp(a1, "compare") ? G.b_cmp :
                       !strcmp(a1, "apply") ? G.b_apply : !strcmp(a1, "rename") ? G.b_ren : !strcmp(a1, "delete") ? G.b_del : !strcmp(a1, "load") ? G.b_load : NULL;
        if (!b) fprintf(log, "prof-press: no button %s\n", a1);
        else if (!gtk_widget_is_sensitive(b)) fprintf(log, "prof-press %s: greyed\n", a1);
        else { cpw_test_click(b); fprintf(log, "prof-press %s: pressed\n", a1); }
        return 1;
    }
    fprintf(log, "%s: unknown\n", cmd);
    return 1;
}

/* wait-prof NAME (the list has it), wait-prof-cpu (the CPU is identified). 1 = a wait of this page */
int cpwp_wait(const char *cmd, const char *txt, int *done)
{
    int i;
    if (!strcmp(cmd, "wait-prof")) {
        *done = 0;
        if (!G.page) return 1;
        dir_poll();
        for (i = 0; i < G.n; i++) if (!strcmp(G.list[i].name, txt)) *done = 1;
        return 1;
    }
    if (!strcmp(cmd, "wait-prof-cpu")) { *done = VV()->cpu_ok; return 1; }
    return 0;
}
