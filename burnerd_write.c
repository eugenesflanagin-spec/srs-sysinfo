/* burnerd_write.c - srs-burnerd's write path (SRS 3.0 phase 3): the only code in SRS that writes to a graphics card.
 *
 * One request at a time (one lock for the whole service, held from the first check to the last read-back; a second
 * writer waits at most a few seconds and is then told the service is busy):
 *   1. the gates: the agreement in the settings file, a trusted limits file (read again under the lock);
 *   2. no other GPU tool: Tux Burner's service (its socket) or CoreCtrl's helper (its process) running = refused;
 *   3. the card: found by its PCI address among the cards the service itself finds under /sys/class/drm (never a path
 *      from the request). Its device folder (the /sys/devices/... folder the link points to) and its hwmon folder are
 *      then opened ONCE and held: every later read and write goes through them (openat, no link followed), so a path
 *      is never resolved again. The PCI address and the four ids are compared through that folder, and again right
 *      before the commit; the sleep state is checked before every write ("suspended", "suspending", "resuming"), and
 *      so is the reset watch: a GPU reset the kernel reports for the card during the change (or while SRS sets
 *      something back) stops every further write to it (phase 5);
 *   4. every check of burner_plan.c (driver range, floor, no overvolt, ceiling, suggested cap, factory power limit,
 *      LACT gate with the administrator's allow_lact_override) and its write order;
 *   5. the writes: pp_od_clk_voltage and power1_cap only, as the kernel's own commands. amdgpu STAGES "m", "s" and
 *      "vo" in its table, and the file shows that staged table; only the commit "c" (or "r") reaches the card, so the
 *      commit's own answer is the authority. If a staging write or the commit fails, nothing reached the card: the
 *      service stages the values the file showed before back (staging only, no commit), so its own values do not
 *      wait in the driver for somebody else's commit, and says if that did not work. A REFUSED staging line is set
 *      back too: amdgpu assigns a highest memory clock before it refuses one below the lowest. The file (the staged
 *      table) decides what is set back and whether that worked. Right before the commit the table is read again:
 *      "c" sends the driver's WHOLE staged table to the card, so SRS's own values must show as staged and every other
 *      value in it must be inside SRS's limits; else nothing is committed ("foreign-value", SRS's lines set back;
 *      a line SRS staged that another program changed meanwhile is set back too, and the answer says so; other
 *      lines are left alone). The OverDrive fan settings (gpu_od/fan_ctrl, the same driver table, never set by SRS)
 *      are read at the start of the plan and again right before every "c" (afresh after "r", which commits the
 *      factory ones): a difference means another program staged a fan value meanwhile, so nothing is committed
 *      ("foreign-value", the files named). A fan value staged BEFORE the plan started cannot be seen (the driver
 *      shows only its staged table). A successful answer lists the other values the commit sent along ("also_committed");
 *      a refused power-limit write (no commit) is followed by a read of the power limit: amdgpu sets the firmware's
 *      message limit before the step that can fail, so it may have moved; then the earlier value is written back
 *      (through the planner's checks) and the answer says what the card reads;
 *   6. after a commit: the power limit is read again and, if the commit changed it (SMU 14 can), the earlier value is
 *      written back - through the planner's checks; a failed write-back is an error, never ignored;
 *   7. the read-back: every value must read as written (the power limit above the factory limit up to one step of
 *      the driver's whole percent lower: SMU 14 keeps it in whole percent of the firmware's message limit). A failure after the commit puts the earlier values back - only values inside the limits
 *      (a value below the floor that was on the card before, for example one set by LACT, is NOT written again).
 *      "Back to factory settings" is never undone: its failure says what state is known.
 * The answer lists every write, the values before and after, and why something was left as it is.
 *
 * Based on Tux Burner's service (tux-burnerd, from PenguinBurner's daemon; its gpu/amdgpu.rs): the OverDrive write,
 * the commit and the power-limit check after a commit, the read-back of the voltage offset, ported to C for SRS. Tux
 * Burner is Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek; both GPL-3.0-or-later. Changes
 * from it: one lock around the whole request; the card named by PCI address and ids, held open; all values read back
 * (not only the voltage); a failed stage or commit is undone in the staged table; no commit while the driver's table
 * holds another value outside the limits, nor while its fan settings changed during the request; a refused power
 * limit is read again and put back if the driver moved it; a later failure puts the earlier
 * values back; a power limit the commit reset and that cannot be written back is an error (Tux Burner only logged
 * it); several values in one commit in the design's order; writes are locked until the agreement is accepted.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_api.h"
#include "burnerd_boot.h"
#include "burner_card.h"
#include "burner_plan.h"
#include "burnerd_req.h"
#include "burnerd_session.h"
#include "burnerd_watch.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define BD_LOCK_WAIT_MS 5000        /* a second writer waits this long for the first */

/* one writer at a time (design 2.9) */
static pthread_mutex_t write_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t busy_lock = PTHREAD_MUTEX_INITIALIZER;
static long long busy_since;        /* when the running change began (monotonic ms), 0 = none */

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

long long bd_write_busy_ms(void)
{
    long long b;
    pthread_mutex_lock(&busy_lock);
    b = busy_since ? mono_ms() - busy_since : 0;
    pthread_mutex_unlock(&busy_lock);
    return b;
}

/* the write lock within ms, on the monotonic clock (pthread_mutex_timedlock waits on the wall clock, which can jump:
   a clock set back would make a writer wait far longer, one set forward would give up at once). 0 = held */
static int lock_within(int ms)
{
    long long end = mono_ms() + ms;
    for (;;) {
        struct timespec nap = { 0, 5 * 1000000L };
        int r = pthread_mutex_trylock(&write_lock);
        if (!r) return 0;
        if (r != EBUSY || mono_ms() >= end) return -1;
        nanosleep(&nap, NULL);
    }
}

int bd_write_quiesce(int ms)
{
    return lock_within(ms);   /* kept locked: no change starts any more */
}

typedef struct {
    bd_buf *o;
    int first;                      /* the next write is the first in the "writes" list */
    char done[400];                 /* the writes, for the log line */
    size_t dn;
    int power_failed;               /* a power1_cap write reached the driver and failed: the limit may have moved anyway */
    int reached;                    /* a write reached the driver (it was opened and written to) */
    int unreached_err;              /* the first write stopped before the driver: its errno (ECANCELED, EHOSTDOWN, ...) */
} wr_log;

typedef struct {
    const bd_ctx *ctx;
    bc_dirs d;
    bc_card card;                   /* name, driver, vendor word, hwmon name, ids as found first */
} wr_card;

/* the card read again through its open folders; 0 = read */
static int reread(const wr_card *w, bc_card *out)
{
    *out = w->card;
    return bc_read_dirs(&w->d, out);
}

/* is it still the card the request named (address and ids, read through the open folder)? */
static int same_card(const wr_card *w, const bd_request *rq)
{
    bc_card c = w->card;
    if (bc_read_dirs(&w->d, &c)) return 0;
    return !strcmp(c.pci, rq->pci) && c.vendor_id == rq->vendor_id && c.device_id == rq->device_id && c.sub_vendor == rq->sub_vendor &&
           c.sub_device == rq->sub_device;
}

/* one write of the kernel's own command text; 0 = the kernel took it, else errno (EHOSTDOWN: the card is asleep, going
   to sleep, or its power state cannot be read; ECANCELED: the kernel reported a GPU reset of this card a moment ago -
   during this change - so nothing more is written to it until the quiet wait is over). *reached (may be NULL) = the
   text was handed to the driver */
static int write_one(const wr_card *w, int file, const char *text, wr_log *L, int *reached)
{
    int fd, err = 0, dir = file == BPF_OD ? w->d.dev : w->d.hw;
    size_t l = strlen(text);
    ssize_t r;
    if (reached) *reached = 0;
    if (dir < 0) err = ENOENT;
    else if (bc_dirs_asleep(&w->d)) err = EHOSTDOWN;   /* checked right before every write: never wake it, never race it */
    else if (rw_quiet_left_ms(w->card.pci) > 0) err = ECANCELED;   /* a reset reported during the change (or the set-back) */
    else if ((fd = openat(dir, file == BPF_OD ? "pp_od_clk_voltage" : "power1_cap", O_WRONLY | O_CLOEXEC | O_NOCTTY | O_NOFOLLOW)) < 0) err = errno;
    else {
        if (reached) *reached = 1;
        L->reached = 1;
        r = write(fd, text, l);
        if (r < 0) err = errno;
        else if ((size_t)r != l) err = EIO;
        if (close(fd) && !err) err = errno;
        /* amdgpu (smu_v14_0_2_set_ppt_limit) first sets the firmware's message limit, then uploads the percentage
           above it: a failure there leaves the limit moved */
        if (err && file == BPF_POWER) L->power_failed = 1;
    }
    if (err && !L->reached && !L->unreached_err && !(reached && *reached)) L->unreached_err = err;   /* (3.0 triple check) */
    bd_puts(L->o, L->first ? "" : ",");
    L->first = 0;
    bd_puts(L->o, "{\"file\":");
    bd_jstr(L->o, file == BPF_OD ? "pp_od_clk_voltage" : "power1_cap");
    bd_puts(L->o, ",\"text\":");
    bd_jstr(L->o, text);
    bd_puts(L->o, ",\"result\":");
    bd_jstr(L->o, err == EHOSTDOWN ? "not written: the card is asleep or going to sleep (or its power state cannot be read)" :
                  err == ECANCELED ? "not written: the kernel reported a GPU reset of this card during the change" : err ? strerror(err) : "ok");
    bd_puts(L->o, "}");
    if (L->dn < sizeof L->done)
        L->dn += (size_t)snprintf(L->done + L->dn, sizeof L->done - L->dn, "%s%s%s", L->dn ? ", " : "", text, err ? " (refused)" : "");
    return err;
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

static void values_text(const bc_card *g, char *b, size_t n)
{
    snprintf(b, n, "voltage offset %d mV, core clock offset %d MHz, memory clock %d MHz, power limit %d W",
             g->vo_mv, g->sclk_off_mhz, g->mclk_max_mhz, g->cap_w);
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
    if (!bp_power_ok(p->want_power_w, g->cap_w, g->cap_default_w, g->cap_max_w)) CHK(p->want_power_w, g->cap_w, "power limit", "W");
#undef CHK
}

/* the power limit of `was` written back (its exact microwatts when known) because the card now reads another one
   (*now): through the planner's checks (inside the card's range as it reads now; by construction it is, as it was
   the card's own value, but it is checked again), then read back. 0 = it reads as before again (a limit above the
   factory one may read up to one step lower); 1 = the planner refuses it (m says why, nothing written); 2 = the
   write failed (m: the error); 3 = written, but it does not read as before (*now: what it reads, or cap_w BC_NONE) */
static int power_back(const wr_card *w, const bp_limits *L, const bc_card *was, bc_card *now, wr_log *Lg, char *m, size_t n)
{
    bp_want pw;
    bp_plan pp;
    const char *code;
    int err;
    memset(&pw, 0, sizeof pw);
    if (n) m[0] = 0;
    pw.has_power = 1; pw.power_w = was->cap_w;
    pw.rewrite = pw.override_lact = pw.past_suggested_cap = pw.above_factory_power = 1;   /* the service's own follow-up */
    if (was->cap_w == BC_NONE) { snprintf(m, n, "it was not known before"); return 1; }
    if (bp_make(now, L, &pw, 0, &pp, &code, m, n)) return 1;
    if (pp.n != 1) { snprintf(m, n, "the planner made no single power-limit write"); return 1; }
    if (was->cap_uw >= 0 && (was->cap_uw + 500000) / 1000000 == was->cap_w) snprintf(pp.w[0].text, sizeof pp.w[0].text, "%lld", was->cap_uw);
    if ((err = write_one(w, BPF_POWER, pp.w[0].text, Lg, NULL))) {
        snprintf(m, n, "%s", err == ECANCELED ? "the kernel reported a GPU reset of this card meanwhile, so nothing more is written to it" : strerror(err));
        return 2;
    }
    if (reread(w, now)) { now->cap_w = BC_NONE; return 3; }
    return bp_power_ok(was->cap_w, now->cap_w, now->cap_default_w, now->cap_max_w) ? 0 : 3;
}

static int is_commit(const bp_write *w) { return w->file == BPF_OD && (!strcmp(w->text, "c") || !strcmp(w->text, "r")); }

/* the plan's writes in order. *committed = a commit ("c" or "r") went through. *staged = how far the staged table may
   differ from before: up to and including a refused staging write that reached the driver (amdgpu can keep part of a
   refused value: it assigns a highest memory clock before refusing one below the lowest). Right before every "c"
   (also the one after "r": nothing may be staged between the two) the table is read again: SRS's own values must show as staged, and every
   other value the commit sends along must be inside the limits; *nc / carry list those. The OverDrive fan settings
   (gpu_od/fan_ctrl, which the commit sends too and SRS never sets) are read at the start and again right before every
   "c": a difference means another program staged a fan value meanwhile, and nothing is committed (-3). After "r"
   (which puts the factory fan settings in place and commits them) they are read afresh. After the commit the power
   limit is checked and, if the commit changed it and the plan does not set it, written back through the planner's
   checks. 0 = all written; -1 = a write failed; -3 = SRS did not commit because of what the table holds; why says */
static int run_plan(const wr_card *w, const bd_request *rq, const bc_card *g, const bp_limits *L, const bp_plan *p, wr_log *Lg,
                    int *committed, int *staged, int *nc, bp_carry *carry, char *why, size_t n)
{
    int i, err, reached, sets_power = 0;
    bc_fan *fan0 = malloc(2 * sizeof *fan0), *fan1;
    *committed = 0;
    if (staged) *staged = 0;
    if (nc) *nc = 0;
    if (!fan0) { snprintf(why, n, "out of memory; nothing was written"); return -1; }
    fan1 = fan0 + 1;
    bc_read_fan(&w->d, fan0);   /* the fan settings at the start of the plan */
#define RET(v) do { free(fan0); return (v); } while (0)
    for (i = 0; i < p->n; i++) if (p->w[i].file == BPF_POWER) sets_power = 1;
    for (i = 0; i < p->n; i++) {
        if (is_commit(&p->w[i]) && rq && !same_card(w, rq)) {   /* the identity once more, right before it counts */
            snprintf(why, n, "the card at PCI %s no longer reads as the card the request names; nothing was committed", rq->pci);
            RET(-1);
        }
        if (!strcmp(p->w[i].text, "c") && p->w[i].file == BPF_OD) {   /* "c" sends the whole staged table (also the one after "r") */
            bc_card t;
            bp_carry cc[BP_MAX_CARRY];
            int k = 0;
            char bad[600];
            if (reread(w, &t) || t.asleep) { snprintf(why, n, "the card's table cannot be read right before the commit (is it going to sleep?); nothing was committed"); RET(-1); }
            if (bp_carried(&t, L, p, 1, &k, cc, bad, sizeof bad)) {
                snprintf(why, n, "right before the commit the driver's table holds something SRS will not commit: %s", bad);
                RET(-3);
            }
            bc_read_fan(&w->d, fan1);
            if (bp_fan_changed(fan0, fan1, bad, sizeof bad)) {
                snprintf(why, n, "right before the commit the card's OverDrive fan settings differ from the start of this change "
                         "(another program staged fan values; the commit would send them to the card): %s", bad);
                RET(-3);
            }
            if (nc && carry) { *nc = k; memcpy(carry, cc, sizeof cc); }
        }
        err = write_one(w, p->w[i].file, p->w[i].text, Lg, &reached);
        if (err) {
            if (staged && reached && p->w[i].file == BPF_OD && !is_commit(&p->w[i])) *staged = i + 1;   /* it may have changed the table anyway */
            if (err == EHOSTDOWN) snprintf(why, n, "the card is going to sleep (powered down by the kernel), or its power state cannot be read; \"%s\" was not written", p->w[i].text);
            else if (err == ECANCELED) snprintf(why, n, "the kernel reported a GPU reset of this card during the change; \"%s\" and what follows were not written", p->w[i].text);
            else snprintf(why, n, "the driver refused \"%s\" (%s)", p->w[i].text, strerror(err));
            RET(-1);
        }
        if (!strcmp(p->w[i].text, "r") && p->w[i].file == BPF_OD) bc_read_fan(&w->d, fan0);   /* the factory fan settings, committed */
        if (is_commit(&p->w[i]) || p->w[i].file == BPF_POWER) *committed = 1;   /* a power limit takes effect at once */
        else if (p->w[i].file == BPF_OD && staged) *staged = i + 1;
        if (!strcmp(p->w[i].text, "c") && !sets_power && g->cap_w != BC_NONE) {
            bc_card now;
            if (reread(w, &now)) { snprintf(why, n, "the card cannot be read after the commit"); RET(-1); }
            if (now.cap_w != g->cap_w) {   /* SMU 14: a commit can put the power limit back to its default */
                char m[400];
                int pb = power_back(w, L, g, &now, Lg, m, sizeof m);
                if (pb == 1) snprintf(why, n, "the commit changed the power limit from %d W to %d W, and %d W cannot be written back (%s)", g->cap_w, now.cap_w, g->cap_w, m);
                else if (pb == 2) snprintf(why, n, "the commit changed the power limit and writing it back failed (%s)", m);
                else if (pb) snprintf(why, n, "the commit changed the power limit and it does not read back as before (%d W)", g->cap_w);
                if (pb) RET(-1);
            }
        }
    }
    RET(0);
#undef RET
}

/* nothing was committed: every line of the staged table that SRS touched (the first `staged` writes of p, a refused
   one included) goes back to what the file showed before - staging only, no commit - so SRS's values do not wait in
   the driver for the next commit by any program. The file shows the staged table, so it decides: a line that already
   shows its earlier value is not written, and after the writes every touched line must show it (a write the driver
   refuses can still have set it: amdgpu assigns a memory clock before it checks it). A touched line that shows
   neither SRS's value nor the earlier one holds what another program staged on it: it is set back as well (SRS's
   staging overwrote that program's value anyway), and over names it ("" = none). Lines SRS did not touch, and the
   fan settings, are never written. 0 = done; else why it failed */
static int stage_back(const wr_card *w, const bc_card *before, const bp_plan *p, int staged, wr_log *Lg, char *why, size_t n,
                      char *over, size_t on)
{
    int i, err, pass, want_m = 0, want_s = 0, want_v = 0;
    bc_card t;
    size_t o = 0, oo = 0;
    why[0] = 0;
    if (on) over[0] = 0;
    for (i = 0; i < staged && i < p->n; i++) {
        const char *x = p->w[i].text;
        if (p->w[i].file != BPF_OD) continue;
        if (!strncmp(x, "m 1 ", 4)) want_m = 1;
        else if (!strncmp(x, "s ", 2)) want_s = 1;
        else if (!strncmp(x, "vo ", 3)) want_v = 1;
    }
    if ((want_m && before->mclk_max_mhz == BC_NONE) || (want_s && before->sclk_off_mhz == BC_NONE) || (want_v && before->vo_mv == BC_NONE)) {
        snprintf(why, n, "the earlier value of a line SRS staged is not known");
        return -1;
    }
    for (pass = 0; pass < 2; pass++) {   /* pass 0: write what differs; pass 1: check */
        int rd = reread(w, &t) || t.asleep;
        struct { int on, now, was, srs; const char *fmt, *what, *vfmt; } L3[3] = {
            { want_m, t.mclk_max_mhz, before->mclk_max_mhz, p->want_mclk, "m 1 %d", "memory clock", "%d MHz" },
            { want_s, t.sclk_off_mhz, before->sclk_off_mhz, p->want_sclk, "s %d", "core clock offset", "%+d MHz" },
            { want_v, t.vo_mv, before->vo_mv, p->want_vo, "vo %d", "voltage offset", "%+d mV" } };
        int k;
        for (k = 0; k < 3; k++) {
            char x[40];
            if (!L3[k].on || (!rd && L3[k].now == L3[k].was)) continue;
            snprintf(x, sizeof x, L3[k].fmt, L3[k].was);
            if (pass == 0 && !rd && L3[k].now != L3[k].srs && L3[k].now != BC_NONE && oo < on) {   /* another program's value on SRS's line */
                char v[40];
                snprintf(v, sizeof v, L3[k].vfmt, L3[k].now);
                oo += (size_t)snprintf(over + oo, on - oo, "%s%s %s", oo ? ", " : "", L3[k].what, v);
            }
            if (pass == 0) {
                if ((err = write_one(w, BPF_OD, x, Lg, NULL)) == EHOSTDOWN) { snprintf(why, n, "staging \"%s\" back failed (the card is going to sleep)", x); return -1; }
                if (err == ECANCELED) { snprintf(why, n, "staging \"%s\" back was not done: the kernel reported a GPU reset of this card meanwhile", x); return -1; }
            } else if (o < n)
                o += (size_t)snprintf(why + o, n - o, "%s%s", o ? "; " : "", rd ? "the table cannot be read again" : x);
            if (pass == 1 && rd) break;
        }
    }
    if (o) {
        char t2[300];
        snprintf(t2, sizeof t2, "%s", why);
        snprintf(why, n, "the driver's table does not show the earlier values again (still to be staged back: %s)", t2);
        return -1;
    }
    return 0;
}

int bd_write_lock(int ms)
{
    if (lock_within(ms)) return -1;
    pthread_mutex_lock(&busy_lock);
    busy_since = mono_ms();
    pthread_mutex_unlock(&busy_lock);
    return 0;
}

void bd_write_unlock(void)
{
    pthread_mutex_lock(&busy_lock);
    busy_since = 0;
    pthread_mutex_unlock(&busy_lock);
    pthread_mutex_unlock(&write_lock);
}

void bd_write(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_gates gt;
    bc_card cards[BC_MAXGPU], before, after;
    bp_plan plan;
    wr_card W;
    bp_want want = rq->want;
    const char *code = NULL;
    char msg[1400], why[600], p[400];
    struct stat sb;
    wr_log L;
    bp_carry carry[BP_MAX_CARRY];
    int lact, failed = 0, committed = 0, staged = 0, nc = 0, rc, n, i, found = 0, after_read = 1, noted = 0, gated = 0;
    o->n = 0;
    o->full = 0;
    memset(&L, 0, sizeof L);
    memset(&W, 0, sizeof W);
    W.d.dev = W.d.hw = -1;
    W.ctx = ctx;
    L.o = o;
    L.first = 1;
    if (bd_write_lock(BD_LOCK_WAIT_MS)) { bd_error(o, "busy", "another change to a graphics card is still in progress; try again in a moment"); return; }
    memset(&gt, 0, sizeof gt);
    bp_limits_default(&gt.limits);
    gt.limits_ok = 1;
    if (ctx->gates) ctx->gates(&gt);
    if (!bd_writes_allowed(&gt, &code, msg, sizeof msg)) { bd_error(o, code, msg); goto out; }
    /* the tuning session (phase 5): only a request that names the open session may change its card */
    if (bs_write_gate(ctx, rq, &code, msg, sizeof msg)) { bd_error(o, code, msg); goto out; }
    gated = 1;
    /* the quiet wait: nothing is written to a card for 15 s after the kernel reported a reset of it (design 4.6) */
    {
        long long q = rw_quiet_left_ms(rq->pci);
        if (q > 0) {
            snprintf(msg, sizeof msg, "the GPU was just reset: the kernel reported a reset of the card at PCI %s (or lost some of its device events) less "
                                      "than %d s ago. SRS's GPU service writes nothing to it until the kernel has reported no reset for that long "
                                      "(%lld s left); nothing was changed", rq->pci, RW_QUIET_MS / 1000, (q + 999) / 1000);
            bd_error(o, "reset-wait", msg);
            goto out;
        }
    }
    snprintf(p, sizeof p, "%s/run/tux-burnerd.sock", ctx->root);
    if (!stat(p, &sb)) {
        bd_error(o, "other-service", "Tux Burner's service (tux-burnerd) is running too. Two GPU services must not change the same card; "
                                     "stop it first: sudo systemctl disable --now tux-burnerd.service");
        goto out;
    }
    if ((rc = bc_corectrl_running(ctx->root))) {
        if (rc < 0) bd_error(o, "other-service", "the GPU service cannot read the list of running programs (/proc), so it cannot tell whether "
                                                 "CoreCtrl's helper runs; nothing was changed");
        else bd_error(o, "other-service", "CoreCtrl's helper is running. Two programs must not change the same card's settings; quit CoreCtrl "
                                          "(and stop its helper) first");
        goto out;
    }
    /* the card: found among the service's own list (never woken), then held open */
    n = bc_cards(ctx->root, cards, BC_MAXGPU, 0);
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, rq->pci)) { W.card = cards[i]; found = 1; break; }
    if (!found || bc_open_dirs(ctx->root, &W.card, &W.d) || reread(&W, &before)) {
        snprintf(msg, sizeof msg, "no graphics card at PCI %s", rq->pci);
        bd_error(o, "no-card", msg);
        goto out;
    }
    if (strcmp(before.pci, rq->pci) || before.vendor_id != rq->vendor_id || before.device_id != rq->device_id || before.sub_vendor != rq->sub_vendor ||
        before.sub_device != rq->sub_device) {
        snprintf(msg, sizeof msg, "the card at PCI %s is not the one the request names: it is %04x:%04x (subsystem %04x:%04x), the request "
                                  "names %04x:%04x (subsystem %04x:%04x). Nothing was changed; ask gpu_capabilities again",
                 rq->pci, before.vendor_id & 0xffff, before.device_id & 0xffff, before.sub_vendor & 0xffff, before.sub_device & 0xffff,
                 rq->vendor_id & 0xffff, rq->device_id & 0xffff, rq->sub_vendor & 0xffff, rq->sub_device & 0xffff);
        bd_error(o, "wrong-card", msg);
        goto out;
    }
    lact = bc_lact_running(ctx->root);
    if (bp_make(&before, &gt.limits, &want, lact, &plan, &code, msg, sizeof msg)) { bd_error(o, code, msg); goto out; }
    /* the start-up profile's guard: SRS changes a card in this boot, noted before the first write (and before a return
       spends its one attempt). While a start-up profile is on and the note cannot be written, an unclean shutdown after
       this change would not be seen, so nothing is written - except "back to factory settings", which must always work */
    if (plan.n && bb_note_tuned() && !want.reset) {
        bd_error(o, "state-unwritable", "the GPU service cannot note in its state folder that it changes a card in this start of the PC (a full or "
                                         "read-only disk?). A start-up profile is on, and without that note a freeze or hard reset after this "
                                         "change would not turn it off, so the service writes nothing. \"Go back to factory settings\" still "
                                         "works; or turn the start-up profile off first (sysreport-search burner startup off)");
        goto out;
    }
    /* the automatic return notes on disk that it begins writing (its one attempt), only now that every check passed */
    if (plan.n && ctx->before_writes && ctx->before_writes(ctx->before_arg)) {
        bd_error(o, "state-unwritable", "the GPU service could not note in its state folder that it is about to write (a full or read-only "
                                         "disk?), so it writes nothing: a restart in the middle could otherwise write a second time");
        goto out;
    }
    if (plan.n) ctx->writes_started = 1;

    bd_puts(o, "{\"ok\":true,\"result\":{\"pci\":");
    bd_jstr(o, before.pci);
    bd_puts(o, ",\"card\":");
    bd_jstr(o, before.card);
    bd_putf(o, ",\"method\":\"%s\",\"lact_running\":%s,\"override_lact\":%s,\"writes\":[", bd_method_name(rq->method),
            lact ? "true" : "false", want.override_lact ? "true" : "false");
    /* "how it was" (phase 5): the card's values right before SRS's first change since the PC started */
    if (plan.n) noted = bs_note_start(&before) == 1;
    rc = run_plan(&W, rq, &before, &gt.limits, &plan, &L, &committed, &staged, &nc, carry, why, sizeof why);
    ctx->writes_reached = L.reached;
    ctx->unreached_err = L.unreached_err;
    if (rc) failed = rc == -3 ? 3 : 2;
    /* nothing of this first change reached the card (refused before the commit, or by the driver while staging): the
       note is taken back, so a later first change does not go back to it (design 7.w item 15) */
    if (noted && !committed && !L.power_failed) bs_forget_start(&before);
    bd_puts(o, "]");
    if (reread(&W, &after)) {
        if (!failed) { failed = 1; snprintf(why, sizeof why, "the card cannot be read after the change"); }
        after = before;
        after_read = 0;   /* (after holds the values from before: never reported as read) */
    } else if (!failed) {
        mismatch(&plan, &after, why, sizeof why);
        if (why[0]) failed = 1;
    }
    if (failed) {
        char rwhy[300] = "", left[300] = "", state[300], skipped[400] = "";
        bp_plan back;
        bc_card fin;
        wr_log R;
        bd_buf tmp = { 0 };
        size_t l;
        memset(&R, 0, sizeof R);
        R.o = &tmp;
        R.first = 1;
        back.n = 0;
#define ADD(...) do { if (l < sizeof msg) l += (size_t)snprintf(msg + l, sizeof msg - l, __VA_ARGS__); } while (0)
        if (!committed && !want.reset && L.power_failed) {   /* a power limit alone, refused: it may have moved anyway */
            bc_card now = after;
            char m[400];
            int pb;
            l = (size_t)snprintf(msg, sizeof msg, "the power limit was not set: %s.", why);
            if (!after_read || after.cap_w == BC_NONE)
                ADD(" The power limit cannot be read again, so SRS cannot say what the card runs now (it was %d W before).", before.cap_w);
            else if (after.cap_w == before.cap_w && (after.cap_uw < 0 || before.cap_uw < 0 || after.cap_uw == before.cap_uw))
                ADD(" The power limit still reads %d W, as before: the card runs what it ran before.", before.cap_w);
            else {   /* amdgpu sets the firmware's message limit before the step that failed */
                ADD(" The driver had moved the power limit anyway: it read %d W afterwards (it was %d W).", after.cap_w, before.cap_w);
                pb = power_back(&W, &gt.limits, &before, &now, &R, m, sizeof m);
                if (!pb) ADD(" SRS wrote the earlier %d W back, and it reads %d W again.", before.cap_w, now.cap_w);
                else if (pb == 1) ADD(" SRS did not write the earlier %d W back (%s): the card runs at %d W now.", before.cap_w, m, after.cap_w);
                else if (pb == 2) {
                    if (reread(&W, &fin) || fin.cap_w == BC_NONE) snprintf(state, sizeof state, "nothing (it cannot be read)");
                    else snprintf(state, sizeof state, "%d W", fin.cap_w);
                    ADD(" Writing the earlier %d W back failed too (%s); the power limit now reads %s.", before.cap_w, m, state);
                }
                else if (now.cap_w == BC_NONE) ADD(" SRS wrote the earlier %d W back, but the power limit cannot be read again.", before.cap_w);
                else ADD(" SRS wrote the earlier %d W back, but it reads %d W: the card runs at %d W now.", before.cap_w, now.cap_w, now.cap_w);
            }
        } else if (!committed && !want.reset) {   /* nothing reached the card: only the staged table is set back */
            char over[200];
            int sb_rc = stage_back(&W, &before, &plan, staged, &R, rwhy, sizeof rwhy, over, sizeof over);
            if (failed == 3)
                l = (size_t)snprintf(msg, sizeof msg, "SRS did not commit: %s. A commit sends the driver's whole table to the card, so SRS "
                                     "does not commit a value it was not asked for that is outside its limits or that another program "
                                     "staged while SRS was writing. Nothing was committed, so the card runs what it ran before.", why);
            else l = (size_t)snprintf(msg, sizeof msg, "the change did not reach the card: %s. Nothing was committed, so the card runs what it ran before.", why);
            if (!staged) { /* nothing was staged either */ }
            else if (!sb_rc) {
                ADD(" The lines SRS had staged in the driver (also a refused one: the driver can keep part of a refused value) "
                    "were set back to the values it showed before (staged, not committed).");
                if (over[0]) ADD(" On those lines that also replaced what another program had staged there meanwhile (%s).", over);
                if (failed == 3) ADD(" Values another program staged on other lines, or in the fan settings, were left as they are.");
            } else ADD(" Setting the staged values back did not work (%s): a value SRS staged may still wait in the driver and would take effect "
                       "at the next commit by any program (LACT, or SRS's \"back to factory settings\").", rwhy);
        } else if (want.reset) {   /* back to factory is never undone: say what is known */
            if (reread(&W, &fin)) fin = after;
            values_text(&fin, state, sizeof state);
            l = (size_t)snprintf(msg, sizeof msg, "back to factory settings did not fully work: %s. It is not undone. The card's file now shows: %s%s.",
                                 why, state, committed ? "" : " (the reset was not committed; these may be staged values)");
        } else {   /* committed, then something failed: the earlier values back, inside the limits only */
            bp_restore(&after, &before, &gt.limits, &plan, &back, skipped, sizeof skipped);
            if (back.n) { int c2, s2; run_plan(&W, NULL, &after, &gt.limits, &back, &R, &c2, &s2, NULL, NULL, rwhy, sizeof rwhy); }
            if (reread(&W, &fin)) fin = after;
            mismatch(&back, &fin, left, sizeof left);
            l = (size_t)snprintf(msg, sizeof msg, "the card did not take the whole change: %s. Another program may be changing this card.", why);
            if (back.n && !rwhy[0] && !left[0]) ADD(" The earlier values were put back.");
            else if (back.n) ADD(" Putting the earlier values back did not fully work: %s%s%s.", rwhy, rwhy[0] && left[0] ? "; " : "", left);
            if (skipped[0]) ADD(" Not put back, because SRS never writes a value outside its limits: %s.", skipped);
        }
#undef ADD
        bd_buf_free(&tmp);
        bd_error(o, failed == 3 ? "foreign-value" : failed == 2 ? "write-failed" : "read-back", msg);
        snprintf(ctx->log, sizeof ctx->log, "user %u: %s on %s (PCI %s) FAILED: %s; writes: %s; set back: %s", ctx->uid,
                 bd_method_name(rq->method), before.card, before.pci, why, L.dn ? L.done : "none", R.dn ? R.done : "none");
        goto out;
    }
    values(o, "before", &before);
    values(o, "after", &after);
    bd_putf(o, ",\"changed\":%s,\"also_committed\":{", plan.n ? "true" : "false");
    for (i = 0; i < nc; i++) { bd_puts(o, i ? "," : ""); bd_jint(o, carry[i].key, carry[i].value); }
    bd_puts(o, "},\"note\":");
    {   /* the plan's remark, and what the commit sent along: amdgpu's "c" sends the whole table, not only SRS's values */
        char note[700], ct[400];
        size_t l = (size_t)snprintf(note, sizeof note, "%s", plan.note);
        bp_carry_text(carry, nc, ct, sizeof ct);
        if (nc && l < sizeof note)
            snprintf(note + l, sizeof note - l, "%sthe commit also sent the driver's other values as its table showed them, all inside SRS's "
                     "limits: %s (already on the card, or staged by another program: the driver does not say which)", l ? "; " : "", ct);
        bd_jstr(o, note);
    }
    bd_puts(o, "}}\n");
    if (plan.n)
        snprintf(ctx->log, sizeof ctx->log, "user %u: %s on %s (PCI %s)%s: %s; read back as written", ctx->uid, bd_method_name(rq->method),
                 before.card, before.pci, lact ? " while LACT runs (override_lact)" : "", L.done);
out:
    if (gated) bs_write_seen(ctx, rq);   /* the end of a change that named the session: a heartbeat too (3.0 triple check) */
    bc_close_dirs(&W.d);
    bd_write_unlock();
}
