/* burnerd_nvidia.c - srs-burnerd's write path for an NVIDIA card (SRS 3.0), through NVML (burner_nvml.c).
 *
 * UNTESTED ON REAL HARDWARE: no NVIDIA card was ever used; every test runs against tests/nvml_stub.c, a stand-in for NVML
 * and NVAPI. Please report what you see on a real card.
 *
 * bd_write (burnerd_write.c) runs the SAME first checks for every card before it comes here: the agreement and the
 * limits file, one writer at a time, the tuning session's gate, the quiet wait after a reset, no other GPU service
 * (Tux Burner's, CoreCtrl's helper), the card found among the service's own list and held open, its PCI address and
 * four ids. Then, for an NVIDIA card (bd_nv_write):
 *   1. no other NVIDIA tuning tool: GreenWithEnvy ("gwe") or nvidia-settings running = refused ("other-service"; a
 *      process list that cannot be read refuses too);
 *   2. every check of burner_nvplan.c (NVML's ranges, SRS's NVIDIA limits, the typed confirmation past +150 MHz, never a
 *      power limit above factory, the clock lock inside the supported clocks, the LACT gate) and its order;
 *   3. NVML opens the card by its PCI address; NVML's own PCI ids must be the kernel's ("wrong-card"); its UUID is noted
 *      (in memory only) and compared before every write, as are the card's sleep state and the reset watch;
 *   4. an offset change is refused while the card's curve is shaped by another program (its points carry offsets of their
 *      own: "curve-shaped"), because a coarse offset write can wipe that shape; a curve that cannot be read is said;
 *   5. the writes, one NVML call each, in the planner's order; then everything is read back through NVML (offsets, power
 *      limit). A clock lock CANNOT be read back (NVML has no call for it): the service keeps its own record of the lock it
 *      set (memory and its state folder, this boot only) and says so;
 *   6. a failure puts back what was there before - only values inside the limits; "back to factory settings" tries every
 *      step and is never undone.
 * Every answer has the same shape as the AMD one (writes, before, after, note).
 *
 * Based on Tux Burner's service (tux-burnerd, gpu/backend.rs; Copyright (C) 2026 Eugene Flanagin, a fork of
 * PenguinBurner by jpietek; both GPL-3.0-or-later), facts only (see burner_nvml.c). Everything else is SRS's own.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_nvidia.h"
#include "burnerd_boot.h"
#include "burnerd_session.h"
#include "burnerd_watch.h"
#include "burner_nvml.h"
#include "burner_nvplan.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ SRS's own record of the clock lock it set */
static pthread_mutex_t lkl = PTHREAD_MUTEX_INITIALIZER;
static struct { int used; char pci[16]; int mn, mx; } locks[BC_MAXGPU];

static void lock_name(const char *pci, char *b, size_t n)
{
    char p[20];
    size_t i;
    snprintf(p, sizeof p, "%s", pci);
    for (i = 0; p[i]; i++) if (!isxdigit((unsigned char)p[i])) p[i] = '_';
    snprintf(b, n, "nv-lock-%s", p);
}

int bd_nv_lock_parse(char *buf, const char *boot_id, int *mn, int *mx)
{
    char boot[64] = "", *l, *sv = NULL;
    int a = -1, b = -1, seen_boot = 0, seen_a = 0, seen_b = 0;
    *mn = *mx = BC_NONE;
    for (l = strtok_r(buf, "\n", &sv); l; l = strtok_r(NULL, "\n", &sv)) {
        char k[16], v[80], *e;
        long x;
        if (l[0] == '#' || !l[0]) continue;
        if (sscanf(l, "%15s = %79s", k, v) != 2) return -1;
        if (!strcmp(k, "boot")) { if (seen_boot++ || strlen(v) >= sizeof boot) return -1; snprintf(boot, sizeof boot, "%s", v); continue; }
        if (strcmp(k, "min") && strcmp(k, "max")) return -1;
        if (v[0] < '0' || v[0] > '9') return -1;
        x = strtol(v, &e, 10);
        if (*e || x < 1 || x >= 100000) return -1;
        if (k[1] == 'i') { if (seen_a++) return -1; a = (int)x; } else { if (seen_b++) return -1; b = (int)x; }
    }
    if (!seen_boot || !seen_a || !seen_b || !boot_id || !boot_id[0] || strcmp(boot, boot_id) || b < a) return -1;
    *mn = a;
    *mx = b;
    return 0;
}

/* 1 = SRS set a lock on this card in this boot (*mn, *mx); 0 = none it knows of */
static int lock_get(const char *pci, int *mn, int *mx)
{
    char name[48], buf[256], why[200];
    int i, k = -1;
    pthread_mutex_lock(&lkl);
    for (i = 0; i < BC_MAXGPU; i++) if (locks[i].used && !strcmp(locks[i].pci, pci)) { k = i; break; }
    if (k < 0 && bs_state_disk()) {   /* a restart of the service: its record of this boot */
        lock_name(pci, name, sizeof name);
        if (bs_state_get(name, buf, sizeof buf, why, sizeof why) == 1) {
            int a = -1, b = -1;
            if (!bd_nv_lock_parse(buf, bs_boot_id(), &a, &b))
                for (i = 0; i < BC_MAXGPU; i++) if (!locks[i].used) { k = i; locks[i].used = 1; snprintf(locks[i].pci, sizeof locks[i].pci, "%s", pci); locks[i].mn = a; locks[i].mx = b; break; }
            if (k < 0) bs_state_drop(name);   /* of another boot, or not to be trusted */
        }
    }
    if (k >= 0) { *mn = locks[k].mn; *mx = locks[k].mx; }
    pthread_mutex_unlock(&lkl);
    return k >= 0;
}

static void lock_set(const char *pci, int mn, int mx)   /* mn BC_NONE = the lock was removed */
{
    char name[48], body[200];
    int i, k = -1;
    pthread_mutex_lock(&lkl);
    for (i = 0; i < BC_MAXGPU; i++) if (locks[i].used && !strcmp(locks[i].pci, pci)) { k = i; break; }
    if (mn == BC_NONE) { if (k >= 0) locks[k].used = 0; }
    else {
        if (k < 0) for (i = 0; i < BC_MAXGPU; i++) if (!locks[i].used) { k = i; break; }
        if (k < 0) k = 0;
        locks[k].used = 1;
        snprintf(locks[k].pci, sizeof locks[k].pci, "%s", pci);
        locks[k].mn = mn;
        locks[k].mx = mx;
    }
    lock_name(pci, name, sizeof name);
    if (mn == BC_NONE) bs_state_drop(name);
    else if (bs_state_disk()) {
        snprintf(body, sizeof body, "# srs-burnerd: the core clock lock SRS set on the NVIDIA card at PCI %s (NVML cannot read it back)\nboot = %s\nmin = %d\nmax = %d\n",
                 pci, bs_boot_id(), mn, mx);
        bs_state_put(name, body);
    }
    pthread_mutex_unlock(&lkl);
}

void bd_nv_forget_all(void)
{
    pthread_mutex_lock(&lkl);
    memset(locks, 0, sizeof locks);
    pthread_mutex_unlock(&lkl);
}

void bd_nv_fill(bc_card *c)
{
    int a, b;
    bn_fill(c);
    if (c->nv == 1 && lock_get(c->pci, &a, &b)) { c->nv_lock_min = a; c->nv_lock_max = b; }
}

/* ------------------------------------------------------------------ the answer's parts */
static void nv_values(bd_buf *o, const char *key, const bc_card *g)
{
    bd_putf(o, ",\"%s\":{", key);
    bd_jint(o, "sclk_offset_mhz", g->nv_core_off); bd_puts(o, ",");
    bd_jint(o, "memory_offset_mhz", g->nv_mem_off); bd_puts(o, ",");
    bd_jint(o, "power_limit_w", g->cap_w); bd_puts(o, ",");
    bd_jint(o, "core_lock_min_mhz", g->nv_lock_min); bd_puts(o, ",");
    bd_jint(o, "core_lock_max_mhz", g->nv_lock_max);
    bd_puts(o, ",\"voltage_offset_mv\":null,\"mclk_max_mhz\":null}");
}

static void nv_text(const bc_card *g, char *b, size_t n)
{
    size_t l = (size_t)snprintf(b, n, "core clock offset %+d MHz, memory clock offset %+d MHz, power limit %d W", g->nv_core_off, g->nv_mem_off, g->cap_w);
    if (l < n) {
        if (g->nv_lock_min != BC_NONE) snprintf(b + l, n - l, ", SRS's core clock lock %d .. %d MHz", g->nv_lock_min, g->nv_lock_max);
        else snprintf(b + l, n - l, ", no core clock lock of SRS");
    }
}

static const char *call_of(int op)
{
    return op == BN_OP_MEM || op == BN_OP_CORE ? "nvmlDeviceSetClockOffsets" : op == BN_OP_LOCK ? "nvmlDeviceSetGpuLockedClocks" :
           op == BN_OP_UNLOCK ? "nvmlDeviceResetGpuLockedClocks" : op == BN_OP_UNLOCK_MEM ? "nvmlDeviceResetMemoryLockedClocks" :
           op == BN_OP_POWER ? "nvmlDeviceSetPowerManagementLimit" : "?";
}

typedef struct {
    bd_buf *o;
    int first, reached, unreached_err, lost;
    char done[600];
    size_t dn;
} nv_log;

/* one step: the card checked (awake, no reset reported, NVML still answers for the same card) right before it. 0 = done */
static int one(const bd_ctx *ctx, const bc_dirs *d, bn_dev *dv, const char *pci, const bn_op *op, nv_log *L, char *why, size_t wn)
{
    char err[200] = "", what[80];
    int rc = 0, reached = 0, lost = 0;
    bn_op_text(op, what, sizeof what);
    if (bc_dirs_asleep(d)) { rc = EHOSTDOWN; snprintf(err, sizeof err, "not written: the card is asleep or going to sleep (or its power state cannot be read)"); }
    else if (rw_quiet_left_ms(pci) > 0) { rc = ECANCELED; snprintf(err, sizeof err, "not written: a GPU reset (or a lost card) was reported for this card during the change"); }
    else if (!bn_same(dv, &lost, err, sizeof err)) { rc = ENODEV; if (lost) L->lost = 1; }
    else {
        reached = 1;
        L->reached = 1;
        rc = bn_do(dv, op, &lost, err, sizeof err);
        if (lost) L->lost = 1;
    }
    (void)ctx;
    if (rc && !L->reached && !L->unreached_err && !reached) L->unreached_err = rc == EHOSTDOWN || rc == ECANCELED ? rc : EIO;
    bd_puts(L->o, L->first ? "" : ",");
    L->first = 0;
    bd_puts(L->o, "{\"call\":");
    bd_jstr(L->o, call_of(op->op));
    bd_puts(L->o, ",\"text\":");
    bd_jstr(L->o, what);
    bd_puts(L->o, ",\"result\":");
    bd_jstr(L->o, rc ? err : "ok");
    bd_puts(L->o, "}");
    if (L->dn < sizeof L->done)
        L->dn += (size_t)snprintf(L->done + L->dn, sizeof L->done - L->dn, "%s%s%s", L->dn ? ", " : "", what, rc ? " (refused)" : "");
    if (rc) snprintf(why, wn, "%s: %s", what, err);
    return rc;
}

/* what the card reads that the plan did not ask for ("" = as planned) */
static void nv_mismatch(const bn_plan *p, const bc_card *g, char *m, size_t n)
{
    size_t l = 0;
    m[0] = 0;
#define MM(...) do { if (l < n) l += (size_t)snprintf(m + l, n - l, __VA_ARGS__); } while (0)
    if (p->want_core != BC_NONE && g->nv_core_off != p->want_core) MM("%sthe core clock offset reads %+d MHz, not %+d MHz", l ? "; " : "", g->nv_core_off, p->want_core);
    if (p->want_mem != BC_NONE && g->nv_mem_off != p->want_mem) MM("%sthe memory clock offset reads %+d MHz, not %+d MHz", l ? "; " : "", g->nv_mem_off, p->want_mem);
    if (p->want_power_w != BC_NONE && !bn_power_ok(p->want_power_w, g->cap_w)) MM("%sthe power limit reads %d W, not %d W", l ? "; " : "", g->cap_w, p->want_power_w);
#undef MM
}

void bd_nv_write(bd_ctx *ctx, const bd_request *rq, bd_buf *o, const bd_gates *gt, const bc_dirs *d, const bc_card *before_in)
{
    bc_card before = *before_in, after;
    bn_plan plan;
    bn_dev *dv = NULL;
    nv_log L;
    const char *code = NULL;
    char msg[1600], why[700] = "", tool[80], note[400] = "";
    int lact, rc, k, failed = 0, noted = 0, staged = 0, after_read = 1, lock_after_set = 0, lock_mn = BC_NONE, lock_mx = BC_NONE;
    memset(&L, 0, sizeof L);
    L.o = o;
    L.first = 1;
    /* 1. no other NVIDIA tuning tool */
    if ((rc = bc_nv_tool_running(ctx->root, tool, sizeof tool))) {
        if (rc < 0) bd_error(o, "other-service", "the GPU service cannot read the list of running programs (/proc), so it cannot tell whether another "
                                                 "NVIDIA tuning tool runs; nothing was changed");
        else {
            snprintf(msg, sizeof msg, "%s is running. Two programs must not change the same card's settings; quit it first. Nothing was changed", tool);
            bd_error(o, "other-service", msg);
        }
        return;
    }
    /* 2. the planner */
    lact = bc_lact_running(ctx->root);
    if (bn_make(&before, &gt->limits, &rq->want, lact, &plan, &code, msg, sizeof msg)) { bd_error(o, code, msg); return; }
    /* the start-up profile's guard (as for AMD): "back to factory settings" is exempt */
    if (plan.n && bb_note_tuned() && !plan.reset) {
        bd_error(o, "state-unwritable", "the GPU service cannot note in its state folder that it changes a card in this start of the PC (a full or "
                                         "read-only disk?), and a start-up profile is on, so it writes nothing. \"Go back to factory settings\" still works");
        return;
    }
    /* 3. NVML: the same card, by address and ids */
    if (plan.n && bn_open(&before, &dv, &code, msg, sizeof msg)) { bd_error(o, code, msg); return; }
    /* 4. a curve shaped by another program: an offset write could wipe it */
    if (plan.n && !plan.reset) {
        int offs = 0;
        for (k = 0; k < plan.n; k++) if (plan.op[k].op == BN_OP_MEM || plan.op[k].op == BN_OP_CORE) offs = 1;
        if (offs) {
            bn_vfpt *pts = calloc(BN_VF_MAX, sizeof *pts);
            int shaped = -1;
            char cw[300] = "";
            if (pts && bn_curve(before.pci, pts, BN_VF_MAX, &shaped, cw, sizeof cw) < 0) shaped = -1;
            free(pts);
            if (shaped == 1) {
                bn_close(dv);
                bd_error(o, "curve-shaped", "the card's voltage / clock curve is shaped by another program (some of its points carry offsets of "
                                            "their own). A core or memory clock offset written now could wipe that shape, so SRS writes no offset. "
                                            "Go back to factory settings first (it resets the offsets), or keep using the program that shaped it");
                return;
            }
            if (shaped < 0) snprintf(note, sizeof note, "SRS could not read the card's voltage / clock curve (%s), so it could not check that no other "
                                                        "program had shaped it", cw[0] ? cw : "not offered");
        }
    }
    if (plan.n && ctx->before_writes && ctx->before_writes(ctx->before_arg)) {
        bn_close(dv);
        bd_error(o, "state-unwritable", "the GPU service could not note in its state folder that it is about to write (a full or read-only disk?), so it "
                                         "writes nothing: a restart in the middle could otherwise write a second time");
        return;
    }
    if (plan.n) ctx->writes_started = 1;
    bd_puts(o, "{\"ok\":true,\"result\":{\"pci\":");
    bd_jstr(o, before.pci);
    bd_puts(o, ",\"card\":");
    bd_jstr(o, before.card);
    bd_putf(o, ",\"vendor\":\"nvidia\",\"untested\":true,\"method\":\"%s\",\"lact_running\":%s,\"override_lact\":%s,\"writes\":[",
            bd_method_name(rq->method), lact ? "true" : "false", rq->want.override_lact ? "true" : "false");
    if (plan.n) noted = bs_note_start(&before) == 1;
    /* 5. the writes */
    for (k = 0; k < plan.n; k++) {
        char w[400];
        if (one(ctx, d, dv, before.pci, &plan.op[k], &L, w, sizeof w)) {
            if (plan.reset) {   /* every step of "back to factory" is tried */
                size_t l = strlen(why);
                if (l < sizeof why) snprintf(why + l, sizeof why - l, "%s%s", l ? "; " : "", w);
                failed = 2;
                if (L.lost || rw_quiet_left_ms(before.pci) > 0) break;   /* the card is gone: nothing more */
                continue;
            }
            snprintf(why, sizeof why, "%s", w);
            failed = 2;
            break;
        }
        staged++;
        if (plan.op[k].op == BN_OP_LOCK) { lock_after_set = 1; lock_mn = plan.op[k].a; lock_mx = plan.op[k].b; }
        if (plan.op[k].op == BN_OP_UNLOCK) { lock_after_set = 1; lock_mn = lock_mx = BC_NONE; }
    }
    ctx->writes_reached = L.reached;
    ctx->unreached_err = L.unreached_err;
    if (lock_after_set) lock_set(before.pci, lock_mn, lock_mx);
    if (noted && !L.reached) bs_forget_start(&before);
    bd_puts(o, "]");
    after = before;
    if (!dv || bn_reread(dv, &after)) { after = before; after_read = 0; if (plan.n && !failed) { failed = 1; snprintf(why, sizeof why, "the card cannot be read through NVML after the change"); } }
    {
        int a, b;
        after.nv_lock_min = after.nv_lock_max = BC_NONE;
        if (lock_get(before.pci, &a, &b)) { after.nv_lock_min = a; after.nv_lock_max = b; }
    }
    if (!failed && plan.n) {
        nv_mismatch(&plan, &after, why, sizeof why);
        if (why[0]) failed = 1;
    }
    if (failed) {
        char rwhy[400] = "", skipped[300] = "", state[300];
        size_t l;
#define ADD(...) do { if (l < sizeof msg) l += (size_t)snprintf(msg + l, sizeof msg - l, __VA_ARGS__); } while (0)
        if (plan.reset) {
            bc_card fin = after;
            nv_mismatch(&plan, &after, rwhy, sizeof rwhy);
            nv_text(&fin, state, sizeof state);
            l = (size_t)snprintf(msg, sizeof msg, "back to factory settings did not fully work: %s%s%s. It is not undone. NVML now reads: %s.", why,
                                 why[0] && rwhy[0] ? "; " : "", rwhy, after_read ? state : "nothing (the card cannot be read)");
        } else if (!L.reached) {
            l = (size_t)snprintf(msg, sizeof msg, "the change did not reach the card: %s. Nothing was written, so the card runs what it ran before.", why);
        } else if (L.lost) {   /* the card is gone or needs a reset: nothing more is written, not even the earlier values */
            l = (size_t)snprintf(msg, sizeof msg, "the change stopped part way: %s. Nothing more was written, not even the earlier values, so SRS "
                                 "cannot say what the card runs now.", why);
        } else {   /* something was written, then something failed: put back what was there, inside the limits only */
            bn_plan back, done = plan;
            nv_log R;
            bd_buf tmp = { 0 };
            int j, bad = 0;
            memset(&R, 0, sizeof R);
            R.o = &tmp;
            R.first = 1;
            done.n = staged;   /* only what NVML took (a refused step changed nothing) */
            bn_restore(&after, &before, &gt->limits, &done, &back, skipped, sizeof skipped);
            for (j = 0; j < back.n; j++) {
                char w[300];
                if (one(ctx, d, dv, before.pci, &back.op[j], &R, w, sizeof w)) { bad = 1; snprintf(rwhy, sizeof rwhy, "%s", w); break; }
                if (back.op[j].op == BN_OP_LOCK) lock_set(before.pci, back.op[j].a, back.op[j].b);
                if (back.op[j].op == BN_OP_UNLOCK) lock_set(before.pci, BC_NONE, BC_NONE);
            }
            bd_buf_free(&tmp);
            {
                bc_card fin = after;
                char left[300] = "";
                if (dv && !bn_reread(dv, &fin)) nv_mismatch(&back, &fin, left, sizeof left);
                l = (size_t)snprintf(msg, sizeof msg, "the card did not take the whole change: %s. Another program may be changing this card.", why);
                if (back.n && !bad && !left[0]) ADD(" The earlier values were put back.");
                else if (back.n) ADD(" Putting the earlier values back did not fully work: %s%s%s.", rwhy, rwhy[0] && left[0] ? "; " : "", left);
                if (skipped[0]) ADD(" Not put back, because SRS never writes a value outside its limits: %s.", skipped);
            }
        }
        if (L.lost) ADD(" NVML reported the card lost or in need of a reset: nothing more is written to it for %d s.", RW_QUIET_MS / 1000);
#undef ADD
        bn_close(dv);
        bd_error(o, failed == 2 ? "write-failed" : "read-back", msg);
        snprintf(ctx->log, sizeof ctx->log, "user %u: %s on the NVIDIA card %s (PCI %s) FAILED: %s; NVML calls: %s", ctx->uid, bd_method_name(rq->method),
                 before.card, before.pci, why, L.dn ? L.done : "none");
        return;
    }
    nv_values(o, "before", &before);
    nv_values(o, "after", &after);
    bd_putf(o, ",\"changed\":%s,\"also_committed\":{},\"lock_read_back\":false,\"note\":", plan.n ? "true" : "false");
    {
        char t[900];
        size_t l = (size_t)snprintf(t, sizeof t, "NVIDIA support is untested on real cards: please report what you see");
        if (plan.note[0] && l < sizeof t) l += (size_t)snprintf(t + l, sizeof t - l, "; %s", plan.note);
        if (note[0] && l < sizeof t) l += (size_t)snprintf(t + l, sizeof t - l, "; %s", note);
        for (k = 0; k < plan.n; k++)
            if ((plan.op[k].op == BN_OP_LOCK || plan.op[k].op == BN_OP_UNLOCK) && l < sizeof t) {
                l += (size_t)snprintf(t + l, sizeof t - l, "; NVML cannot read a clock lock back, so the lock is not checked - SRS keeps its own "
                                                           "record of it (this start of the PC only)");
                break;
            }
        bd_jstr(o, t);
    }
    bd_puts(o, "}}\n");
    bn_close(dv);
    if (plan.n)
        snprintf(ctx->log, sizeof ctx->log, "user %u: %s on the NVIDIA card %s (PCI %s)%s: %s; read back as written (a clock lock cannot be read back)",
                 ctx->uid, bd_method_name(rq->method), before.card, before.pci, lact ? " while LACT runs (override_lact)" : "", L.done);
}

/* gpu_vf_snapshot: one NVIDIA card's voltage / clock curve, read only */
void bd_nv_snapshot(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bc_card cards[BC_MAXGPU], *g = NULL;
    bn_vfpt *pts;
    char why[300], m[200];
    int n = bc_cards(ctx->root, cards, BC_MAXGPU, 0), i, np, shaped;
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, rq->pci)) g = &cards[i];
    if (!g) { snprintf(m, sizeof m, "no graphics card at PCI %s", rq->pci); bd_error(o, "no-card", m); return; }
    if (strcmp(g->vendor, "nvidia") || strcmp(g->driver, "nvidia")) { bd_error(o, "not-supported", "gpu_vf_snapshot reads an NVIDIA card's curve; this card is not one with the nvidia driver"); return; }
    if (g->asleep) { bd_error(o, "asleep", "the card is asleep (powered down by the kernel); the GPU service does not wake it to read its curve"); return; }
    if (g->nv != 1) { snprintf(why, sizeof why, "%s", g->nv_why[0] ? g->nv_why : "NVML was not asked"); bd_error(o, "nvml-unavailable", why); return; }
    if (!(pts = calloc(BN_VF_MAX, sizeof *pts))) { bd_error(o, "busy", "out of memory"); return; }
    np = bn_curve(g->pci, pts, BN_VF_MAX, &shaped, why, sizeof why);
    if (np < 0) { free(pts); bd_error(o, "curve-unavailable", why); return; }
    bd_puts(o, "{\"ok\":true,\"result\":{\"pci\":");
    bd_jstr(o, g->pci);
    bd_puts(o, ",\"card\":");
    bd_jstr(o, g->card);
    bd_putf(o, ",\"untested\":true,\"read_only\":true,\"shaped\":%s,\"points\":[", shaped == 1 ? "true" : shaped == 0 ? "false" : "null");
    for (i = 0; i < np; i++)
        bd_putf(o, "%s{\"index\":%d,\"type\":%d,\"voltage_based\":%s,\"voltage_mv\":%.1f,\"clock_mhz\":%.1f,\"base_clock_mhz\":%.1f,\"offset_mhz\":%.1f}",
                i ? "," : "", pts[i].index, pts[i].type, pts[i].voltage_based ? "true" : "false", pts[i].voltage_mv, pts[i].clock_mhz, pts[i].base_clock_mhz,
                pts[i].offset_mhz);
    bd_puts(o, "],\"note\":");
    bd_jstr(o, "the curve is only READ: SRS 3.0 has no way to change it. Read through the NVIDIA driver's undocumented NVAPI calls; untested on real cards");
    bd_puts(o, "}}\n");
    free(pts);
}
