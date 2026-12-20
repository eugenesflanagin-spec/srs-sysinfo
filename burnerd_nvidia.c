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
 *      process list that cannot be read refuses too) - except for the two ways back, "back to factory settings" and a
 *      tuning session's automatic return, which go ahead and say so (3.0 phase 11 triple check: an nvidia-settings
 *      window that is merely open must not keep a card on tuned values);
 *   2. every check of burner_nvplan.c (NVML's ranges, SRS's NVIDIA limits, the typed confirmation past +150 MHz, never a
 *      power limit above factory, the clock lock inside the supported clocks, the LACT gate) and its order;
 *   3. NVML opens the card by its PCI address; NVML's own PCI ids must be the kernel's ("wrong-card"); its UUID is noted
 *      (in memory only) and compared before every write, as are the card's sleep state, the reset watch and (for an
 *      ordinary change) the other tools - gwe, nvidia-settings, Tux Burner's service, CoreCtrl's helper, LACT - and
 *      before a power step the card's factory limit, read again;
 *   4. an offset change is refused while the card's curve is shaped by another program (its points carry offsets of their
 *      own: "curve-shaped"), because a coarse offset write can wipe that shape; a curve that cannot be read is said;
 *   5. the writes, one NVML call each, in the planner's order; then everything is read back through NVML (offsets within
 *      BN_READBACK_TOL_MHZ, never above SRS's ceiling; the power limit within 1 W). A clock lock CANNOT be read back (NVML
 *      has no call for it): the service keeps its own record of the lock it set (memory and its state folder, this boot
 *      only), written BEFORE the lock - no record, no lock - and says so;
 *   6. a failure puts back what was there before - only values inside the limits; the two ways back ("back to factory
 *      settings", and a change that only puts back the card's "how it was" values: the automatic return and Go back to
 *      how it was) try every step and are never undone. On "back to factory" a lock reset NVML does not support is
 *      "nothing to remove", not a failure, unless SRS holds a record of a lock it set.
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
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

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

/* SRS's record of its lock on this card, in memory and in the state folder (mn BC_NONE = the lock was removed: the
   record goes). 0 = kept on disk too (a removal: always 0); -1 = the record could not be written to the state folder
   (or there is none): the memory record is set all the same - the caller decides (3.0 phase 11 triple check: a lock is
   set only after its record was written) */
static int lock_set(const char *pci, int mn, int mx)
{
    char name[48], body[200];
    int i, k = -1, rc = 0;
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
    else if (!bs_state_disk()) rc = -1;
    else {
        snprintf(body, sizeof body, "# srs-burnerd: the core clock lock SRS set on the NVIDIA card at PCI %s (NVML cannot read it back)\nboot = %s\nmin = %d\nmax = %d\n",
                 pci, bs_boot_id(), mn, mx);
        rc = bs_state_put(name, body) ? -1 : 0;
    }
    pthread_mutex_unlock(&lkl);
    return rc;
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
    if (c->nv == 1 && lock_get(c->pci, &a, &b)) {
        /* 3.0 phase 11 triple check: a record outside the clocks this card lists is not believed (a damaged or planted
           record would otherwise be shown, and put back by a return): it is dropped */
        if (c->nv_clk_min != BC_NONE && c->nv_clk_max != BC_NONE && (a < c->nv_clk_min || b > c->nv_clk_max)) {
            fprintf(stderr, "<4>srs-burnerd: the clock lock record for the NVIDIA card at PCI %s (%d .. %d MHz) is outside the clocks the card lists "
                            "(%d .. %d MHz): not believed, dropped\n", c->pci, a, b, c->nv_clk_min, c->nv_clk_max);
            lock_set(c->pci, BC_NONE, BC_NONE);
        } else { c->nv_lock_min = a; c->nv_lock_max = b; }
    }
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

/* a value in words: "+100 MHz", "300 W" - or "not readable" (3.0 phase 11 triple check: BC_NONE is never printed) */
static const char *mhz_t(int v, char *b, size_t n) { if (v == BC_NONE) snprintf(b, n, "not readable"); else snprintf(b, n, "%+d MHz", v); return b; }
static const char *w_t(int v, char *b, size_t n) { if (v == BC_NONE) snprintf(b, n, "not readable"); else snprintf(b, n, "%d W", v); return b; }

/* RTM review L62: does the kind of a step read differently now than before the change? (offsets and the power limit;
   a clock lock cannot be read back through NVML: never counted) */
static int nv_moved(const bn_op *op, const bc_card *before, const bc_card *now)
{
    if (op->op == BN_OP_CORE) return now->nv_core_off != BC_NONE && now->nv_core_off != before->nv_core_off;
    if (op->op == BN_OP_MEM) return now->nv_mem_off != BC_NONE && now->nv_mem_off != before->nv_mem_off;
    if (op->op == BN_OP_POWER) return now->cap_w != BC_NONE && now->cap_w != before->cap_w;
    return 0;
}

static void nv_text(const bc_card *g, char *b, size_t n)
{
    char x[24], y[24], z[24];
    size_t l = (size_t)snprintf(b, n, "core clock offset %s, memory clock offset %s, power limit %s", mhz_t(g->nv_core_off, x, sizeof x),
                                mhz_t(g->nv_mem_off, y, sizeof y), w_t(g->cap_w, z, sizeof z));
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
    int recheck, override_lact;     /* (3.0 phase 11 triple check) the other tools looked at again before every step; "test anyway"
                                       counts only when root allows it (allow_lact_override), as in the planner */
    int reset;                      /* "back to factory": the power step writes NVML's default as it reads right then */
    int last_nvrc, last_reached;    /* the last step: NVML's own answer (0 ok, -1 no such call, else NVML's error) */
    int asleep;                     /* a step found the card asleep: NVML is not asked again (it would wake it) */
    char done[600];
    size_t dn;
} nv_log;

/* another program that changes cards began while this change runs? "" = none (3.0 phase 11 triple check: they are looked
   at again before every write of a change of several steps, not only at its start) */
static int other_tool_now(const char *root, int lact_ok, char *err, size_t n)
{
    char tool[80], p[400];
    struct stat sb;
    int rc;
    if ((rc = bc_nv_tool_running(root, tool, sizeof tool))) {
        if (rc < 0) snprintf(err, n, "not written: the list of running programs (/proc) cannot be read now, so SRS cannot tell whether another NVIDIA tuning tool started");
        else snprintf(err, n, "not written: %s started during the change (two programs must not change the same card)", tool);
        return 1;
    }
    snprintf(p, sizeof p, "%s/run/tux-burnerd.sock", root);
    if (!stat(p, &sb)) { snprintf(err, n, "not written: Tux Burner's service (tux-burnerd) started during the change"); return 1; }
    if ((rc = bc_corectrl_running(root))) {
        snprintf(err, n, rc < 0 ? "not written: the list of running programs (/proc) cannot be read now" : "not written: CoreCtrl's helper started during the change");
        return 1;
    }
    if (bc_lact_running(root) && !lact_ok) { snprintf(err, n, "not written: LACT's service started during the change"); return 1; }
    return 0;
}

/* a power step: the card's factory limit read again right before it (3.0 phase 11 triple check). Back to factory writes
   NVML's default as it reads NOW; any other power step must not be above it now. 0 = go on (*op may be changed) */
static int power_now(bn_dev *dv, bn_op *op, int reset, char *err, size_t n)
{
    long long mw = -1;
    if (bn_default_mw(dv, &mw)) {
        if (reset) {   /* (triage #42: not the default read when the plan was made - the step is left out and said) */
            snprintf(err, n, "not written: the card's factory power limit cannot be read right now, so SRS does not write one (the other steps "
                     "of back to factory settings go on)");
            return -1;
        }
        snprintf(err, n, "not written: the card's factory power limit cannot be read right now, so SRS cannot tell that %d W is not above it", op->a);
        return -1;
    }
    if (reset) { op->b = mw <= 99999000LL ? (int)mw : 0; op->a = (int)(mw / 1000); return 0; }
    if ((long long)op->a * 1000LL > mw) {
        snprintf(err, n, "not written: the card's factory power limit now reads %lld W, below the %d W asked (it changed during the change)", mw / 1000, op->a);
        return -1;
    }
    return 0;
}

/* one step: the card checked (awake, no reset reported, no other tool begun, NVML still answers for the same card) right
   before it. refuse: a reason found before it ("" or NULL = none). 0 = done */
static int one(const bd_ctx *ctx, const bc_card_dirs *d, bn_dev *dv, const char *pci, const bn_op *op_in, nv_log *L, const char *refuse, char *why, size_t wn)
{
    char err[300] = "", what[80];
    bn_op op = *op_in;
    int rc = 0, reached = 0, lost = 0;
    bn_op_text(&op, what, sizeof what);
    L->last_nvrc = 0;
    L->last_reached = 0;
    if (refuse && refuse[0]) { rc = EROFS; snprintf(err, sizeof err, "%s", refuse); }
    else if (bc_dirs_asleep(d)) { rc = EHOSTDOWN; L->asleep = 1; snprintf(err, sizeof err, "not written: the card is asleep or going to sleep (or its power state cannot be read)"); }
    else if (rw_quiet_left_ms(pci) > 0) { rc = ECANCELED; snprintf(err, sizeof err, "not written: a GPU reset (or a lost card) was reported for this card during the change"); }
    else if (L->recheck && other_tool_now(ctx->root, L->override_lact, err, sizeof err)) rc = EBUSY;
    /* (RTM fix F2 M5: a one-off NVML error at the step's own lookup - nothing of the step written yet - is asked once more
       right away, so that one passing error does not leave a step of the automatic return untried; never for a lost card) */
    else if (!bn_same(dv, &lost, err, sizeof err) && (lost || !strncmp(err, "NVML now answers for another card", 33) || !bn_same(dv, &lost, err, sizeof err))) {
        rc = ENODEV;   /* (another card is never asked a second time) */
        if (lost) L->lost = 1;
    }
    else if (op.op == BN_OP_POWER && power_now(dv, &op, L->reset, err, sizeof err)) rc = ERANGE;
    else {
        reached = 1;
        L->reached = 1;
        rc = bn_do(dv, &op, &lost, err, sizeof err);
        L->last_nvrc = rc;
        L->last_reached = 1;
        if (lost) L->lost = 1;
    }
    if (rc && !L->reached && !L->unreached_err && !reached) L->unreached_err = rc == EHOSTDOWN || rc == ECANCELED ? rc : EIO;
    bd_puts(L->o, L->first ? "" : ",");
    L->first = 0;
    bd_puts(L->o, "{\"call\":");
    bd_jstr(L->o, call_of(op.op));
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

/* a step with SRS's own lock record around it (3.0 phase 11 triple check): a lock is set only AFTER its record was
   written to the state folder (NVML cannot read a lock back, so a lock SRS could not record would be lost at the next
   restart of the service), and the earlier record comes back when NVML refuses the lock; a removed lock drops it */
static int lock_step(const bd_ctx *ctx, const bc_card_dirs *d, bn_dev *dv, const char *pci, const bn_op *op, nv_log *L, char *why, size_t wn)
{
    int had = 0, pmn = BC_NONE, pmx = BC_NONE, rc;
    const char *refuse = NULL;
    if (op->op == BN_OP_LOCK) {
        had = lock_get(pci, &pmn, &pmx);
        if (lock_set(pci, op->a, op->b)) {
            refuse = "not written: the GPU service could not write its record of the lock to its state folder (a full or read-only disk?). NVML cannot "
                     "read a lock back, so SRS sets no lock it cannot keep a record of";
            if (had) lock_set(pci, pmn, pmx); else lock_set(pci, BC_NONE, BC_NONE);
        }
    }
    rc = one(ctx, d, dv, pci, op, L, refuse, why, wn);
    if (op->op == BN_OP_LOCK && rc && !refuse) {
        if (had ? lock_set(pci, pmn, pmx) : lock_set(pci, BC_NONE, BC_NONE))
            fprintf(stderr, "<4>srs-burnerd: the earlier clock lock record of the NVIDIA card at PCI %s could not be written back to the state folder\n", pci);
    }
    if (op->op == BN_OP_UNLOCK && !rc) lock_set(pci, BC_NONE, BC_NONE);
    return rc;
}

/* what the card reads that the plan did not ask for ("" = as planned). An offset may read back within
   BN_READBACK_TOL_MHZ (a driver that rounds; said in rounded, "" = none), never above SRS's ceiling */
static void nv_mismatch(const bn_plan *p, const bc_card *g, const bn_limits *N, char *m, size_t n, char *rounded, size_t rn)
{
    size_t l = 0, r = 0;
    char x[24], y[24];
    m[0] = 0;
    if (rn) rounded[0] = 0;
#define MM(...) do { if (l < n) l += (size_t)snprintf(m + l, n - l, __VA_ARGS__); } while (0)
#define RR(...) do { if (r < rn) r += (size_t)snprintf(rounded + r, rn - r, __VA_ARGS__); } while (0)
    if (p->want_core != BC_NONE) {
        if (!bn_offset_ok(p->want_core, g->nv_core_off, N->core_ceiling)) MM("%sthe core clock offset reads %s, not %+d MHz", l ? "; " : "", mhz_t(g->nv_core_off, x, sizeof x), p->want_core);
        else if (g->nv_core_off != p->want_core) RR("%sthe core clock offset reads %+d MHz (SRS wrote %+d MHz)", r ? "; " : "", g->nv_core_off, p->want_core);
    }
    if (p->want_mem != BC_NONE) {
        if (!bn_offset_ok(p->want_mem, g->nv_mem_off, N->mem_ceiling)) MM("%sthe memory clock offset reads %s, not %+d MHz", l ? "; " : "", mhz_t(g->nv_mem_off, x, sizeof x), p->want_mem);
        else if (g->nv_mem_off != p->want_mem) RR("%sthe memory clock offset reads %+d MHz (SRS wrote %+d MHz)", r ? "; " : "", g->nv_mem_off, p->want_mem);
    }
    if (p->want_power_w != BC_NONE && !bn_power_ok(p->want_power_w, g->cap_w)) MM("%sthe power limit reads %s, not %d W", l ? "; " : "", w_t(g->cap_w, y, sizeof y), p->want_power_w);
#undef MM
#undef RR
}

/* does this request only put back the card's own "how it was" values (the service's start record of this boot)? Such a
   change, like the session's automatic return, is never undone half way (3.0 phase 11 triple check): every step is tried */
static int toward_start(const bc_card *g, const bp_want *w)
{
    int core, mem, pw, lmin, lmax, any = 0;
    if (w->reset || w->has_vo || w->has_mclk || !bs_nv_start(g, &core, &mem, &pw, &lmin, &lmax)) return 0;
    if (w->has_sclk) { if (core == BC_NONE || w->sclk_off_mhz != core) return 0; any = 1; }
    if (w->has_nvmem) { if (mem == BC_NONE || w->nvmem_off_mhz != mem) return 0; any = 1; }
    if (w->has_power) { if (pw == BC_NONE || w->power_w != pw) return 0; any = 1; }
    if (w->has_lock) { if (lmin == BC_NONE || w->lock_min_mhz != lmin || w->lock_max_mhz != lmax) return 0; any = 1; }
    if (w->unlock) { if (lmin != BC_NONE) return 0; any = 1; }
    return any;
}

/* another NVIDIA card on the same PCI bus number in another PCI domain? NVAPI tells cards apart by the bus number only,
   so its curve could be the other card's (3.0 phase 11 triple check). 1 = yes */
static int bus_twin(const char *root, const char *pci)
{
    char dir[300], p[400], line[200];
    unsigned dom = 0, bus = 0, d2, b2;
    DIR *dd;
    struct dirent *e;
    int hit = 0;
    if (sscanf(pci, "%x:%x", &dom, &bus) != 2) return 0;
    snprintf(dir, sizeof dir, "%s/sys/class/drm", root);
    if (!(dd = opendir(dir))) return 0;
    while (!hit && (e = readdir(dd))) {
        FILE *f;
        int nv = 0;
        char slot[40] = "";
        if (strncmp(e->d_name, "card", 4) || !isdigit((unsigned char)e->d_name[4]) || strchr(e->d_name, '-')) continue;
        snprintf(p, sizeof p, "%s/%.40s/device/vendor", dir, e->d_name);
        if ((f = fopen(p, "re"))) { if (fgets(line, sizeof line, f)) nv = strtoul(line, NULL, 16) == 0x10de; fclose(f); }
        if (!nv) continue;
        snprintf(p, sizeof p, "%s/%.40s/device/uevent", dir, e->d_name);
        if ((f = fopen(p, "re"))) {
            while (fgets(line, sizeof line, f)) if (!strncmp(line, "PCI_SLOT_NAME=", 14)) { snprintf(slot, sizeof slot, "%.39s", line + 14); slot[strcspn(slot, "\r\n")] = 0; }
            fclose(f);
        }
        if (sscanf(slot, "%x:%x", &d2, &b2) == 2 && b2 == bus && d2 != dom) hit = 1;
    }
    closedir(dd);
    return hit;
}

/* "back to factory": a lock reset NVML answers "not supported" (or has no call for) removes nothing that is there - the
   card has no such lock - unless SRS itself holds a record of a core clock lock on it (then SRS set one, and it was not
   removed). A note, not a failure (3.0 phase 11 triple check) */
static int nothing_to_remove(const bn_op *op, const nv_log *L, int srs_lock)
{
    if (!L->last_reached || (L->last_nvrc != 3 && L->last_nvrc != -1)) return 0;
    return op->op == BN_OP_UNLOCK_MEM || (op->op == BN_OP_UNLOCK && !srs_lock);
}

void bd_nv_write(bd_ctx *ctx, const bd_request *rq, bd_buf *o, const bd_gates *gt, const bc_card_dirs *d, const bc_card *before_in)
{
    bc_card before = *before_in, after;
    bn_plan plan;
    bn_limits NL;
    bn_dev *dv = NULL;
    nv_log L;
    const char *code = NULL;
    char msg[1800], why[900] = "", tool[80], note[400] = "", toolnote[300] = "", gone[300] = "", rounded[300] = "";
    int lact, rc, k, failed = 0, noted = 0, staged = 0, after_read = 1, toward = 0, has_lock = 0, srs_lock;
    /* the two ways back: "back to factory settings" and the tuning session's automatic return (3.0 phase 11 triple check) */
    int exempt = rq->want.reset || ctx->internal;
    memset(&L, 0, sizeof L);
    L.o = o;
    L.first = 1;
    bn_limits_of(&gt->limits, &NL);
    srs_lock = before.nv_lock_min != BC_NONE;
    /* 1. no other NVIDIA tuning tool - except for the two ways back: those only move the card back, and an nvidia-settings
       window that is merely open (or any process of that name) must not keep a card on tuned values (3.0 phase 11 triple
       check; the choice is in the design, 7.f) */
    rc = bc_nv_tool_running(ctx->root, tool, sizeof tool);
    if (rc && !exempt) {
        if (rc < 0) bd_error(o, "other-service", "the GPU service cannot read the list of running programs (/proc), so it cannot tell whether another "
                                                 "NVIDIA tuning tool runs; nothing was changed");
        else {
            snprintf(msg, sizeof msg, "%s is running. Two programs must not change the same card's settings; quit it first. Nothing was changed", tool);
            bd_error(o, "other-service", msg);
        }
        return;
    }
    if (rc > 0)
        snprintf(toolnote, sizeof toolnote, "%s was running; %s went ahead anyway (it only moves the card back)", tool,
                 rq->want.reset ? "back to factory settings" : "the automatic return");
    /* 2. the planner */
    lact = bc_lact_running(ctx->root);
    if (bn_make(&before, &gt->limits, &rq->want, lact, &plan, &code, msg, sizeof msg)) { bd_error(o, code, msg); return; }
    toward = !plan.reset && (ctx->internal || toward_start(&before, &rq->want));
    L.recheck = !plan.reset && !ctx->internal;
    L.override_lact = rq->want.override_lact && gt->limits.allow_lact_override;
    L.reset = plan.reset;
    for (k = 0; k < plan.n; k++) if (plan.op[k].op == BN_OP_LOCK) has_lock = 1;
    /* the start-up profile's guard (as for AMD): "back to factory settings" is exempt */
    if (plan.n && bb_note_tuned() && !plan.reset) {
        bd_error(o, "state-unwritable", "the GPU service cannot note in its state folder that it changes a card in this start of the PC (a full or "
                                         "read-only disk?), and a start-up profile is on, so it writes nothing. \"Go back to factory settings\" still works");
        return;
    }
    /* a clock lock needs SRS's own record (NVML cannot read it back): no state folder, no lock (3.0 phase 11 triple check) */
    if (has_lock && !bs_state_disk()) {
        bd_error(o, "state-unwritable", "the GPU service has no state folder it can write, so it could not keep its record of a clock lock (NVML "
                                         "cannot read a lock back). It sets no lock it cannot record; nothing was changed. Removing a lock still works");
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
            if (bus_twin(ctx->root, before.pci)) snprintf(cw, sizeof cw, "another NVIDIA card has the same PCI bus number in another PCI domain, and NVAPI cannot tell them apart");
            else if (pts && bn_curve(before.pci, pts, BN_VF_MAX, &shaped, cw, sizeof cw) < 0) shaped = -1;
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
        char w[500];
        if (lock_step(ctx, d, dv, before.pci, &plan.op[k], &L, w, sizeof w)) {
            if (plan.reset && nothing_to_remove(&plan.op[k], &L, srs_lock)) {   /* the card has no such lock: nothing to remove */
                size_t l = strlen(gone);
                if (l < sizeof gone)
                    snprintf(gone + l, sizeof gone - l, "%s%s", l ? "; " : "", plan.op[k].op == BN_OP_UNLOCK_MEM ?
                             "NVML has no memory clock lock to remove on this card (it answered that it does not support one)" :
                             "NVML has no core clock lock to remove on this card (it answered that it does not support one), and SRS set none");
                continue;
            }
            if (plan.reset || toward) {   /* every step of the two ways back is tried; none is undone */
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
    }
    ctx->writes_reached = L.reached;
    ctx->unreached_err = L.unreached_err;
    if (noted && !L.reached) bs_forget_start(&before);
    bd_puts(o, "]");
    after = before;
    /* (3.0 phase 11 triple check: a card found asleep is not read again through NVML - that would wake it) */
    if (!dv || L.asleep || (bc_dirs_asleep(d) && (L.asleep = 1)) || bn_reread(dv, &after)) {   /* (triage #18: asleep checked right before the read) */ after = before; after_read = 0; if (plan.n && !failed) { failed = 1; snprintf(why, sizeof why, "the card cannot be read through NVML after the change"); } }
    {
        int a, b;
        after.nv_lock_min = after.nv_lock_max = BC_NONE;
        if (lock_get(before.pci, &a, &b)) { after.nv_lock_min = a; after.nv_lock_max = b; }
    }
    if (!failed && plan.n) {
        nv_mismatch(&plan, &after, &NL, why, sizeof why, rounded, sizeof rounded);
        if (why[0]) failed = 1;
    }
    if (failed) {
        char rwhy[400] = "", skipped[300] = "", state[300];
        size_t l;
#define ADD(...) do { if (l < sizeof msg) l += (size_t)snprintf(msg + l, sizeof msg - l, __VA_ARGS__); } while (0)
        if (plan.reset || toward) {   /* the two ways back: never undone, what is known is said */
            nv_mismatch(&plan, &after, &NL, rwhy, sizeof rwhy, NULL, 0);
            nv_text(&after, state, sizeof state);
            l = (size_t)snprintf(msg, sizeof msg, "%s did not fully work: %s%s%s. Nothing is undone (each step that worked moves the card back). NVML "
                                 "now reads: %s.", plan.reset ? "back to factory settings" : ctx->internal ? "the automatic return" : "going back to how it was",
                                 why, why[0] && rwhy[0] && failed == 2 ? "; " : "", failed == 2 ? rwhy : "",
                                 after_read ? state : L.asleep ? "nothing (the card is asleep: NVML is not asked, it would wake it)" : "nothing (the card cannot be read)");
            if (gone[0]) ADD(" %s.", gone);
        } else if (!L.reached) {
            l = (size_t)snprintf(msg, sizeof msg, "the change did not reach the card: %s. Nothing was written, so the card runs what it ran before.", why);
        } else if (L.lost) {   /* the card is gone or needs a reset: nothing more is written, not even the earlier values */
            l = (size_t)snprintf(msg, sizeof msg, "the change stopped part way: %s. Nothing more was written, not even the earlier values, so SRS "
                                 "cannot say what the card runs now.", why);
        } else {   /* something was written, then something failed: put back what was there, inside the limits only */
            bn_plan back, done = plan;
            nv_log R;
            bd_buf tmp = { 0 };
            int j, bad = 0, refused_moved = 0;
            memset(&R, 0, sizeof R);
            R.o = &tmp;
            R.first = 1;   /* (the set-back looks at the other tools no more: it only puts back what SRS changed) */
            done.n = staged;   /* what NVML took ... */
            /* ... and RTM review L62: the step NVML refused, when that kind reads differently from before now (a driver may
               apply a value and still answer an error; the power limit is put back only then, never rewritten blindly) */
            if (staged < plan.n && L.last_reached && after_read && nv_moved(&plan.op[staged], &before, &after)) {
                done.n = staged + 1;
                refused_moved = 1;
            }
            if (after_read) {
                bn_restore(&after, &before, &gt->limits, &done, &back, skipped, sizeof skipped);
                for (j = 0; j < back.n; j++) {
                    char w[300];
                    if (lock_step(ctx, d, dv, before.pci, &back.op[j], &R, w, sizeof w)) { bad = 1; snprintf(rwhy, sizeof rwhy, "%s", w); break; }
                }
            } else back.n = 0;
            bd_buf_free(&tmp);
            {
                bc_card fin = after;
                char left[300] = "", taken[400] = "";
                size_t tl = 0;
                int fin_read = 0;
                for (j = 0; j < staged && tl < sizeof taken; j++) {
                    char t[80];
                    bn_op_text(&plan.op[j], t, sizeof t);
                    tl += (size_t)snprintf(taken + tl, sizeof taken - tl, "%s%s", tl ? ", " : "", t);
                }
                if (dv && after_read && !L.asleep && !R.asleep && !bc_dirs_asleep(d) && !bn_reread(dv, &fin)) { fin_read = 1; nv_mismatch(&back, &fin, &NL, left, sizeof left, NULL, 0); }
                /* (3.0 phase 11 triple check: "another program" only where the card read something else than was written) */
                l = (size_t)snprintf(msg, sizeof msg, "the card did not take the whole change: %s.%s", why, failed == 1 ? " Another program may be changing this card." : "");
                if (refused_moved) {
                    char t[80];
                    bn_op_text(&plan.op[staged], t, sizeof t);
                    ADD(" NVML answered an error for %s, but that value reads differently from before now, so SRS put it back too.", t);
                }
                if (!after_read) {
                    /* RTM review M15: the card was found asleep (or cannot be read) part way: SRS writes nothing more to it and
                       cannot see what it runs, so the steps already taken stay - said, never left out */
                    if (taken[0])
                        ADD(" Already taken, and NOT put back: %s. %s Once the card is awake, use Go back to how it was (sysreport-search burner "
                            "restore start) or Go back to factory settings (burner restore stock); an open tuning session's automatic return "
                            "tries to put the start values back by itself.", taken,
                            L.asleep || R.asleep ? "SRS never writes to a card that is asleep (or whose power state cannot be read), and NVML is not "
                                                   "asked about it (that would wake it)." : "SRS cannot read the card through NVML now, so it cannot tell what to put back.");
                } else if (back.n && !bad && fin_read && !left[0]) ADD(" The earlier values were put back.");
                else if (back.n && !bad && !fin_read) ADD(" The earlier values were written back, but the card cannot be read again to check them.");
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
        char t[1600];
        size_t l = (size_t)snprintf(t, sizeof t, "NVIDIA support is untested on real cards: please report what you see");
#define TA(...) do { if (l < sizeof t) l += (size_t)snprintf(t + l, sizeof t - l, __VA_ARGS__); } while (0)
        if (plan.note[0]) TA("; %s", plan.note);
        if (note[0]) TA("; %s", note);
        if (gone[0]) TA("; %s", gone);
        if (toolnote[0]) TA("; %s", toolnote);
        if (rounded[0]) TA("; %s: the driver rounded it to its own step (SRS accepts up to %d MHz, never above its limit)", rounded, BN_READBACK_TOL_MHZ);
        for (k = 0; k < plan.n; k++)
            if (plan.op[k].op == BN_OP_LOCK || plan.op[k].op == BN_OP_UNLOCK) {
                TA("; NVML cannot read a clock lock back, so the lock is not checked - SRS keeps its own record of it (this start of the PC only)");
                break;
            }
#undef TA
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
    bd_gates gt;
    char why[300], m[200];
    int n, i, np, shaped;
    /* 3.0 phase 11 triple check: it loads a second NVIDIA library and calls undocumented entry points as root, so it waits
       for the agreement like every change (the choice is in the design, 7.f) */
    memset(&gt, 0, sizeof gt);
    if (ctx->gates) ctx->gates(&gt);
    if (gt.agreement != BD_AGREEMENT_VERSION) {
        snprintf(why, sizeof why, "the voltage / clock curve is read through the NVIDIA driver's undocumented NVAPI calls, as root, so SRS's GPU service reads "
                 "it only after the GPU tuning agreement was accepted: pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=%d", BD_AGREEMENT_VERSION);
        bd_error(o, "no-agreement", why);
        return;
    }
    n = bc_cards(ctx->root, cards, BC_MAXGPU, 0);
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, rq->pci)) g = &cards[i];
    if (!g) { snprintf(m, sizeof m, "no graphics card at PCI %s", rq->pci); bd_error(o, "no-card", m); return; }
    if (strcmp(g->vendor, "nvidia") || strcmp(g->driver, "nvidia")) { bd_error(o, "not-supported", "gpu_vf_snapshot reads an NVIDIA card's curve; this card is not one with the nvidia driver"); return; }
    if (g->asleep) { bd_error(o, "asleep", "the card is asleep (powered down by the kernel); the GPU service does not wake it to read its curve"); return; }
    if (g->nv != 1) { snprintf(why, sizeof why, "%s", g->nv_why[0] ? g->nv_why : "NVML was not asked"); bd_error(o, "nvml-unavailable", why); return; }
    if (bus_twin(ctx->root, g->pci)) {
        bd_error(o, "curve-unavailable", "another NVIDIA card has the same PCI bus number in another PCI domain; NVAPI tells cards apart by the bus "
                                         "number only, so SRS shows no curve (it could be the other card's)");
        return;
    }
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
