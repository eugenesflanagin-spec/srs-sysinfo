/* burnerd_write.c - srs-burnerd's write path (SRS 3.0 phase 3): the only code in SRS that writes to a graphics card.
 *
 * One request at a time (one lock for the whole service, held from the first check to the last read-back):
 *   1. the gates: the agreement in the settings file, a trusted limits file (read again under the lock);
 *   2. no other GPU service: Tux Burner's service (tux-burnerd) running = refused;
 *   3. the card: found by its PCI address among the cards the service itself finds under /sys/class/drm (never a path
 *      from the request), then the request's four PCI ids compared with the card's own (design 2.9, card identity);
 *   4. every check of burner_plan.c (driver range, floor, no overvolt, ceiling, suggested cap, factory power limit,
 *      LACT gate) and its write order;
 *   5. the writes: the card's pp_od_clk_voltage and hwmon power1_cap only, opened without following a link, written
 *      as the kernel's own commands; after a commit the power limit is read again and, if the commit reset it, the
 *      earlier value is written back (SMU 14 does that); a failed write-back is an error, never ignored;
 *   6. the read-back: every value the plan set must read as set. A mismatch (or a failed write) is an error, and the
 *      earlier values are put back: only values inside the limits (a value below the floor that was on the card
 *      before, for example one set by LACT, is NOT written again; the answer says so).
 * The answer lists every write, the values before and after, and why something was left as it is.
 *
 * Based on Tux Burner's service (tux-burnerd, from PenguinBurner's daemon; its gpu/amdgpu.rs): the OverDrive write,
 * the commit and the power-limit check after a commit, the read-back of the voltage offset, ported to C for SRS. Tux
 * Burner is Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek; both GPL-3.0-or-later. Changes
 * from it: one lock around the whole request; the card named by PCI address and ids; all values read back (not only
 * the voltage); a mismatch puts the earlier values back; a power limit the commit reset and that cannot be written
 * back is an error (Tux Burner only logged it); several values in one commit in the design's order; writes are
 * locked until the agreement is accepted.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_api.h"
#include "burner_card.h"
#include "burner_plan.h"
#include "burnerd_req.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* one writer at a time (design 2.9) */
static pthread_mutex_t write_lock = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    bd_buf *o;
    int first;                      /* the next write is the first in the "writes" list */
    char done[400];                 /* the writes, for the log line */
    size_t dn;
} wr_log;

static void wpath(const bd_ctx *ctx, const bc_card *g, int file, char *p, size_t n)
{
    if (file == BPF_OD) snprintf(p, n, "%s/sys/class/drm/%s/device/pp_od_clk_voltage", ctx->root, g->card);
    else snprintf(p, n, "%s/sys/class/drm/%s/device/hwmon/%s/power1_cap", ctx->root, g->card, g->hwmon);
}

/* one write of the kernel's own command text; 0 = the kernel took it, else errno */
static int write_one(const bd_ctx *ctx, const bc_card *g, int file, const char *text, wr_log *L)
{
    char p[600];
    int fd, err = 0;
    size_t l = strlen(text);
    ssize_t w;
    wpath(ctx, g, file, p, sizeof p);
    if (file == BPF_POWER && !g->hwmon[0]) err = ENOENT;
    else if ((fd = open(p, O_WRONLY | O_CLOEXEC | O_NOCTTY | O_NOFOLLOW)) < 0) err = errno;
    else {
        w = write(fd, text, l);
        if (w < 0) err = errno;
        else if ((size_t)w != l) err = EIO;
        if (close(fd) && !err) err = errno;
    }
    bd_puts(L->o, L->first ? "" : ",");
    L->first = 0;
    bd_puts(L->o, "{\"file\":");
    bd_jstr(L->o, file == BPF_OD ? "pp_od_clk_voltage" : "power1_cap");
    bd_puts(L->o, ",\"text\":");
    bd_jstr(L->o, text);
    bd_puts(L->o, ",\"result\":");
    bd_jstr(L->o, err ? strerror(err) : "ok");
    bd_puts(L->o, "}");
    if (L->dn < sizeof L->done)
        L->dn += (size_t)snprintf(L->done + L->dn, sizeof L->done - L->dn, "%s%s%s", L->dn ? ", " : "", text, err ? " (refused)" : "");
    return err;
}

/* the card again, freshly read; 0 = found. Never with wake: a card the kernel has powered down is not read (that would
   wake it, and every other sleeping card with it); the planner then refuses a change to it */
static int reread(const bd_ctx *ctx, const char *pci, bc_card *out)
{
    bc_card cards[BC_MAXGPU];
    int n = bc_cards(ctx->root, cards, BC_MAXGPU, 0), i;
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, pci)) { *out = cards[i]; return 0; }
    return -1;
}

static void values(bd_buf *o, const char *key, const bc_card *g)
{
    bd_putf(o, ",\"%s\":{", key);
    bd_jint(o, "voltage_offset_mv", g->vo_mv); bd_puts(o, ",");
    bd_jint(o, "sclk_offset_mhz", g->sclk_off_mhz); bd_puts(o, ",");
    bd_jint(o, "mclk_max_mhz", g->mclk_max_mhz); bd_puts(o, ",");
    bd_jint(o, "power_limit_w", g->cap_w);
    bd_puts(o, "}");
}

/* what the card reads that the plan did not ask for ("" = all as planned) */
static void mismatch(const bp_plan *p, const bc_card *g, char *m, size_t n)
{
    size_t o = 0;
    m[0] = 0;
#define CHK(want, got, what, unit) do { if ((want) != BC_NONE && (got) != (want) && o < n) { \
        if ((got) == BC_NONE) o += (size_t)snprintf(m + o, n - o, "%s%s reads nothing (written: %d %s)", o ? "; " : "", what, want, unit); \
        else o += (size_t)snprintf(m + o, n - o, "%s%s reads %d %s (written: %d %s)", o ? "; " : "", what, got, unit, want, unit); } } while (0)
    CHK(p->want_mclk, g->mclk_max_mhz, "memory clock", "MHz");
    CHK(p->want_sclk, g->sclk_off_mhz, "core clock offset", "MHz");
    CHK(p->want_vo, g->vo_mv, "voltage offset", "mV");
    CHK(p->want_power_w, g->cap_w, "power limit", "W");
#undef CHK
}

/* the plan's writes in order; after the commit the power limit is checked (and written back if the commit reset it
   and the plan does not set it itself). 0 = all written; else a sentence in why */
static int run_plan(const bd_ctx *ctx, const bc_card *g, const bp_plan *p, wr_log *L, char *why, size_t n)
{
    int i, err, sets_power = 0;
    for (i = 0; i < p->n; i++) if (p->w[i].file == BPF_POWER) sets_power = 1;
    for (i = 0; i < p->n; i++) {
        if ((err = write_one(ctx, g, p->w[i].file, p->w[i].text, L))) {
            snprintf(why, n, "the driver refused \"%s\" (%s)", p->w[i].text, strerror(err));
            return -1;
        }
        if (p->w[i].file == BPF_OD && !strcmp(p->w[i].text, "c") && !sets_power && g->cap_uw >= 0) {
            bc_card now;
            if (reread(ctx, g->pci, &now)) { snprintf(why, n, "the card disappeared after the commit"); return -1; }
            if (now.cap_uw != g->cap_uw) {   /* SMU 14: a commit can put the power limit back to its default */
                char t[32];
                snprintf(t, sizeof t, "%lld", g->cap_uw);
                if ((err = write_one(ctx, g, BPF_POWER, t, L))) {
                    snprintf(why, n, "the commit changed the power limit and writing it back failed (%s)", strerror(err));
                    return -1;
                }
                if (reread(ctx, g->pci, &now) || now.cap_uw != g->cap_uw) {
                    snprintf(why, n, "the commit changed the power limit and it does not read back as before (%d W)", g->cap_w);
                    return -1;
                }
            }
        }
    }
    return 0;
}

void bd_write(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_gates gt;
    bc_card before, after;
    bp_plan plan;
    const char *code = NULL;
    char msg[1200], why[600], p[400];
    struct stat sb;
    wr_log L;
    int lact, failed = 0;
    o->n = 0;
    o->full = 0;
    memset(&L, 0, sizeof L);
    L.o = o;
    L.first = 1;
    pthread_mutex_lock(&write_lock);
    memset(&gt, 0, sizeof gt);
    bp_limits_default(&gt.limits);
    gt.limits_ok = 1;
    if (ctx->gates) ctx->gates(&gt);
    if (!bd_writes_allowed(&gt, &code, msg, sizeof msg)) { bd_error(o, code, msg); goto out; }
    snprintf(p, sizeof p, "%s/run/tux-burnerd.sock", ctx->root);
    if (!stat(p, &sb)) {
        bd_error(o, "other-service", "Tux Burner's service (tux-burnerd) is running too. Two GPU services must not change the same card; "
                                     "stop it first: sudo systemctl disable --now tux-burnerd.service");
        goto out;
    }
    if (reread(ctx, rq->pci, &before)) {
        snprintf(msg, sizeof msg, "no graphics card at PCI %s", rq->pci);
        bd_error(o, "no-card", msg);
        goto out;
    }
    if (before.vendor_id != rq->vendor_id || before.device_id != rq->device_id || before.sub_vendor != rq->sub_vendor ||
        before.sub_device != rq->sub_device) {
        snprintf(msg, sizeof msg, "the card at PCI %s is not the one the request names: it is %04x:%04x (subsystem %04x:%04x), the request "
                                  "names %04x:%04x (subsystem %04x:%04x). Nothing was changed; ask gpu_capabilities again",
                 rq->pci, before.vendor_id & 0xffff, before.device_id & 0xffff, before.sub_vendor & 0xffff, before.sub_device & 0xffff,
                 rq->vendor_id & 0xffff, rq->device_id & 0xffff, rq->sub_vendor & 0xffff, rq->sub_device & 0xffff);
        bd_error(o, "wrong-card", msg);
        goto out;
    }
    lact = bc_lact_running(ctx->root);
    if (bp_make(&before, &gt.limits, &rq->want, lact, &plan, &code, msg, sizeof msg)) { bd_error(o, code, msg); goto out; }

    bd_puts(o, "{\"ok\":true,\"result\":{\"pci\":");
    bd_jstr(o, before.pci);
    bd_puts(o, ",\"card\":");
    bd_jstr(o, before.card);
    bd_putf(o, ",\"method\":\"%s\",\"lact_running\":%s,\"override_lact\":%s,\"writes\":[", bd_method_name(rq->method),
            lact ? "true" : "false", rq->want.override_lact ? "true" : "false");
    if (run_plan(ctx, &before, &plan, &L, why, sizeof why)) failed = 2;
    bd_puts(o, "]");
    if (reread(ctx, rq->pci, &after)) {
        if (!failed) { failed = 1; snprintf(why, sizeof why, "the card cannot be read after the change"); }
        after = before;
    }
    else if (!failed) {
        mismatch(&plan, &after, why, sizeof why);
        if (why[0]) failed = 1;
    }
    if (failed) {   /* the earlier values back, inside the limits only */
        bp_plan back;
        char skipped[400], rwhy[300] = "", left[300];
        bc_card fin;
        wr_log R;
        bd_buf tmp = { 0 };
        memset(&R, 0, sizeof R);
        R.o = &tmp;
        R.first = 1;
        bp_restore(&after, &before, &gt.limits, &plan, &back, skipped, sizeof skipped);
        if (back.n && run_plan(ctx, &after, &back, &R, rwhy, sizeof rwhy) == 0) { /* put back */ }
        if (reread(ctx, rq->pci, &fin)) fin = after;
        mismatch(&back, &fin, left, sizeof left);
        {
            size_t l = (size_t)snprintf(msg, sizeof msg, "the card did not take the change: %s. Another program may be changing this card.", why);
#define ADD(...) do { if (l < sizeof msg) l += (size_t)snprintf(msg + l, sizeof msg - l, __VA_ARGS__); } while (0)
            if (back.n && !rwhy[0] && !left[0]) ADD(" The earlier values were put back.");
            else if (back.n) ADD(" Putting the earlier values back did not fully work: %s%s%s.", rwhy, rwhy[0] && left[0] ? "; " : "", left);
            if (skipped[0]) ADD(" Not put back, because SRS never writes a value outside its limits: %s.", skipped);
#undef ADD
        }
        bd_buf_free(&tmp);
        bd_error(o, failed == 2 ? "write-failed" : "read-back", msg);
        snprintf(ctx->log, sizeof ctx->log, "user %u: %s on %s (PCI %s) FAILED: %s; writes: %s; put back: %s", ctx->uid,
                 bd_method_name(rq->method), before.card, before.pci, why, L.dn ? L.done : "none", R.dn ? R.done : "none");
        goto out;
    }
    values(o, "before", &before);
    values(o, "after", &after);
    bd_putf(o, ",\"changed\":%s,\"note\":", plan.n ? "true" : "false");
    bd_jstr(o, plan.note);
    bd_puts(o, "}}\n");
    if (plan.n)
        snprintf(ctx->log, sizeof ctx->log, "user %u: %s on %s (PCI %s)%s: %s; read back as written", ctx->uid, bd_method_name(rq->method),
                 before.card, before.pci, lact ? " while LACT runs (override_lact)" : "", L.done);
out:
    pthread_mutex_unlock(&write_lock);
}
