/* burnerd_boot.c - srs-burnerd's start-up profile and its guards (SRS 3.0; see burnerd_boot.h).
 *
 * Two records in the service's state folder (burnerd_session.c's rules: root's only, 0600, written whole and synced,
 * a record that is not root's alone or not well formed is removed loudly and never trusted):
 *   "boot-profile"  the start-up profile: uid, pci, ids, name, the four values ("-" = not set), state on/off, why it
 *                   is off, the boot it was last applied in (or set in: a new start-up profile applies from the next
 *                   start on), "applying" (the boot of an apply that began writing), "skip_boot" (the boot in which
 *                   the apply is skipped because the boot before it went down without a clean stop), the last outcome;
 *   "tuned"         "boot = ID" and "clean = 0|1": SRS changed a card in that boot, and whether the service was then
 *                   stopped cleanly (systemd's stop at shutdown). Read at the next start: another boot with clean = 0
 *                   = the PC went down without shutting down while SRS had changed a card.
 *
 * Tux Burner's phase 6 branch (Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek,
 * GPL-3.0-or-later; supervisor.rs, BootReplayOutcome::LactSkipped) skips its boot replay while LACT runs; that rule
 * is ported (facts, rewritten in C); the rest is new: the service never applies by itself, an unclean shutdown skips
 * the next start's apply once (the profile stays on: the owner's decision of 2026-11-28; it was turned off before), an
 * apply that never ended turns the start-up profile off, at most one apply per boot.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_boot.h"
#include "burnerd_session.h"
#include "burnerd_watch.h"
#include "burner_card.h"
#include "burner_plan.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define REC_NAME "boot-profile"
#define TUNED_NAME "tuned"
#define APPLIED_NAME "applied-card"   /* RTM review L78: the card a start-up apply wrote to in this boot (bound to the boot id) */

typedef struct {
    int have;
    unsigned uid;
    char pci[16];
    unsigned vid, did, svid, sdid;
    char name[BD_BOOT_NAME_MAX + 1];
    int v[4];                       /* voltage offset, core clock offset, highest memory clock, power limit; BC_NONE = not set */
    int on;
    char why[400];                  /* why it is off */
    char done_boot[64];             /* the boot it was applied (or set) in: no second apply in that boot */
    char applied_boot[64];          /* the boot it was last really applied in (a GPU reset of its card in that boot turns it off) */
    char applying[64];              /* an apply of that boot began writing and has not ended */
    char skip_boot[64];             /* RTM review (owner's decision 2026-11-28): the boot in which the apply is SKIPPED once, because
                                       the boot before it went down without a clean stop after SRS had changed a card; the
                                       profile stays on and applies again at the next start that follows a clean one */
    char last[400];                 /* the last outcome, in words */
    long long set_at;               /* when it was chosen (seconds since 1970) */
} bb_rec;

static pthread_mutex_t blk = PTHREAD_MUTEX_INITIALIZER;
static bb_rec R;
static int busy;                    /* an apply runs now */
static int reset_in_apply;          /* the kernel reported a GPU reset of the record's card while that apply ran */
static int off_unsaved;             /* the record is turned off in memory, but that could not be written to the state folder:
                                       it is written again at every request, and until then no note says "clean" */
static int skip_unsaved;            /* this boot's skip (skip_boot) is in memory only: the earlier boot's "tuned" note is kept
                                       (so a restart of the service in this boot skips again) until the record is written */
static int (*allowed_cb)(unsigned uid);   /* is this user still on the service's list? NULL = everybody (tests of this file alone) */
static int tuned_noted;             /* this boot's "tuned" note is written */
static int tuned_failed_logged;
static int unclean_seen;            /* this start found an earlier boot without a clean stop while SRS had changed a card (its
                                       boot id is never shown, logged or answered: RTM review L77 / L87) */
static struct {                     /* RTM review L78: the card a start-up apply wrote to in this boot. It outlives the record
                                       (a rename, Stop using / Use at start-up again clear and choose it anew while the card
                                       still runs the applied values), so a GPU reset later in this boot still turns the
                                       start-up profile off. Kept in the state folder too ("applied-card", with the boot id:
                                       the owner's call of 2026-11-28 - a restart of the service in this boot keeps it, the
                                       next boot does not use it) */
    char boot[64], pci[16];
    unsigned vid, did, svid, sdid;
} applied_card;

static void blog(int prio, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static int boot_word(const char *s);

static void applied_note(const bb_rec *r, const char *boot)   /* under blk */
{
    char t[200];
    snprintf(applied_card.boot, sizeof applied_card.boot, "%s", boot);
    snprintf(applied_card.pci, sizeof applied_card.pci, "%s", r->pci);
    applied_card.vid = r->vid; applied_card.did = r->did; applied_card.svid = r->svid; applied_card.sdid = r->sdid;
    snprintf(t, sizeof t, "boot = %s\npci = %s\nids = %04x %04x %04x %04x\n", boot, r->pci, r->vid & 0xffff, r->did & 0xffff, r->svid & 0xffff,
             r->sdid & 0xffff);
    if (bs_state_put(APPLIED_NAME, t))
        blog(4, "the note that a start-up apply wrote to the card in this boot could not be written to the state folder: a restart of the "
                "service in this boot would forget it");
}

/* under blk, at the service's start: this boot's note (another boot's, or one not well formed, is removed) */
static void applied_load(const char *boot)
{
    char buf[400], why[300], pci[16] = "", tb[64] = "", *line, *save = NULL;
    unsigned ids[4];
    int have_ids = 0, g = bs_state_get(APPLIED_NAME, buf, sizeof buf, why, sizeof why);
    if (g <= 0) { if (g < 0) { blog(3, "%s; it is removed", why); bs_state_drop(APPLIED_NAME); } return; }
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        if (!strncmp(line, "boot = ", 7) && boot_word(line + 7)) snprintf(tb, sizeof tb, "%s", line + 7);
        else if (!strncmp(line, "pci = ", 6) && bc_pci_ok(line + 6)) snprintf(pci, sizeof pci, "%s", line + 6);
        else if (!strncmp(line, "ids = ", 6) && strlen(line + 6) == 19 && sscanf(line + 6, "%4x %4x %4x %4x", &ids[0], &ids[1], &ids[2], &ids[3]) == 4) have_ids = 1;
    }
    if (!tb[0] || !pci[0] || !have_ids || strcmp(tb, boot)) { bs_state_drop(APPLIED_NAME); return; }   /* (another boot's: not used) */
    snprintf(applied_card.boot, sizeof applied_card.boot, "%s", tb);
    snprintf(applied_card.pci, sizeof applied_card.pci, "%s", pci);
    applied_card.vid = ids[0]; applied_card.did = ids[1]; applied_card.svid = ids[2]; applied_card.sdid = ids[3];
}

static void blog(int prio, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void blog(int prio, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "<%d>srs-burnerd: ", prio);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static void one_line(char *s) { for (; *s; s++) if ((unsigned char)*s < 0x20 || *s == 0x7f) *s = ' '; }

static void now_text(char *b, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(b, n, "%Y-%m-%d %H:%M UTC", &tm);
}

/* ------------------------------------------------------------------ the record */
static int rec_text(const bb_rec *r, char *b, size_t n)
{
    char v[4][16];
    int i;
    for (i = 0; i < 4; i++) { if (r->v[i] == BC_NONE) snprintf(v[i], sizeof v[i], "-"); else snprintf(v[i], sizeof v[i], "%d", r->v[i]); }
    return snprintf(b, n, "# srs-burnerd's start-up profile (written by the service; do not edit)\nuid = %u\npci = %s\nids = %04x %04x %04x %04x\n"
                    "name = %s\nvo = %s\nsclk = %s\nmclk = %s\npower = %s\nstate = %s\nwhy = %s\ndone_boot = %s\napplied_boot = %s\napplying = %s\nskip_boot = %s\n"
                    "last = %s\nset_at = %lld\n",
                    r->uid, r->pci, r->vid & 0xffff, r->did & 0xffff, r->svid & 0xffff, r->sdid & 0xffff, r->name, v[0], v[1], v[2], v[3],
                    r->on ? "on" : "off", r->why[0] ? r->why : "-", r->done_boot[0] ? r->done_boot : "-", r->applied_boot[0] ? r->applied_boot : "-",
                    r->applying[0] ? r->applying : "-", r->skip_boot[0] ? r->skip_boot : "-",
                    r->last[0] ? r->last : "-", r->set_at) >= (int)n ? -1 : 0;
}

static int num(const char *s, long lo, long hi, long *out)
{
    char *e;
    long x;
    errno = 0;
    x = strtol(s, &e, 10);
    if (errno || e == s || *e || x < lo || x > hi) return 0;
    *out = x;
    return 1;
}

static int boot_word(const char *s) { return strlen(s) >= 8 && strlen(s) < 64 && strspn(s, "0123456789abcdef-") == strlen(s); }

/* 0 = read; -1 = not well formed (why) */
static int rec_parse(char *buf, bb_rec *r, char *why, size_t n)
{
    char *line, *save = NULL;
    unsigned seen = 0;
    memset(r, 0, sizeof *r);
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *eq, *k, *v;
        size_t l;
        long x;
        if (line[0] == '#' || !line[0]) continue;
        if (!(eq = strstr(line, " = "))) { snprintf(why, n, "a line is not \"key = value\""); return -1; }
        *eq = 0;
        k = line;
        v = eq + 3;
        l = strlen(v);
#define SEEN(bit) do { if (seen & (1u << (bit))) { snprintf(why, n, "the key %s appears twice", k); return -1; } seen |= 1u << (bit); } while (0)
        if (!strcmp(k, "uid")) {   /* (unsigned long long: a user id does not fit a 32-bit long) */
            char *e;
            unsigned long long u;
            SEEN(0);
            errno = 0;
            u = strtoull(v, &e, 10);
            if (errno || e == v || *e || v[0] < '0' || v[0] > '9' || u > 4294967294ULL) goto bad;
            r->uid = (unsigned)u;
        }
        else if (!strcmp(k, "pci")) { SEEN(1); if (!bc_pci_ok(v)) goto bad; snprintf(r->pci, sizeof r->pci, "%s", v); }
        else if (!strcmp(k, "ids")) { SEEN(2); if (l != 19 || sscanf(v, "%4x %4x %4x %4x", &r->vid, &r->did, &r->svid, &r->sdid) != 4) goto bad; }
        else if (!strcmp(k, "name")) {
            SEEN(3);
            if (!l || l > BD_BOOT_NAME_MAX || strspn(v, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_.+()") != l) goto bad;
            memcpy(r->name, v, l + 1);
        } else if (!strcmp(k, "vo") || !strcmp(k, "sclk") || !strcmp(k, "mclk") || !strcmp(k, "power")) {
            int i = k[0] == 'v' ? 0 : k[0] == 's' ? 1 : k[0] == 'm' ? 2 : 3;
            static const long lo[4] = { -2000, -10000, 1, 1 }, hi[4] = { 2000, 10000, 100000, 100000 };
            SEEN(4 + i);
            if (!strcmp(v, "-")) r->v[i] = BC_NONE;
            else if (!num(v, lo[i], hi[i], &x)) goto bad;
            else r->v[i] = (int)x;
        } else if (!strcmp(k, "state")) { SEEN(8); if (strcmp(v, "on") && strcmp(v, "off")) goto bad; r->on = !strcmp(v, "on"); }
        else if (!strcmp(k, "why")) { SEEN(9); snprintf(r->why, sizeof r->why, "%s", strcmp(v, "-") ? v : ""); }
        else if (!strcmp(k, "done_boot")) { SEEN(10); if (strcmp(v, "-") && !boot_word(v)) goto bad; snprintf(r->done_boot, sizeof r->done_boot, "%s", strcmp(v, "-") ? v : ""); }
        else if (!strcmp(k, "applied_boot")) { SEEN(14); if (strcmp(v, "-") && !boot_word(v)) goto bad; snprintf(r->applied_boot, sizeof r->applied_boot, "%s", strcmp(v, "-") ? v : ""); }
        else if (!strcmp(k, "skip_boot")) { SEEN(15); if (strcmp(v, "-") && !boot_word(v)) goto bad; snprintf(r->skip_boot, sizeof r->skip_boot, "%s", strcmp(v, "-") ? v : ""); }
        else if (!strcmp(k, "applying")) { SEEN(11); if (strcmp(v, "-") && !boot_word(v)) goto bad; snprintf(r->applying, sizeof r->applying, "%s", strcmp(v, "-") ? v : ""); }
        else if (!strcmp(k, "last")) { SEEN(12); snprintf(r->last, sizeof r->last, "%s", strcmp(v, "-") ? v : ""); }
        else if (!strcmp(k, "set_at")) { SEEN(13); { char *e; errno = 0; r->set_at = strtoll(v, &e, 10); if (errno || *e || e == v) goto bad; } }
        else { snprintf(why, n, "an unknown key %s", k); return -1; }
        continue;
bad:
        snprintf(why, n, "the value of %s is not one the service writes", k);
        return -1;
#undef SEEN
    }
    if ((seen & 0x1ff) != 0x1ff) { snprintf(why, n, "a key is missing"); return -1; }
    if (r->v[0] == BC_NONE && r->v[1] == BC_NONE && r->v[2] == BC_NONE && r->v[3] == BC_NONE) { snprintf(why, n, "it sets no value"); return -1; }
    r->have = 1;
    return 0;
}

int bb_record_ok(const char *text, char *why, size_t n)
{
    bb_rec r;
    char *b = strdup(text ? text : "");
    int rc;
    if (!b) return -1;
    rc = rec_parse(b, &r, why, n);
    free(b);
    if (!rc && (!r.have || !bc_pci_ok(r.pci) || !r.name[0])) rc = -1;
    return rc;
}

static int rec_save(void)   /* under blk */
{
    char b[2048];
    if (rec_text(&R, b, sizeof b)) return -1;
    if (bs_state_put(REC_NAME, b)) { blog(3, "the start-up profile record cannot be written to the state folder: %s", strerror(errno)); return -1; }
    if (skip_unsaved) {   /* this boot's skip is on disk now: the earlier boot's note that kept it is no longer needed */
        skip_unsaved = 0;
        bs_state_drop(TUNED_NAME);
        blog(5, "the skip of the start-up profile in this start of the PC is written to the state folder now");
    }
    return 0;
}

/* under blk. last: the "last outcome" line (NULL = "turned off: WHY"). 0 = the record on disk says so too; -1 = it is
   off in memory only (the state folder could not be written): the caller keeps what would turn it off again */
static int turn_off(const char *why, const char *last)
{
    int rc;
    R.on = 0;
    snprintf(R.why, sizeof R.why, "%s", why);
    one_line(R.why);
    R.applying[0] = 0;
    if (last) snprintf(R.last, sizeof R.last, "%s", last);
    else snprintf(R.last, sizeof R.last, "turned off: %s", R.why);
    one_line(R.last);
    rc = rec_save();
    off_unsaved = rc != 0;
    blog(3, "the start-up profile \"%s\" is turned OFF until its user turns it on again: %s%s", R.name, why,
         rc ? " (this could NOT be written to the state folder)" : "");
    return rc;
}

/* under blk: the record of a user who may no longer use the service (srs-burnerd --remove --user N took them off the
   list, with or without removing the file) is nobody's: it is dropped, from memory and from the state folder, so the
   other users see none and can choose their own, and nothing writes a removed record back. Root's own stays */
static void live(void)
{
    /* a turn-off that could not be written (a full or read-only disk) is written as soon as the folder takes it */
    if (!R.have || R.on) off_unsaved = 0;
    else if (off_unsaved && !busy && !rec_save()) { off_unsaved = 0; blog(5, "the turn-off of the start-up profile \"%s\" is written to the state folder now", R.name); }
    if (!R.have) skip_unsaved = 0;
    else if (skip_unsaved && !busy) (void)rec_save();   /* (rec_save clears skip_unsaved and drops the earlier note) */
    if (!R.have || busy || R.uid == 0 || !allowed_cb || allowed_cb(R.uid)) return;
    blog(4, "the start-up profile \"%s\" was chosen by user %u, who may no longer use this service: it is removed", R.name, R.uid);
    bs_state_drop(REC_NAME);
    memset(&R, 0, sizeof R);
    off_unsaved = 0;
}

void bb_set_allowed(int (*fn)(unsigned uid)) { pthread_mutex_lock(&blk); allowed_cb = fn; pthread_mutex_unlock(&blk); }

/* ------------------------------------------------------------------ start, stop, "tuned" */
void bb_forget_all(void)
{
    pthread_mutex_lock(&blk);
    memset(&R, 0, sizeof R);
    busy = reset_in_apply = tuned_noted = tuned_failed_logged = unclean_seen = off_unsaved = skip_unsaved = 0;
    memset(&applied_card, 0, sizeof applied_card);
    pthread_mutex_unlock(&blk);
}

void bb_load(void)
{
    char buf[2048], why[300], tuned_boot[64] = "";
    const char *boot = bs_boot_id();
    int g, drop_tuned = 0;
    pthread_mutex_lock(&blk);
    memset(&R, 0, sizeof R);
    tuned_noted = 0;
    unclean_seen = 0;
    off_unsaved = skip_unsaved = 0;
    memset(&applied_card, 0, sizeof applied_card);
    if (!bs_state_disk()) { pthread_mutex_unlock(&blk); return; }
    /* 1. the "tuned" note */
    g = bs_state_get(TUNED_NAME, buf, sizeof buf, why, sizeof why);
    if (g < 0) { blog(3, "%s; it is removed", why); bs_state_drop(TUNED_NAME); }
    else if (g > 0) {
        char tb[64] = "";
        int clean = -1;
        char *line, *save = NULL;
        for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            if (!strncmp(line, "boot = ", 7) && boot_word(line + 7)) snprintf(tb, sizeof tb, "%s", line + 7);
            else if (!strcmp(line, "clean = 0")) clean = 0;
            else if (!strcmp(line, "clean = 1")) clean = 1;
        }
        if (!tb[0] || clean < 0) { blog(3, "the state folder's note \"tuned\" is not well formed; it is removed"); bs_state_drop(TUNED_NAME); }
        else if (strcmp(tb, boot)) {
            if (!clean) {
                unclean_seen = 1;
                snprintf(tuned_boot, sizeof tuned_boot, "%s", tb);
                blog(4, "the last time SRS changed a graphics card (in an earlier start of the PC), the PC went down without a clean stop of this "
                        "service (a hard reset, a freeze, a power cut?)");
            }
            drop_tuned = 1;   /* only once the turn-off below is on disk */
        } else {   /* the same boot: the service was restarted; the card may still hold SRS's values */
            tuned_noted = 1;
            if (clean) {
                char t[200];
                snprintf(t, sizeof t, "boot = %s\nclean = 0\n", boot);
                if (bs_state_put(TUNED_NAME, t)) {   /* tried again before the next write (bb_note_tuned) */
                    tuned_noted = 0;
                    blog(3, "the state folder's note \"tuned\" could not be written again after this restart: an unclean shutdown would not "
                            "be seen until the next change of a card");
                }
            }
        }
    }
    applied_load(boot);   /* (RTM review L78) */
    /* 2. the start-up profile */
    g = bs_state_get(REC_NAME, buf, sizeof buf, why, sizeof why);
    if (g < 0 || (g > 0 && rec_parse(buf, &R, why, sizeof why))) {
        blog(3, "the start-up profile record cannot be used (%s); it is removed. No start-up profile is applied until its user chooses one again", why);
        bs_state_drop(REC_NAME);
        memset(&R, 0, sizeof R);
    } else if (R.have) {
        if (R.applied_boot[0] && !strcmp(R.applied_boot, boot)) applied_note(&R, boot);   /* (a restart of the service in the boot of an apply: L78) */
        if (R.applying[0]) {
            /* (if this cannot be written, "applying" is still on disk: the next start turns it off again) */
            turn_off("the start-up apply of an earlier start began and never ended (the PC, or SRS's GPU service, stopped in the middle of it)",
                     "turned off at the service's start: an earlier start-up apply never ended");
        } else if (unclean_seen && R.on) {
            /* RTM review, the owner's decision (2026-11-28): SKIP ONCE and stay on. This start does not apply it (and says
               why); the next start that follows a clean one applies it again. A failed apply, a GPU reset after the apply,
               another card, an apply that never ended still turn it off. No boot id in the words (L77) */
            char t[64];
            int was_applied = R.applied_boot[0] && !strcmp(R.applied_boot, tuned_boot);
            now_text(t, sizeof t);
            snprintf(R.skip_boot, sizeof R.skip_boot, "%s", boot);
            snprintf(R.last, sizeof R.last, "%s: skipped in this start of the PC: the last time SRS had changed the graphics card%s, the PC went down "
                     "without shutting down (a hard reset, a freeze or a power cut). It stays on and is applied again after the next start "
                     "that follows a clean shutdown", t, was_applied ? " (with this start-up profile applied)" : "");
            one_line(R.last);
            blog(4, "the start-up profile \"%s\" is SKIPPED in this start of the PC (it stays on): the PC went down without a clean stop after SRS "
                    "had changed the card%s", R.name, was_applied ? ", in a start in which this start-up profile had been applied" : "");
            if (rec_save()) {
                skip_unsaved = 1;
                drop_tuned = 0;   /* the record on disk does not say "skipped": the note stays, so a restart in this boot skips again */
                blog(3, "the skip could not be written to the state folder: the note \"tuned\" of that start is kept, so a restart of the "
                        "service skips it again");
            }
        }
    }
    if (drop_tuned) bs_state_drop(TUNED_NAME);
    pthread_mutex_unlock(&blk);
}

void bb_clean_stop(void)
{
    char t[200];
    pthread_mutex_lock(&blk);
    live();
    if (off_unsaved) {
        /* the record on disk still says "on" although the profile was turned off: this stop is NOT noted as clean, so
           the next start turns it off (as after an unclean shutdown) instead of applying it again */
        blog(3, "the turn-off of the start-up profile could not be written to the state folder: this stop is not noted as clean, so "
                "the next start turns the start-up profile off");
    } else if (skip_unsaved) {
        blog(3, "the skip of the start-up profile could not be written to the state folder: the earlier start's note is kept, so the next "
                "start skips the start-up profile once more");
    } else if (tuned_noted && bs_state_disk()) {
        snprintf(t, sizeof t, "boot = %s\nclean = 1\n", bs_boot_id());
        if (bs_state_put(TUNED_NAME, t)) blog(3, "the clean stop could not be noted in the state folder: the next start will count this as a shutdown "
                                                 "that was not clean");
    }
    pthread_mutex_unlock(&blk);
}

int bb_note_tuned(void)
{
    char t[200];
    int rc = 0;
    pthread_mutex_lock(&blk);
    live();
    if (off_unsaved || skip_unsaved) {
        /* the profile is off (or skipped) in memory only, and an EARLIER boot's note may be what turns it off (skips it)
           at the next start (bb_load kept it): that note is not replaced by this boot's. Nothing is applied in this boot
           anyway; a change by hand in it leaves the earlier note, so the next start skips again (never less careful) */
    } else if (!tuned_noted && bs_state_disk()) {
        snprintf(t, sizeof t, "boot = %s\nclean = 0\n", bs_boot_id());
        if (!bs_state_put(TUNED_NAME, t)) tuned_noted = 1;
        else {
            if (!tuned_failed_logged++) blog(3, "cannot note in the state folder that a card is changed in this boot: an unclean shutdown "
                                                "would not be seen by the start-up profile's guard");
            if (R.have && R.on) rc = -1;   /* the guard would be blind: the caller writes nothing */
        }
    }
    pthread_mutex_unlock(&blk);
    return rc;
}

void bb_note_reset(const char *pci)
{
    if (!pci || !pci[0]) return;
    pthread_mutex_lock(&blk);
    live();   /* (a record of a user who was taken off the list is dropped here too, never written back) */
    /* (R is empty until bb_load has run, which is after the state folder and the boot's id are known) */
    if (R.have && R.on && !strcmp(R.pci, pci)) {
        if (busy) reset_in_apply = 1;   /* the apply that runs now ends first (a_apply turns it off) */
        else if (R.applied_boot[0] && !strcmp(R.applied_boot, bs_boot_id())) {
            char t[64], l[300];
            now_text(t, sizeof t);
            snprintf(l, sizeof l, "%s: turned off: the kernel reported a GPU reset after the start-up profile was applied", t);
            turn_off("the kernel reported a reset of the graphics card in a start of the PC in which the start-up profile had been applied "
                     "(a sign that its values are not stable on this card)", l);
        }
    }
    pthread_mutex_unlock(&blk);
}

int bb_remove(void)
{
    pthread_mutex_lock(&blk);
    bs_state_drop(REC_NAME);
    bs_state_drop(TUNED_NAME);
    bs_state_drop(APPLIED_NAME);
    memset(&applied_card, 0, sizeof applied_card);
    memset(&R, 0, sizeof R);
    pthread_mutex_unlock(&blk);
    return 0;
}

/* ------------------------------------------------------------------ the answers */
static void rec_json(bd_buf *o, const bb_rec *r, unsigned uid)
{
    bd_puts(o, "{\"name\":"); bd_jstr(o, r->name);
    bd_puts(o, ",\"pci\":"); bd_jstr(o, r->pci);
    bd_putf(o, ",\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\",\"subsystem_vendor_id\":\"0x%04x\",\"subsystem_device_id\":\"0x%04x\"",
            r->vid & 0xffff, r->did & 0xffff, r->svid & 0xffff, r->sdid & 0xffff);
    bd_puts(o, ",\"values\":{");
    bd_jint(o, "voltage_offset_mv", r->v[0]); bd_puts(o, ",");
    bd_jint(o, "sclk_offset_mhz", r->v[1]); bd_puts(o, ",");
    bd_jint(o, "mclk_max_mhz", r->v[2]); bd_puts(o, ",");
    bd_jint(o, "power_limit_w", r->v[3]);
    bd_putf(o, "},\"state\":\"%s\",\"why_off\":", r->on ? "on" : "off");
    bd_jstr(o, r->why);
    bd_putf(o, ",\"yours\":%s,\"done_this_boot\":%s,\"skipped_this_boot\":%s,\"last\":", r->uid == uid ? "true" : "false",
            r->done_boot[0] && !strcmp(r->done_boot, bs_boot_id()) ? "true" : "false",
            r->skip_boot[0] && !strcmp(r->skip_boot, bs_boot_id()) ? "true" : "false");
    bd_jstr(o, r->last);
    bd_puts(o, "}");
}

void bb_status_json(bd_buf *o, unsigned uid)
{
    pthread_mutex_lock(&blk);
    live();
    bd_puts(o, ",\"boot_profile\":");
    if (R.have) rec_json(o, &R, uid); else bd_puts(o, "null");
    bd_puts(o, ",\"unclean_shutdown\":");
    bd_puts(o, unclean_seen ? "{}" : "null");   /* (RTM review L87: no boot id - a UUID - in the answer) */
    pthread_mutex_unlock(&blk);
}

static int may(const bd_ctx *ctx, const bb_rec *r) { return r->uid == ctx->uid || ctx->uid == 0; }

static void outcome(bd_buf *o, unsigned uid, const char *word, const char *code, const char *msg, const char *write_answer)
{
    bd_puts(o, "{\"ok\":true,\"result\":{\"outcome\":");
    bd_jstr(o, word);
    bd_puts(o, ",\"code\":");
    if (code && code[0]) bd_jstr(o, code); else bd_puts(o, "null");
    bd_puts(o, ",\"message\":");
    bd_jstr(o, msg);
    if (write_answer && write_answer[0] == '{') {   /* the change's own answer, as the service gave it */
        size_t l = strlen(write_answer);
        while (l && (write_answer[l - 1] == '\n' || write_answer[l - 1] == '\r')) l--;
        bd_puts(o, ",\"write\":");
        {
            char *c = strndup(write_answer, l);
            if (c) { bd_puts(o, c); free(c); } else bd_puts(o, "null");
        }
    }
    pthread_mutex_lock(&blk);
    bd_puts(o, ",\"boot_profile\":");
    if (R.have) rec_json(o, &R, uid); else bd_puts(o, "null");
    pthread_mutex_unlock(&blk);
    bd_puts(o, "}}\n");
}

static int mark_applying(void *arg)   /* bd_write, under the write lock, right before the first write */
{
    int rc;
    (void)arg;
    pthread_mutex_lock(&blk);
    snprintf(R.applying, sizeof R.applying, "%s", bs_boot_id());
    rc = rec_save();
    pthread_mutex_unlock(&blk);
    return rc;
}

/* refusals that pass by themselves: the start-up profile is skipped this time, not turned off */
static int passing(const char *code)
{
    static const char *const p[] = { "busy", "reset-wait", "asleep", "lact-running", "other-service", "session-active", "session-returning",
                                     "no-agreement", "bad-limits", "state-unwritable",
                                     "fan-staged", NULL };   /* (3.0 phase 10 triple check: until the fan is put back - skipped, never turned off) */
    int i;
    for (i = 0; p[i]; i++) if (!strcmp(code, p[i])) return 1;
    return 0;
}

static void a_set(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_gates g;
    bc_card cards[BC_MAXGPU];
    bp_plan plan;
    bp_want w = rq->want;
    const char *code = NULL;
    char msg[1200];
    int n, i, found = -1;
    if (!bs_state_disk()) { bd_error(o, "state-unwritable", "the GPU service's state folder cannot be used, so it cannot keep a start-up profile"); return; }
    /* said at once (the card's files below may be held by the apply that runs: the answer would only come after it,
       and would then replace the record that was just applied without a word) */
    pthread_mutex_lock(&blk);
    i = busy;
    pthread_mutex_unlock(&blk);
    if (i) { bd_error(o, "busy", "the start-up profile is being applied right now; try again in a moment"); return; }
    memset(&g, 0, sizeof g);
    bp_limits_default(&g.limits);
    g.limits_ok = 1;
    if (ctx->gates) ctx->gates(&g);
    if (!bd_writes_allowed(&g, &code, msg, sizeof msg)) { bd_error(o, code, msg); return; }
    if (w.override_lact || w.past_suggested_cap || w.above_factory_power) { bd_error(o, "bad-request", "a start-up profile takes no confirmation flags"); return; }
    n = bc_cards(ctx->root, cards, BC_MAXGPU, 0);
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, rq->pci)) found = i;
    if (found < 0) { snprintf(msg, sizeof msg, "no graphics card at PCI %s", rq->pci); bd_error(o, "no-card", msg); return; }
    if (cards[found].vendor_id != rq->vendor_id || cards[found].device_id != rq->device_id || cards[found].sub_vendor != rq->sub_vendor ||
        cards[found].sub_device != rq->sub_device) {
        bd_error(o, "wrong-card", "the card at that PCI address is not the one the request names (its four PCI ids differ); nothing was kept");
        return;
    }
    if (cards[found].vendor_id == 0x10de) {   /* (3.0) NVIDIA support is untested: never applied on its own at start-up */
        bd_error(o, "not-supported", "a start-up profile is for AMD cards only in this version: SRS's NVIDIA support is untested on real cards, "
                                     "and SRS never applies untested settings by itself when the PC starts. Nothing was kept");
        return;
    }
    /* (3.0, "follow the moved floor") the suggested floor of the service's own limits: -110 mV, or the administrator's floor
       when it was moved deeper (bp_limits_parse) */
    if (w.has_vo && w.vo_mv < g.limits.suggested_floor_mv) {
        snprintf(msg, sizeof msg, "a start-up profile's voltage offset is never deeper than the suggested floor (%d mV); %+d mV was asked. Nothing was kept",
                 g.limits.suggested_floor_mv, w.vo_mv);
        bd_error(o, "below-suggested-floor", msg);
        return;
    }
    /* the same checks as the apply will make, with NO confirmation flag and no "test anyway": a value past a rated
       limit (power above factory, a clock above the suggested cap) is refused here already. LACT running now does not
       matter (the start-up apply is skipped while it runs), nor a value another program left in the card's table
       (checked again at every apply) */
    if (bp_make(&cards[found], &g.limits, &w, 0, &plan, &code, msg, sizeof msg) && strcmp(code, "foreign-value")) {
        char m2[1400];
        snprintf(m2, sizeof m2, "this cannot be a start-up profile: %s", msg);
        bd_error(o, code, m2);
        return;
    }
    pthread_mutex_lock(&blk);
    if (busy) { pthread_mutex_unlock(&blk); bd_error(o, "busy", "the start-up profile is being applied right now; try again in a moment"); return; }
    live();
    if (R.have && !may(ctx, &R)) { pthread_mutex_unlock(&blk); bd_error(o, "not-yours", "another user's start-up profile is kept; only that user (or root) can change it"); return; }
    memset(&R, 0, sizeof R);
    off_unsaved = 0;
    R.have = 1;
    R.uid = ctx->uid;
    snprintf(R.pci, sizeof R.pci, "%s", rq->pci);
    R.vid = rq->vendor_id; R.did = rq->device_id; R.svid = rq->sub_vendor; R.sdid = rq->sub_device;
    snprintf(R.name, sizeof R.name, "%s", rq->name);
    R.v[0] = w.has_vo ? w.vo_mv : BC_NONE;
    R.v[1] = w.has_sclk ? w.sclk_off_mhz : BC_NONE;
    R.v[2] = w.has_mclk ? w.mclk_max_mhz : BC_NONE;
    R.v[3] = w.has_power ? w.power_w : BC_NONE;
    R.on = 1;
    snprintf(R.done_boot, sizeof R.done_boot, "%s", bs_boot_id());   /* from the next start on: nothing is applied now */
    if (applied_card.boot[0] && !strcmp(applied_card.boot, bs_boot_id()) && !strcmp(applied_card.pci, R.pci) && applied_card.vid == R.vid &&
        applied_card.did == R.did && applied_card.svid == R.svid && applied_card.sdid == R.sdid)
        /* RTM review L78: a start-up apply wrote to this card in this boot (before a rename, Stop using / Use at start-up):
           it still runs those values, so a GPU reset of it later in this boot still turns the start-up profile off */
        snprintf(R.applied_boot, sizeof R.applied_boot, "%s", bs_boot_id());
    R.set_at = (long long)time(NULL);
    {
        char t[64];
        now_text(t, sizeof t);
        snprintf(R.last, sizeof R.last, "chosen %s; first applied after the next start", t);
    }
    if (rec_save()) {
        memset(&R, 0, sizeof R);
        bs_state_drop(REC_NAME);
        pthread_mutex_unlock(&blk);
        bd_error(o, "state-unwritable", "the start-up profile could not be written to the GPU service's state folder; none is kept");
        return;
    }
    pthread_mutex_unlock(&blk);
    snprintf(ctx->log, sizeof ctx->log, "user %u chose the start-up profile \"%s\" for the card at PCI %s", ctx->uid, rq->name, rq->pci);
    outcome(o, ctx->uid, "set", NULL, "kept: it is applied after the next start, once SRS asks for it from your desktop session (LACT not running)", NULL);
}

static void a_clear(bd_ctx *ctx, bd_buf *o)
{
    pthread_mutex_lock(&blk);
    if (busy) { pthread_mutex_unlock(&blk); bd_error(o, "busy", "the start-up profile is being applied right now; try again in a moment"); return; }
    live();
    if (!R.have) { pthread_mutex_unlock(&blk); outcome(o, ctx->uid, "none", NULL, "there was no start-up profile", NULL); return; }
    if (!may(ctx, &R)) { pthread_mutex_unlock(&blk); bd_error(o, "not-yours", "this start-up profile is another user's; only that user (or root) can remove it"); return; }
    bs_state_drop(REC_NAME);
    {   /* gone? (a folder that cannot be written keeps the file: after a restart the service would read it as "on") */
        char buf[2048], why[300];
        if (bs_state_disk() && bs_state_get(REC_NAME, buf, sizeof buf, why, sizeof why) != 0) {
            turn_off("its user removed it, but the record could not be removed from the state folder (a full or read-only disk?)", NULL);
            pthread_mutex_unlock(&blk);
            bd_error(o, "state-unwritable", "the start-up profile is turned OFF now, but its record could not be removed from the GPU service's state "
                                            "folder (a full or read-only disk?). The service removes or rewrites it as soon as it can; ask again "
                                            "then (burner startup off). Nothing on the card was changed");
            return;
        }
    }
    snprintf(ctx->log, sizeof ctx->log, "user %u removed the start-up profile \"%s\"", ctx->uid, R.name);
    memset(&R, 0, sizeof R);
    off_unsaved = 0;
    pthread_mutex_unlock(&blk);
    outcome(o, ctx->uid, "cleared", NULL, "no start-up profile is kept any more (nothing on the card was changed)", NULL);
}

/* RTM review M23: the service's own error text out of a change's answer ({"ok":false,"error":"...","code":...}), one line */
static void answer_error(const char *ans, char *b, size_t n)
{
    const char *p = ans ? strstr(ans, "\"error\":\"") : NULL;
    size_t l = 0;
    if (!n) return;
    b[0] = 0;
    if (!p) return;
    for (p += 9; *p && *p != '"' && l + 1 < n; p++) {
        if (*p == '\\' && p[1] == 'u' && p[2] && p[3] && p[4] && p[5]) { b[l++] = ' '; p += 5; continue; }   /* (a control character) */
        if (*p == '\\' && p[1]) p++;
        b[l++] = *p;
    }
    b[l] = 0;
    one_line(b);
}

/* ... and what it says became of the card after a failed change that had begun writing (the wording of bd_write), in
   a few words for the record's reason and last outcome: status, the Profiles page and the report show them */
static const char *back_words(const char *err)
{
    if (!err[0]) return "SRS cannot say from here whether the earlier values were put back: see the GPU service's log (journalctl -u srs-burnerd)";
    if (strstr(err, "NOT put back") || strstr(err, "did not fully work") || strstr(err, "Not put back"))
        return "the earlier values were NOT (fully) put back: use Go back to factory settings (sysreport-search burner restore stock) or restart "
               "the PC; the GPU service's log has the details";
    if (strstr(err, "Setting the staged values back did not work"))
        return "nothing was committed, but a value SRS staged may still wait in the driver: use Go back to factory settings (sysreport-search "
               "burner restore stock) or restart the PC";
    if (strstr(err, "The earlier values were put back")) return "the earlier values were put back (and read back)";
    if (strstr(err, "Nothing was committed")) return "nothing was committed: the card runs what it ran before";
    if (strstr(err, "nothing to put back")) return "the card's file shows nothing to put back";
    return "SRS cannot say from here whether the earlier values were put back: see the GPU service's log (journalctl -u srs-burnerd)";
}

/* a reset-kind event of this card (a GPU reset, a GPU that needs recovery, a lost NVIDIA card) that came in at or after
   since_boot_s. The reset watch notes the quiet wait before it calls bb_note_reset, so a write can be answered "not
   written: the kernel reported a GPU reset" (and the apply end) before bb_note_reset has run: the apply asks the
   watch itself, so that reset is still recorded as the reason (F3 Q1). Lost device events name no card: not counted */
static int card_reset_since(const char *pci, double since_boot_s)
{
    rw_event ev[16];
    int i, n = rw_events(ev, 16, pci, since_boot_s);
    for (i = 0; i < n; i++)
        if (ev[i].pci[0] && !strcmp(ev[i].pci, pci) &&
            (!strcmp(ev[i].kind, "gpu-reset") || !strcmp(ev[i].kind, "gpu-wedged") || !strcmp(ev[i].kind, "gpu-lost"))) return 1;
    return 0;
}

static double boot_now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_BOOTTIME, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void a_apply(bd_ctx *ctx, bd_buf *o)
{
    bd_request rq;
    bd_ctx c2;
    bd_buf wb = { NULL, 0, 0, 0 };
    bc_card cards[BC_MAXGPU];
    bb_rec r;                       /* the record as it was when this apply began (nobody changes it while busy) */
    char msg[1200], code[40] = "", t[64], l[400];
    const char *boot = bs_boot_id();
    int n, i, found = -1, ok, lact_now, reset_seen, sfl;
    double t0;
    pthread_mutex_lock(&blk);
    if (busy) { pthread_mutex_unlock(&blk); bd_error(o, "busy", "the start-up profile is being applied right now"); return; }
    live();
    if (!R.have) { pthread_mutex_unlock(&blk); outcome(o, ctx->uid, "none", NULL, "no start-up profile is kept", NULL); return; }
    if (!may(ctx, &R)) { pthread_mutex_unlock(&blk); bd_error(o, "not-yours", "the start-up profile is another user's; only that user (or root) may have it applied"); return; }
    if (!R.on) { snprintf(msg, sizeof msg, "the start-up profile is turned off: %s", R.why); pthread_mutex_unlock(&blk); outcome(o, ctx->uid, "off", NULL, msg, NULL); return; }
    if (!boot[0] || !bs_state_disk()) { pthread_mutex_unlock(&blk); outcome(o, ctx->uid, "skipped", "state-unwritable", "the GPU service's state folder cannot be used, so it cannot guard a start-up apply; skipped", NULL); return; }
    if (R.skip_boot[0] && !strcmp(R.skip_boot, boot)) {
        pthread_mutex_unlock(&blk);
        outcome(o, ctx->uid, "skipped", "unclean-shutdown", "not applied in this start of the PC: the last time SRS had changed the graphics card, the PC "
                "went down without shutting down (a hard reset, a freeze or a power cut). The start-up profile stays on and is applied again "
                "after the next start that follows a clean shutdown; nothing was changed", NULL);
        return;
    }
    if (R.done_boot[0] && !strcmp(R.done_boot, boot)) { pthread_mutex_unlock(&blk); outcome(o, ctx->uid, "already", NULL, "already done in this boot (or chosen in it): at most once per boot", NULL); return; }
    /* from here on this apply holds the record ("busy": set, clear and a second apply are answered "busy"), and the
       lock is NOT held while files under /sys, /run and /etc are read: a read that hangs does not stall status
       requests, other changes or the service's stop */
    r = R;
    busy = 1;
    reset_in_apply = 0;
    t0 = boot_now_s();
    pthread_mutex_unlock(&blk);

    /* guard 1: LACT, running now or set to start */
    lact_now = bc_lact_running(ctx->root);
    if (lact_now || bc_lact_enabled(ctx->root)) {
        now_text(t, sizeof t);
        pthread_mutex_lock(&blk);
        busy = 0;
        snprintf(R.last, sizeof R.last, "%s: skipped because LACT %s (lact-skipped)", t, lact_now ? "is running" : "is set to start");
        rec_save();
        pthread_mutex_unlock(&blk);
        blog(5, "start-up profile \"%s\" skipped: LACT runs or is set to start (lact-skipped)", r.name);
        outcome(o, ctx->uid, "lact-skipped", "lact-running", "LACT is running (or set to start), so the start-up profile was not applied: LACT controls this card", NULL);
        return;
    }
    /* guard 4: the card */
    n = bc_cards(ctx->root, cards, BC_MAXGPU, 0);
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, r.pci)) found = i;
    if (found < 0 || cards[found].vendor_id != r.vid || cards[found].device_id != r.did || cards[found].sub_vendor != r.svid || cards[found].sub_device != r.sdid) {
        pthread_mutex_lock(&blk);
        busy = 0;
        turn_off(found < 0 ? "its graphics card is no longer at its PCI address" : "the graphics card at its PCI address is another card now", NULL);
        snprintf(msg, sizeof msg, "%s", R.last);
        pthread_mutex_unlock(&blk);
        outcome(o, ctx->uid, "off", "wrong-card", msg, NULL);
        return;
    }
    /* the record is root's own file, but its values are tested again as when it was chosen: never deeper than the
       suggested floor, never a raised voltage (the planner tests the administrator's floor and the card's ranges). The
       suggested floor is that of the limits NOW (3.0, "follow the moved floor": a floor moved back up turns a deeper
       profile off). Limits that cannot be used are not judged here: the write below refuses every change with them
       (bad-limits, which passes: skipped, it stays on) */
    {
        bd_gates lg;
        memset(&lg, 0, sizeof lg);
        bp_limits_default(&lg.limits);
        lg.limits_ok = 1;
        if (ctx->gates) ctx->gates(&lg);
        sfl = lg.limits_ok ? lg.limits.suggested_floor_mv : BP_LOWEST_FLOOR_MV;
    }
    if (r.v[0] != BC_NONE && (r.v[0] < sfl || r.v[0] > 0)) {
        pthread_mutex_lock(&blk);
        busy = 0;
        snprintf(R.done_boot, sizeof R.done_boot, "%s", boot);
        snprintf(msg, sizeof msg, "its voltage offset (%+d mV) is not one a start-up profile may hold (0 to %d mV)", r.v[0], sfl);
        turn_off(msg, NULL);
        pthread_mutex_unlock(&blk);
        outcome(o, ctx->uid, "off", "below-suggested-floor", msg, NULL);
        return;
    }
    memset(&rq, 0, sizeof rq);
    rq.method = BDM_APPLY_SETTINGS;
    snprintf(rq.pci, sizeof rq.pci, "%s", r.pci);
    rq.has_pci = 1;
    rq.vendor_id = r.vid; rq.device_id = r.did; rq.sub_vendor = r.svid; rq.sub_device = r.sdid;
    if (r.v[0] != BC_NONE) { rq.want.has_vo = 1; rq.want.vo_mv = r.v[0]; }
    if (r.v[1] != BC_NONE) { rq.want.has_sclk = 1; rq.want.sclk_off_mhz = r.v[1]; }
    if (r.v[2] != BC_NONE) { rq.want.has_mclk = 1; rq.want.mclk_max_mhz = r.v[2]; }
    if (r.v[3] != BC_NONE) { rq.want.has_power = 1; rq.want.power_w = r.v[3]; }

    /* an ordinary change: every check of bd_write, no "test anyway", no confirmation flag, no session (an open tuning
       session holds its card) */
    c2 = *ctx;
    c2.internal = 0;
    c2.before_writes = mark_applying;
    c2.before_arg = NULL;
    c2.writes_started = c2.writes_reached = c2.unreached_err = 0;
    bd_write(&c2, &rq, &wb);
    ok = wb.b && !strncmp(wb.b, "{\"ok\":true", 10);
    if (!ok && wb.b) {
        const char *k = strstr(wb.b, "\"code\":\"");
        if (k) { size_t cl = strcspn(k + 8, "\""); snprintf(code, sizeof code, "%.*s", (int)(cl < sizeof code - 1 ? cl : sizeof code - 1), k + 8); }
    }
    if (!ok && !wb.b) snprintf(code, sizeof code, "too-long");

    pthread_mutex_lock(&blk);
    busy = 0;
    /* (the watch's own record too: a reset that ended the write may reach bb_note_reset only after this) */
    reset_seen = reset_in_apply || card_reset_since(r.pci, t0);
    reset_in_apply = 0;
    R.applying[0] = 0;
    now_text(t, sizeof t);
    if (ok || c2.writes_started) applied_note(&r, boot);   /* (L78) */
    if (ok && reset_seen) {   /* written, but the kernel reported a GPU reset of this card meanwhile */
        snprintf(R.done_boot, sizeof R.done_boot, "%s", boot);
        snprintf(R.applied_boot, sizeof R.applied_boot, "%s", boot);
        snprintf(ctx->log, sizeof ctx->log, "start-up profile \"%s\" (user %u) applied, then turned off (a GPU reset meanwhile): %s", r.name, ctx->uid, c2.log);
        snprintf(l, sizeof l, "%s: applied, then turned off: the kernel reported a GPU reset during the start-up apply", t);
        turn_off("the kernel reported a reset of the graphics card while the start-up profile was being applied", l);
        pthread_mutex_unlock(&blk);
        outcome(o, ctx->uid, "applied", "gpu-reset", "the start-up profile was applied, but the kernel reported a GPU reset of the card meanwhile: "
                                                     "it is turned OFF now (go back to factory settings if the card misbehaves)", wb.b);
    } else if (ok) {
        snprintf(R.done_boot, sizeof R.done_boot, "%s", boot);
        snprintf(R.applied_boot, sizeof R.applied_boot, "%s", boot);
        snprintf(R.last, sizeof R.last, "applied %s", t);
        rec_save();
        pthread_mutex_unlock(&blk);
        /* (RTM review M23: with the change's own log line - the writes and their read-back) */
        snprintf(ctx->log, sizeof ctx->log, "start-up profile \"%s\" applied to the card at PCI %s for user %u%s%s", r.name, r.pci, ctx->uid,
                 c2.log[0] ? ": " : "", c2.log);
        outcome(o, ctx->uid, "applied", NULL, "the start-up profile was applied", wb.b);
    } else if (!c2.writes_started && passing(code)) {
        snprintf(R.last, sizeof R.last, "%s: skipped (%s); tried again at the next login of this boot", t, code);
        rec_save();
        pthread_mutex_unlock(&blk);
        outcome(o, ctx->uid, "skipped", code, "not applied this time; nothing was changed", wb.b);
    } else {
        char w[400], err[1400];
        snprintf(R.done_boot, sizeof R.done_boot, "%s", boot);
        if (c2.writes_started) {
            /* RTM review M23: what became of the card goes into the reason and the last outcome (status, the Profiles page,
               the report show them; the answer goes to an autostart job nobody sees), the change's own log line - its
               writes and what was set back - into the service's log */
            answer_error(wb.b, err, sizeof err);
            snprintf(R.applied_boot, sizeof R.applied_boot, "%s", boot);
            if (reset_seen)   /* the reset is the reason, whatever the write answered (F3 Q1) */
                snprintf(w, sizeof w, "the kernel reported a reset of the graphics card while the start-up profile was being applied, "
                                      "so the apply did not finish (%s); %s", code[0] ? code : "error", back_words(err));
            else snprintf(w, sizeof w, "the start-up apply failed (%s); %s", code[0] ? code : "error", back_words(err));
        }
        else snprintf(w, sizeof w, "the start-up apply was refused (%s) and would be refused again", code[0] ? code : "error");
        snprintf(l, sizeof l, "%s: %s; turned off", t, w);
        turn_off(w, l);
        pthread_mutex_unlock(&blk);
        if (c2.log[0]) snprintf(ctx->log, sizeof ctx->log, "start-up profile \"%s\" (user %u) %s: %s", r.name, ctx->uid,
                                c2.writes_started ? "FAILED and is turned off" : "refused and turned off", c2.log);
        outcome(o, ctx->uid, c2.writes_started ? "failed" : "off", code, w, wb.b);
    }
    bd_buf_free(&wb);
}

void bb_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    if (rq->method == BDM_BOOT_SET) a_set(ctx, rq, o);
    else if (rq->method == BDM_BOOT_CLEAR) a_clear(ctx, o);
    else a_apply(ctx, o);
}
