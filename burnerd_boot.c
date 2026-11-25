/* burnerd_boot.c - srs-burnerd's start-up profile and its guards (SRS 3.0; see burnerd_boot.h).
 *
 * Two records in the service's state folder (burnerd_session.c's rules: root's only, 0600, written whole and synced,
 * a record that is not root's alone or not well formed is removed loudly and never trusted):
 *   "boot-profile"  the start-up profile: uid, pci, ids, name, the four values ("-" = not set), state on/off, why it
 *                   is off, the boot it was last applied in (or set in: a new start-up profile applies from the next
 *                   start on), "applying" (the boot of an apply that began writing), the last outcome;
 *   "tuned"         "boot = ID" and "clean = 0|1": SRS changed a card in that boot, and whether the service was then
 *                   stopped cleanly (systemd's stop at shutdown). Read at the next start: another boot with clean = 0
 *                   = the PC went down without shutting down while SRS had changed a card.
 *
 * Tux Burner's phase 6 branch (Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek,
 * GPL-3.0-or-later; supervisor.rs, BootReplayOutcome::LactSkipped) skips its boot replay while LACT runs; that rule
 * is ported (facts, rewritten in C); the rest is new: the service never applies by itself, an unclean shutdown or an
 * apply that never ended turns the start-up profile off, at most one apply per boot.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_boot.h"
#include "burnerd_session.h"
#include "burner_card.h"
#include "burner_plan.h"

#include <dirent.h>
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
    char applying[64];              /* an apply of that boot began writing and has not ended */
    char last[400];                 /* the last outcome, in words */
    long long set_at;               /* when it was chosen (seconds since 1970) */
} bb_rec;

static pthread_mutex_t blk = PTHREAD_MUTEX_INITIALIZER;
static bb_rec R;
static int busy;                    /* an apply runs now */
static int tuned_noted;             /* this boot's "tuned" note is written */
static int tuned_failed_logged;
static int unclean_seen;            /* this start found an earlier boot without a clean stop while SRS had changed a card */
static char unclean_boot[64];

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
                    "name = %s\nvo = %s\nsclk = %s\nmclk = %s\npower = %s\nstate = %s\nwhy = %s\ndone_boot = %s\napplying = %s\nlast = %s\nset_at = %lld\n",
                    r->uid, r->pci, r->vid & 0xffff, r->did & 0xffff, r->svid & 0xffff, r->sdid & 0xffff, r->name, v[0], v[1], v[2], v[3],
                    r->on ? "on" : "off", r->why[0] ? r->why : "-", r->done_boot[0] ? r->done_boot : "-", r->applying[0] ? r->applying : "-",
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
        if (!strcmp(k, "uid")) { SEEN(0); if (!num(v, 0, 4294967294L, &x)) goto bad; r->uid = (unsigned)x; }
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
    return 0;
}

static void turn_off(const char *why)   /* under blk */
{
    R.on = 0;
    snprintf(R.why, sizeof R.why, "%s", why);
    one_line(R.why);
    R.applying[0] = 0;
    rec_save();
    blog(3, "the start-up profile \"%s\" is turned OFF until its user turns it on again: %s", R.name, why);
}

/* ------------------------------------------------------------------ start, stop, "tuned" */
void bb_forget_all(void)
{
    pthread_mutex_lock(&blk);
    memset(&R, 0, sizeof R);
    busy = tuned_noted = tuned_failed_logged = unclean_seen = 0;
    unclean_boot[0] = 0;
    pthread_mutex_unlock(&blk);
}

void bb_load(void)
{
    char buf[2048], why[300];
    const char *boot = bs_boot_id();
    int g;
    pthread_mutex_lock(&blk);
    memset(&R, 0, sizeof R);
    tuned_noted = 0;
    unclean_seen = 0;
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
                snprintf(unclean_boot, sizeof unclean_boot, "%s", tb);
                blog(4, "the last time SRS changed a graphics card (boot %s), the PC went down without a clean stop of this service (a hard reset, "
                        "a freeze, a power cut?)", tb);
            }
            bs_state_drop(TUNED_NAME);
        } else {   /* the same boot: the service was restarted; the card may still hold SRS's values */
            tuned_noted = 1;
            if (clean) { char t[200]; snprintf(t, sizeof t, "boot = %s\nclean = 0\n", boot); bs_state_put(TUNED_NAME, t); }
        }
    }
    /* 2. the start-up profile */
    g = bs_state_get(REC_NAME, buf, sizeof buf, why, sizeof why);
    if (g < 0 || (g > 0 && rec_parse(buf, &R, why, sizeof why))) {
        blog(3, "the start-up profile record cannot be used (%s); it is removed. No start-up profile is applied until its user chooses one again", why);
        bs_state_drop(REC_NAME);
        memset(&R, 0, sizeof R);
    } else if (R.have) {
        if (R.applying[0]) {
            turn_off("the start-up apply of an earlier start began and never ended (the PC, or SRS's GPU service, stopped in the middle of it)");
            snprintf(R.last, sizeof R.last, "turned off at the service's start: an earlier start-up apply never ended");
            rec_save();
        } else if (unclean_seen && R.on) {
            char w[300];
            snprintf(w, sizeof w, "the PC went down without shutting down (a hard reset, a freeze or a power cut) after SRS had changed the graphics card "
                                  "(boot %.40s)", unclean_boot);
            turn_off(w);
            snprintf(R.last, sizeof R.last, "turned off at the service's start: the PC did not shut down cleanly");
            rec_save();
        }
    }
    pthread_mutex_unlock(&blk);
}

void bb_clean_stop(void)
{
    char t[200];
    pthread_mutex_lock(&blk);
    if (tuned_noted && bs_state_disk()) {
        snprintf(t, sizeof t, "boot = %s\nclean = 1\n", bs_boot_id());
        if (bs_state_put(TUNED_NAME, t)) blog(3, "the clean stop could not be noted in the state folder: the next start will count this as a shutdown "
                                                 "that was not clean");
    }
    pthread_mutex_unlock(&blk);
}

void bb_note_tuned(void)
{
    char t[200];
    pthread_mutex_lock(&blk);
    if (!tuned_noted && bs_state_disk()) {
        snprintf(t, sizeof t, "boot = %s\nclean = 0\n", bs_boot_id());
        if (!bs_state_put(TUNED_NAME, t)) tuned_noted = 1;
        else if (!tuned_failed_logged++) blog(3, "cannot note in the state folder that a card was changed in this boot: an unclean shutdown "
                                                 "will not be seen by the start-up profile's guard");
    }
    pthread_mutex_unlock(&blk);
}

int bb_remove(void)
{
    pthread_mutex_lock(&blk);
    bs_state_drop(REC_NAME);
    bs_state_drop(TUNED_NAME);
    memset(&R, 0, sizeof R);
    pthread_mutex_unlock(&blk);
    return 0;
}

/* ------------------------------------------------------------------ LACT, now or at the next start */
static int lact_enabled(const char *root)
{
    char d[400], p[700];
    DIR *dir;
    struct dirent *e;
    struct stat st;
    int found = 0;
    snprintf(d, sizeof d, "%s/etc/systemd/system", root);
    if (!(dir = opendir(d))) return errno != ENOENT;   /* cannot be read: counted as enabled (skip; never applied blind) */
    while (!found && (e = readdir(dir))) {
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 6, ".wants")) continue;
        snprintf(p, sizeof p, "%s/%s/lactd.service", d, e->d_name);
        if (!lstat(p, &st)) found = 1;
    }
    closedir(dir);
    return found;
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
    bd_putf(o, ",\"yours\":%s,\"done_this_boot\":%s,\"last\":", r->uid == uid ? "true" : "false",
            r->done_boot[0] && !strcmp(r->done_boot, bs_boot_id()) ? "true" : "false");
    bd_jstr(o, r->last);
    bd_puts(o, "}");
}

void bb_status_json(bd_buf *o, unsigned uid)
{
    pthread_mutex_lock(&blk);
    bd_puts(o, ",\"boot_profile\":");
    if (R.have) rec_json(o, &R, uid); else bd_puts(o, "null");
    bd_puts(o, ",\"unclean_shutdown\":");
    if (unclean_seen) { bd_puts(o, "{\"boot\":"); bd_jstr(o, unclean_boot); bd_puts(o, "}"); }
    else bd_puts(o, "null");
    pthread_mutex_unlock(&blk);
}

static int may(const bd_ctx *ctx, const bb_rec *r) { return r->uid == ctx->uid || ctx->uid == 0; }

static void outcome(bd_buf *o, const char *word, const char *code, const char *msg, const char *write_answer)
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
    if (R.have) rec_json(o, &R, 0); else bd_puts(o, "null");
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
                                     "no-agreement", "bad-limits", "state-unwritable", NULL };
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
    if (w.has_vo && w.vo_mv < BP_SUGGESTED_FLOOR_MV) {
        snprintf(msg, sizeof msg, "a start-up profile's voltage offset is never deeper than the suggested floor (%d mV); %+d mV was asked. Nothing was kept",
                 BP_SUGGESTED_FLOOR_MV, w.vo_mv);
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
    if (R.have && !may(ctx, &R)) { pthread_mutex_unlock(&blk); bd_error(o, "not-yours", "another user's start-up profile is kept; only that user (or root) can change it"); return; }
    memset(&R, 0, sizeof R);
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
    outcome(o, "set", NULL, "kept: it is applied after the next start, once SRS asks for it from your desktop session (LACT not running)", NULL);
}

static void a_clear(bd_ctx *ctx, bd_buf *o)
{
    pthread_mutex_lock(&blk);
    if (busy) { pthread_mutex_unlock(&blk); bd_error(o, "busy", "the start-up profile is being applied right now; try again in a moment"); return; }
    if (!R.have) { pthread_mutex_unlock(&blk); outcome(o, "none", NULL, "there was no start-up profile", NULL); return; }
    if (!may(ctx, &R)) { pthread_mutex_unlock(&blk); bd_error(o, "not-yours", "this start-up profile is another user's; only that user (or root) can remove it"); return; }
    snprintf(ctx->log, sizeof ctx->log, "user %u removed the start-up profile \"%s\"", ctx->uid, R.name);
    memset(&R, 0, sizeof R);
    bs_state_drop(REC_NAME);
    pthread_mutex_unlock(&blk);
    outcome(o, "cleared", NULL, "no start-up profile is kept any more (nothing on the card was changed)", NULL);
}

static void a_apply(bd_ctx *ctx, bd_buf *o)
{
    bd_request rq;
    bd_ctx c2;
    bd_buf wb = { NULL, 0, 0, 0 };
    bc_card cards[BC_MAXGPU];
    char msg[1200], code[40] = "", t[64];
    const char *boot = bs_boot_id();
    int n, i, found = -1, ok;
    pthread_mutex_lock(&blk);
    if (busy) { pthread_mutex_unlock(&blk); bd_error(o, "busy", "the start-up profile is being applied right now"); return; }
    if (!R.have) { pthread_mutex_unlock(&blk); outcome(o, "none", NULL, "no start-up profile is kept", NULL); return; }
    if (!may(ctx, &R)) { pthread_mutex_unlock(&blk); bd_error(o, "not-yours", "the start-up profile is another user's; only that user (or root) may have it applied"); return; }
    if (!R.on) { snprintf(msg, sizeof msg, "the start-up profile is turned off: %s", R.why); pthread_mutex_unlock(&blk); outcome(o, "off", NULL, msg, NULL); return; }
    if (!boot[0] || !bs_state_disk()) { pthread_mutex_unlock(&blk); outcome(o, "skipped", "state-unwritable", "the GPU service's state folder cannot be used, so it cannot guard a start-up apply; skipped", NULL); return; }
    if (R.done_boot[0] && !strcmp(R.done_boot, boot)) { pthread_mutex_unlock(&blk); outcome(o, "already", NULL, "already done in this boot (or chosen in it): at most once per boot", NULL); return; }
    /* guard 1: LACT, running now or set to start */
    if (bc_lact_running(ctx->root) || lact_enabled(ctx->root)) {
        now_text(t, sizeof t);
        snprintf(R.last, sizeof R.last, "%s: skipped because LACT %s (lact-skipped)", t, bc_lact_running(ctx->root) ? "is running" : "is set to start");
        rec_save();
        pthread_mutex_unlock(&blk);
        blog(5, "start-up profile \"%s\" skipped: LACT runs or is set to start (lact-skipped)", R.name);
        outcome(o, "lact-skipped", "lact-running", "LACT is running (or set to start), so the start-up profile was not applied: LACT controls this card", NULL);
        return;
    }
    /* guard 4: the card */
    n = bc_cards(ctx->root, cards, BC_MAXGPU, 0);
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, R.pci)) found = i;
    if (found < 0 || cards[found].vendor_id != R.vid || cards[found].device_id != R.did || cards[found].sub_vendor != R.svid || cards[found].sub_device != R.sdid) {
        turn_off(found < 0 ? "its graphics card is no longer at its PCI address" : "the graphics card at its PCI address is another card now");
        snprintf(R.last, sizeof R.last, "turned off: %s", R.why);
        rec_save();
        snprintf(msg, sizeof msg, "%s", R.last);
        pthread_mutex_unlock(&blk);
        outcome(o, "off", "wrong-card", msg, NULL);
        return;
    }
    memset(&rq, 0, sizeof rq);
    rq.method = BDM_APPLY_SETTINGS;
    snprintf(rq.pci, sizeof rq.pci, "%s", R.pci);
    rq.has_pci = 1;
    rq.vendor_id = R.vid; rq.device_id = R.did; rq.sub_vendor = R.svid; rq.sub_device = R.sdid;
    if (R.v[0] != BC_NONE) { rq.want.has_vo = 1; rq.want.vo_mv = R.v[0]; }
    if (R.v[1] != BC_NONE) { rq.want.has_sclk = 1; rq.want.sclk_off_mhz = R.v[1]; }
    if (R.v[2] != BC_NONE) { rq.want.has_mclk = 1; rq.want.mclk_max_mhz = R.v[2]; }
    if (R.v[3] != BC_NONE) { rq.want.has_power = 1; rq.want.power_w = R.v[3]; }
    busy = 1;
    pthread_mutex_unlock(&blk);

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
        if (k) { size_t l = strcspn(k + 8, "\""); snprintf(code, sizeof code, "%.*s", (int)(l < sizeof code - 1 ? l : sizeof code - 1), k + 8); }
    }
    if (!ok && !wb.b) snprintf(code, sizeof code, "too-long");

    pthread_mutex_lock(&blk);
    busy = 0;
    R.applying[0] = 0;
    now_text(t, sizeof t);
    if (ok) {
        snprintf(R.done_boot, sizeof R.done_boot, "%s", boot);
        snprintf(R.last, sizeof R.last, "applied %s", t);
        rec_save();
        pthread_mutex_unlock(&blk);
        snprintf(ctx->log, sizeof ctx->log, "start-up profile \"%s\" applied to the card at PCI %s for user %u", R.name, R.pci, ctx->uid);
        outcome(o, "applied", NULL, "the start-up profile was applied", wb.b);
    } else if (!c2.writes_started && passing(code)) {
        snprintf(R.last, sizeof R.last, "%s: skipped (%s); tried again at the next login of this boot", t, code);
        rec_save();
        pthread_mutex_unlock(&blk);
        outcome(o, "skipped", code, "not applied this time; nothing was changed", wb.b);
    } else {
        char w[300];
        snprintf(R.done_boot, sizeof R.done_boot, "%s", boot);
        if (c2.writes_started) snprintf(w, sizeof w, "the start-up apply failed (%s)", code[0] ? code : "error");
        else snprintf(w, sizeof w, "the start-up apply was refused (%s) and would be refused again", code[0] ? code : "error");
        turn_off(w);
        snprintf(R.last, sizeof R.last, "%s: %s; turned off", t, w);
        rec_save();
        pthread_mutex_unlock(&blk);
        outcome(o, c2.writes_started ? "failed" : "off", code, w, wb.b);
    }
    bd_buf_free(&wb);
}

void bb_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    if (rq->method == BDM_BOOT_SET) a_set(ctx, rq, o);
    else if (rq->method == BDM_BOOT_CLEAR) a_clear(ctx, o);
    else a_apply(ctx, o);
}
