/* bootcheck_render.c - Boot Check's words: the notification text, the report item and the JSON (SRS 4.3). See bootcheck.h.
 *
 * The notification groups the changes by kind, settings first (settings and the measured eCLK), then identity (BIOS, CPU,
 * DIMMs, VBIOS), then software (only when the user turned that on: bc_due leaves software out otherwise): "Changed since
 * your good settings: memory speed 4800 MT/s (was 6000 MT/s), Curve Optimizer core 3 +5 (was -15). BIOS 1817 re-flashed (same
 * version, new date)." At most 6 items are named, then "and N more". When the ending is told too, its title wins and its
 * sentence comes first. Values are shown, never changed: "on" / "off" as ON / OFF, a Curve Optimizer value with its sign.
 *
 * The report item (bc_render) and the JSON (bc_json): how the last start-up ended, the changes since the good settings, the
 * changes since the previous start-up, and every item of this start-up (an unreadable one with why). Boot IDs are never
 * written. The text goes through srs_out (which hides identifiers when srs_redact is on); the JSON hides them here.
 * Pure: reads nothing but what it is given.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "bootcheck.h"
#include "bootcheck_share.h"   /* the words shared with the command line and the page */
#include "explain.h"           /* ex_redact_more: IP addresses and the user's name in journal text */
#include "sec.h"
#include "srs.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BCR_SHOW_MAX 6   /* items named in the notification; the rest are "and N more" */

/* ---- words for one item ---------------------------------------------------------------------------------------------- */
/* the label, with the unread groups' own words ("cpu.co" has no row: it stands for every core's CO) */
void bc_item_label(const char *key, char *out, size_t n)
{
    if (!strcmp(key, "cpu.co")) { snprintf(out, n, "Curve Optimizer"); return; }
    if (!strncmp(key, "gpu", 3) && key[3] && strspn(key + 3, "0123456789") == strlen(key + 3)) { snprintf(out, n, "GPU %s", key + 3); return; }
    bc_label(key, out, n);
}

/* the label inside a sentence: "memory speed", but "Curve Optimizer", "BIOS version", "FCLK (fabric clock)" */
static void label_in_text(const char *key, char *out, size_t n)
{
    bc_item_label(key, out, n);
    if (!strncmp(out, "Curve Optimizer", 15) || !strncmp(out, "Mesa", 4)) return;
    if (isupper((unsigned char)out[0]) && islower((unsigned char)out[1])) out[0] = (char)tolower((unsigned char)out[0]);
}

/* a measured base clock as stored ("104.00 MHz": two decimals, for the comparison's tolerance): 1 and *mhz, else 0 */
static int eclk_mhz(const char *key, const char *val, double *mhz)
{
    char *e;
    if (strcmp(key, "cpu.eclk") || !val || !(*val >= '0' && *val <= '9')) return 0;
    *mhz = strtod(val, &e);
    return e != val && !strcmp(e, " MHz");
}

/* a value as shown: on/off in capitals, a Curve Optimizer value with its sign, "(none)" for an empty one; the base clock
   (eCLK) is measured, so it is shown as "about 104 MHz", never with the stored decimals (4.3 final review A3) */
static void shown(const char *key, const char *val, char *out, size_t n)
{
    double mhz;
    if (!val || !*val) { snprintf(out, n, "(none)"); return; }
    if (eclk_mhz(key, val, &mhz)) { snprintf(out, n, "about %.0f MHz", mhz); return; }
    if (!strcmp(key, "mem.interleave") && (!strcmp(val, "on") || !strcmp(val, "off"))) {
        snprintf(out, n, "%s", val[1] == 'n' ? "ON" : "OFF");
        return;
    }
    if (!strncmp(key, "cpu.co.", 7)) {
        char *e;
        long v = strtol(val, &e, 10);
        if (e != val && !*e && v > 0 && val[0] != '+') { snprintf(out, n, "+%ld", v); return; }
    }
    snprintf(out, n, "%s", val);
}

/* both sides of one change as shown. Two base clocks more than the tolerance apart can round to the same whole number
   (103.6 and 104.4): then one decimal each, so a change never reads "about 104 MHz (was about 104 MHz)" */
static void shown_pair(const char *key, const char *was, char *wo, size_t wn, const char *now, char *no, size_t nn)
{
    double a, b;
    shown(key, was, wo, wn);
    shown(key, now, no, nn);
    if (!strcmp(wo, no) && eclk_mhz(key, was, &a) && eclk_mhz(key, now, &b)) {
        snprintf(wo, wn, "about %.1f MHz", a);
        snprintf(no, nn, "about %.1f MHz", b);
    }
}

static const char *kind_word(int kind)
{
    switch (kind) {
    case BC_SETTING: return "setting";
    case BC_IDENTITY: return "identity";
    case BC_MEASURED: return "measured";
    default: return "software";
    }
}

static const char *state_word(int st) { return st == BC_D_ADDED ? "added" : st == BC_D_REMOVED ? "removed" : "changed"; }

static int has_key(const bc_diffs *d, const char *key)
{
    for (int i = 0; i < d->n; i++) if (!strcmp(d->d[i].key, key)) return 1;
    return 0;
}

/* one change in words: "memory speed 4800 MT/s (was 6000 MT/s)", "BIOS 1817 re-flashed (same version, new date)" */
static void phrase(const bc_snap *now, const bc_diffs *all, const bc_diff *d, char *out, size_t n)
{
    char lab[96], a[BC_VAL + 8], b[BC_VAL + 8];
    if (!strcmp(d->key, "bios.date") && d->state == BC_D_CHANGED && !has_key(all, "bios.version")) {
        const bc_item *v = now ? bc_snap_get(now, "bios.version") : NULL;
        if (v && v->ok && v->val[0]) snprintf(out, n, "BIOS %s re-flashed (same version, new date)", v->val);
        else snprintf(out, n, "BIOS re-flashed (same version, new date)");
        return;
    }
    label_in_text(d->key, lab, sizeof lab);
    shown_pair(d->key, d->was, b, sizeof b, d->now, a, sizeof a);
    if (d->state == BC_D_ADDED) snprintf(out, n, "%s %s (new)", lab, a);
    else if (d->state == BC_D_REMOVED) snprintf(out, n, "%s gone (was %s)", lab, b);
    else snprintf(out, n, "%s %s (was %s)", lab, a, b);
}

/* the notification's order: settings and measured, identity, software; within a group, the order given. A bios.date
   change next to a bios.version change is the same flash: said once */
int bc_diff_group(const bc_diff *d)
{
    int k = bc_kind_of(d->key);
    if (k < 0) k = d->kind;
    return k == BC_SETTING || k == BC_MEASURED ? 0 : k == BC_IDENTITY ? 1 : 2;
}

static void cat(char *out, size_t n, const char *s)
{
    size_t l = strlen(out);
    if (l + 1 < n) snprintf(out + l, n - l, "%s", s);
}

void bc_notify_text(const bc_snap *now, const bc_diffs *due, int end, char *title, size_t tn, char *body, size_t bn)
{
    char line[2048] = "", ph[400];
    int named = 0, more = 0, any = 0;
    if (title && tn) title[0] = 0;
    if (body && bn) body[0] = 0;
    if (!title || !tn || !body || !bn) return;
    int nd = due ? due->n : 0;
    if (end && now) {
        if (now->end.cls == BE_CLEAN) snprintf(title, tn, "How the last start-up ended");
        else snprintf(title, tn, "The last start-up did not end normally");
        be_sentence(&now->end, body, bn);
        bc_redact_journal(body, bn);   /* journal text (the waiting unit, the client, the detail): masked here, before the items join it */
    } else if (nd) snprintf(title, tn, "Settings changed since your good settings");
    for (int g = 0; g < 3; g++) {
        int first = 1;
        for (int i = 0; i < nd; i++) {
            const bc_diff *d = &due->d[i];
            if (bc_diff_group(d) != g) continue;
            if (!strcmp(d->key, "bios.date") && has_key(due, "bios.version")) continue;   /* the same flash */
            if (named >= BCR_SHOW_MAX) { more++; continue; }
            phrase(now, due, d, ph, sizeof ph);
            if (first) {
                if (any) cat(line, sizeof line, ". ");
                cat(line, sizeof line, !any ? "Changed since your good settings: " : g == 2 ? "Software: " : "");
                if (any && g != 2) { ph[0] = (char)toupper((unsigned char)ph[0]); }
            } else cat(line, sizeof line, ", ");
            cat(line, sizeof line, ph);
            first = 0;
            any = 1;
            named++;
        }
    }
    if (more) { snprintf(ph, sizeof ph, " and %d more", more); cat(line, sizeof line, ph); }
    if (any) cat(line, sizeof line, ".");
    if (line[0]) {
        if (body[0]) cat(body, bn, "\n");
        cat(body, bn, line);
    }
}

/* ---- the report item ------------------------------------------------------------------------------------------------ */
static void when(long long t, char *b, size_t n)
{
    time_t tt = (time_t)t;
    struct tm tm;
    if (t <= 0 || !localtime_r(&tt, &tm) || !strftime(b, n, "%Y-%m-%d %H:%M", &tm)) snprintf(b, n, "-");
}

/* an unreadable item's words: its own when they say so ("not read yet for this start-up", "not readable here"), else
   "not readable here (why)" */
static void why_words(const bc_item *it, char *out, size_t n)
{
    if (!strncmp(it->val, "not read", 8) || !strcmp(it->val, "card asleep")) snprintf(out, n, "%s", it->val);
    else snprintf(out, n, "not readable here (%s)", it->val[0] ? it->val : "no reason given");
}

void bc_item_words(const bc_item *it, char *out, size_t n)
{
    if (!out || !n) return;
    if (!it) { snprintf(out, n, "(none)"); return; }
    if (it->ok) shown(it->key, it->val, out, n);
    else why_words(it, out, n);
}

int bc_item_kind(const bc_item *it)
{
    if (!strcmp(it->key, "cpu.co")) return BC_SETTING;   /* the unread Curve Optimizer group */
    int k = bc_kind_of(it->key);
    return k < 0 ? it->kind : k;
}

const char *bc_kind_head(int kind)
{
    return kind == BC_SETTING ? "Settings" : kind == BC_MEASURED ? "Measured" : kind == BC_IDENTITY ? "Identity" : "Software";
}

void bc_diff_words(const bc_diffs *all, const bc_diff *d, char *lab, size_t ln, char *was, size_t wn, char *now, size_t nn,
                   char *note, size_t notn)
{
    bc_item_label(d->key, lab, ln);
    shown_pair(d->key, d->was, was, wn, d->now, now, nn);
    if (d->state == BC_D_REMOVED) snprintf(now, nn, "gone");
    if (note && notn) {
        note[0] = 0;
        if (!strcmp(d->key, "bios.date") && d->state == BC_D_CHANGED && !(all && has_key(all, "bios.version")))
            snprintf(note, notn, "same BIOS version: re-flashed");
    }
}

static const int tabs3[] = { 238, 476 };

static int any_read(const bc_snap *s, int part)   /* an item of that part was read (stored or not) */
{
    for (int i = 0; i < s->n; i++) if (s->it[i].part == part && s->it[i].ok) return 1;
    return 0;
}

static void diff_rows(srs_out *o, const bc_diffs *d)
{
    char lab[96], a[BC_VAL + 8], b[BC_VAL + 64], c[BC_VAL + 8], note[64];
    so_tabs(o, tabs3, 2);
    for (int g = 0; g < 3; g++)
        for (int i = 0; i < d->n; i++) {
            const bc_diff *x = &d->d[i];
            if (bc_diff_group(x) != g) continue;
            bc_diff_words(d, x, lab, sizeof lab, c, sizeof c, a, sizeof a, note, sizeof note);
            if (x->state == BC_D_ADDED) snprintf(b, sizeof b, "new (%s)", kind_word(x->kind));
            else snprintf(b, sizeof b, "was %s (%s)", c, kind_word(x->kind));
            if (note[0]) snprintf(b + strlen(b), sizeof b - strlen(b), "; %s", note);
            const char *cells[3] = { lab, a, b };
            so_row(o, 3, cells, (const int[]){ C_LABEL, g == 2 ? C_VALUE : C_ORANGE, C_GRAY });
        }
}

int bc_worth(const bc_diffs *d, const bc_opts *op)   /* the diffs that are worth telling (software only when wanted) */
{
    int n = 0;
    if (!d) return 0;
    for (int i = 0; i < d->n; i++) {
        int k = bc_kind_of(d->d[i].key);
        if (k < 0) continue;
        if (k == BC_SOFTWARE && !(op && op->notify_software)) continue;
        n++;
    }
    return n;
}

int bc_state_words(const bc_snap *now, const bc_snap *good, int which, char *out, size_t n)
{
    char t1[40];
    if (!out || !n) return 0;
    out[0] = 0;
    if (which == 2) {
        if (!good) { snprintf(out, n, "none yet"); return 0; }
        when(good->t_user > good->t_root ? good->t_user : good->t_root, t1, sizeof t1);
        snprintf(out, n, "marked %s", t1);
        return 1;
    }
    if (!now) return 0;
    if (which == 0) {
        when(now->t_root, t1, sizeof t1);
        if (now->parts & BC_PART_ROOT) snprintf(out, n, "read at start-up by srs-root (%s)", t1);
        else if (any_read(now, BC_PART_ROOT)) snprintf(out, n, "read now from srs-root's data, not stored yet");
        else snprintf(out, n, "not read yet for this start-up (srs-root's boot data is not there yet)");
        return (now->parts & BC_PART_ROOT) != 0;
    }
    when(now->t_user, t1, sizeof t1);
    if (now->parts & BC_PART_USER) snprintf(out, n, "read after login (%s)", t1);
    else if (any_read(now, BC_PART_USER)) snprintf(out, n, "read now, not stored yet (the login step stores them once the desktop has settled)");
    else snprintf(out, n, "not read yet");
    return (now->parts & BC_PART_USER) != 0;
}

const char *bc_end_source(const be_result *e)
{
    if (!e || (e->cls == BE_NOT_KNOWN && !e->why[0])) return NULL;
    return e->from_root ? "(from srs-root's boot data)" : "(from the system journal, read as you)";
}

void bc_not_compared_words(int n, char *out, size_t on)
{
    if (!out || !on) return;
    out[0] = 0;
    if (n > 0) snprintf(out, on, "%d item%s not compared: not readable here, or not read yet for this start-up.", n, n == 1 ? " was" : "s were");
}

void bc_redact(char *s, size_t n)
{
    char *r;
    if (!srs_redact || !s || !*s) return;
    errno = 0;
    if ((r = srs_redact_text(s))) { snprintf(s, n, "%s", r); free(r); }
    else if (errno == ENOMEM) snprintf(s, n, "%s", "[hidden: out of memory while hiding identifiers]");
}

void bc_redact_journal(char *s, size_t n)
{
    if (!srs_redact || !s || !*s) return;
    bc_redact(s, n);
    ex_redact_more(s);
}

void bc_render(struct srs_out *o, const bc_snap *now, const bc_snap *good, const bc_snap *prev, const bc_opts *op)
{
    char b[1200];
    bc_diffs *d;
    if (!o) return;
    so_head(o, "Boot Check - what changed since your good settings");
    if (!now) { so_err(o, "Boot Check: nothing was read"); return; }
    if (!(d = calloc(1, sizeof *d))) { so_err(o, "Boot Check: out of memory"); return; }
    {
        static const int tabs[] = { 238 };
        so_tabs(o, tabs, 1);
        int st = bc_state_words(now, good, 0, b, sizeof b);
        so_kv(o, "Boot settings", st ? C_VALUE : C_GRAY, b);
        st = bc_state_words(now, good, 1, b, sizeof b);
        so_kv(o, "Login settings", st ? C_VALUE : C_GRAY, b);
        st = bc_state_words(now, good, 2, b, sizeof b);
        so_kv(o, "Good settings", st ? C_VALUE : C_GRAY, b);
    }
    so_par(o);

    /* how the last start-up ended */
    so_b(o, C_DEF, "How the last start-up ended");
    so_par(o);
    be_sentence(&now->end, b, sizeof b);
    bc_redact_journal(b, sizeof b);
    {
        int c = now->end.cls == BE_NOT_KNOWN ? C_GRAY : now->end.cls == BE_CLEAN ? C_GREEN : C_RED;
        so_t(o, c, b);
        so_par(o);
    }
    if (bc_end_source(&now->end)) so_note(o, bc_end_source(&now->end));
    if (now->end.ntail > 0) {
        so_t(o, C_LABEL, "The last warnings it logged:");
        so_par(o);
        for (int i = 0; i < now->end.ntail && i < BE_TAIL; i++)
            if (now->end.tail[i][0]) {
                char l[sizeof now->end.tail[0] + 64];   /* (room for the out-of-memory notice) */
                snprintf(l, sizeof l, "%s", now->end.tail[i]);
                bc_redact_journal(l, sizeof l);
                so_m(o, C_GRAY, l);
                so_par(o);
            }
    }
    so_par(o);

    /* the changes since the good settings */
    so_b(o, C_DEF, "Changed since your good settings");
    so_par(o);
    if (!good) {
        so_t(o, C_VALUE, BCW_NO_GOOD);
        so_par(o);
        so_t(o, C_VALUE, BCW_ASK_GOOD "  sysreport-search boot-check --accept");
        so_par(o);
    } else {
        bc_compare(good, now, d);
        if (!d->n) { so_t(o, C_GREEN, BCW_SAME_GOOD); so_par(o); }
        else {
            diff_rows(o, d);
            int sw = d->n - bc_worth(d, NULL);
            if (sw && !(op && op->notify_software)) so_note(o, BCW_SOFTWARE);
        }
        if (d->unreadable) {
            bc_not_compared_words(d->unreadable, b, sizeof b);
            so_note(o, b);
        }
    }
    so_par(o);

    /* the changes since the previous start-up */
    so_b(o, C_DEF, "Changed since the previous start-up");
    so_par(o);
    if (!prev) { so_t(o, C_GRAY, BCW_NO_PREV); so_par(o); }
    else {
        bc_compare(prev, now, d);
        if (!d->n) { so_t(o, C_VALUE, BCW_SAME_PREV); so_par(o); }
        else diff_rows(o, d);
    }
    so_par(o);

    /* every item of this start-up */
    so_b(o, C_DEF, "This start-up's settings");
    so_par(o);
    {
        static const int tabs[] = { 238 };
        static const int order[] = { BC_SETTING, BC_MEASURED, BC_IDENTITY, BC_SOFTWARE };
        so_tabs(o, tabs, 1);
        for (int g = 0; g < 4; g++) {
            int first = 1;
            for (int i = 0; i < now->n; i++) {
                const bc_item *it = &now->it[i];
                if (bc_item_kind(it) != order[g]) continue;
                if (first) { so_t(o, C_GRAY, bc_kind_head(order[g])); so_par(o); first = 0; }
                char lab[96], v[BC_VAL + 64];
                bc_item_label(it->key, lab, sizeof lab);
                bc_item_words(it, v, sizeof v);
                so_kv(o, lab, it->ok ? C_VALUE : C_GRAY, v);
            }
        }
        if (!now->n) { so_t(o, C_GRAY, "Nothing was read."); so_par(o); }
    }
    free(d);
}

/* ---- the JSON -------------------------------------------------------------------------------------------------------- */
/* a string, its identifiers hidden when srs_redact is on (fail closed: not checked = not written) */
static void jstr(FILE *f, const char *s)
{
    char *r;
    if (!s) s = "";
    r = srs_redact_text(s);
    if (!r && errno == ENOMEM) { srs_json_str(f, "[hidden: out of memory while hiding identifiers]"); return; }
    srs_json_str(f, r ? r : s);
    free(r);
}

/* a string of the end object: journal text, so IP addresses and the user's name are hidden too (bc_redact_journal) */
static void jstr_j(FILE *f, const char *s)
{
    char b[1200];
    snprintf(b, sizeof b, "%s", s ? s : "");
    bc_redact_journal(b, sizeof b);
    srs_json_str(f, b);
}

static void jdiffs(FILE *f, const bc_diffs *d)
{
    char lab[96];
    fputs("{\"changes\":[", f);
    for (int i = 0; i < d->n; i++) {
        const bc_diff *x = &d->d[i];
        bc_item_label(x->key, lab, sizeof lab);
        fprintf(f, "%s{\"key\":", i ? "," : "");
        jstr(f, x->key);
        fputs(",\"label\":", f); jstr(f, lab);
        fprintf(f, ",\"kind\":\"%s\",\"state\":\"%s\",\"was\":", kind_word(x->kind), state_word(x->state));
        jstr(f, x->was);
        fputs(",\"now\":", f); jstr(f, x->now);
        fputc('}', f);
    }
    fprintf(f, "],\"not_compared\":%d}", d->unreadable);
}

static void jparts(FILE *f, int parts)
{
    fprintf(f, "[%s%s%s%s%s]", parts & BC_PART_ROOT ? "\"root\"" : "", parts & BC_PART_ROOT && parts & (BC_PART_USER | BC_PART_END) ? "," : "",
            parts & BC_PART_USER ? "\"user\"" : "", parts & BC_PART_USER && parts & BC_PART_END ? "," : "", parts & BC_PART_END ? "\"end\"" : "");
}

void bc_json(FILE *f, const bc_snap *now, const bc_snap *good, const bc_snap *prev)
{
    char b[1200], lab[96];
    bc_diffs *d;
    if (!f) return;
    if (!now || !(d = calloc(1, sizeof *d))) { fputs("{\"format\":1,\"error\":\"nothing was read\"}\n", f); return; }
    fprintf(f, "{\"format\":%d,\"this_boot\":{\"seq\":%d,\"t_root\":%lld,\"t_user\":%lld,\"stored\":", BC_FORMAT, now->seq, now->t_root, now->t_user);
    jparts(f, now->parts);
    fputs("},\"end\":{\"class\":", f);
    srs_json_str(f, be_class_key(now->end.cls));
    be_sentence(&now->end, b, sizeof b);
    fputs(",\"sentence\":", f); jstr_j(f, b);
    fputs(",\"why\":", f); jstr_j(f, now->end.why);
    fprintf(f, ",\"from_root\":%s,\"certain\":%s,\"last_us\":%lld,\"event_us\":%lld,\"notifies\":%s,\"client\":", now->end.from_root ? "true" : "false",
            now->end.certain ? "true" : "false", now->end.last_us, now->end.event_us, be_notifies(&now->end, 0) ? "true" : "false");
    jstr_j(f, now->end.client);
    fputs(",\"waiting\":", f); jstr_j(f, now->end.waiting);
    fputs(",\"detail\":", f); jstr_j(f, now->end.detail);
    fputs(",\"tail\":[", f);
    for (int i = 0; i < now->end.ntail && i < BE_TAIL; i++) { if (i) fputc(',', f); jstr_j(f, now->end.tail[i]); }
    fputs("]},\"good\":", f);
    if (good) {
        fprintf(f, "{\"t_root\":%lld,\"t_user\":%lld,\"parts\":", good->t_root, good->t_user);
        jparts(f, good->parts);
        fputs("}", f);
    } else fputs("null", f);
    fputs(",\"vs_good\":", f);
    if (good) { bc_compare(good, now, d); jdiffs(f, d); } else fputs("null", f);
    fputs(",\"vs_previous\":", f);
    if (prev) { bc_compare(prev, now, d); jdiffs(f, d); } else fputs("null", f);
    fputs(",\"items\":[", f);
    for (int i = 0; i < now->n; i++) {
        const bc_item *it = &now->it[i];
        int k = bc_kind_of(it->key);
        bc_item_label(it->key, lab, sizeof lab);
        fprintf(f, "%s{\"key\":", i ? "," : "");
        jstr(f, it->key);
        fputs(",\"label\":", f); jstr(f, lab);
        fprintf(f, ",\"kind\":\"%s\",\"part\":\"%s\",\"readable\":%s,", kind_word(k < 0 ? it->kind : k),
                it->part == BC_PART_USER ? "user" : "root", it->ok ? "true" : "false");
        fputs(it->ok ? "\"value\":" : "\"why\":", f);
        jstr(f, it->val);
        fputc('}', f);
    }
    fputs("]}\n", f);
    free(d);
}
