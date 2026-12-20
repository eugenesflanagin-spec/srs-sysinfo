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
 *   5. the writes: pp_od_clk_voltage and power1_cap only (the fan requests: their three fan files, bd_write_fan below), as the kernel's own commands. amdgpu STAGES "m", "s" and
 *      "vo" in its table, and the file shows that staged table; only the commit "c" (or "r") reaches the card. If a
 *      staging write fails (or a commit is not handed to the driver at all), nothing reached the card: the service
 *      stages the values the file showed before back (staging only, no commit), so its own values do not wait in the
 *      driver for somebody else's commit, and says if that did not work. A commit that WAS handed to the driver and
 *      then failed may have reached the card anyway (RTM review M29: amdgpu uploads the table first and can report an
 *      error of the step after it), and the file cannot tell: it is handled as committed - the earlier values are
 *      put back with a commit and read back, and the answer says the commit's result is not known. A REFUSED staging line is set
 *      back too: amdgpu assigns a highest memory clock before it refuses one below the lowest. The file (the staged
 *      table) decides what is set back and whether that worked. Right before the commit the table is read again:
 *      "c" sends the driver's WHOLE staged table to the card, so SRS's own values must show as staged and every other
 *      value in it must be inside SRS's limits; else nothing is committed ("foreign-value", SRS's lines set back;
 *      a line SRS staged that another program changed meanwhile is set back too, and the answer says so; other
 *      lines are left alone). The OverDrive fan settings (gpu_od/fan_ctrl, the same driver table, never set by THIS path - only by bd_write_fan)
 *      are read at the start of the plan and again right before every "c" (afresh after "r", which commits the
 *      factory ones): a difference means another program staged a fan value meanwhile, so nothing is committed
 *      ("foreign-value", the files named). A fan value staged BEFORE the plan started cannot be seen (the driver
 *      shows only its staged table). A successful answer lists the other values the commit sent along ("also_committed";
 *      for a fan commit and the line-by-line factory reset: the values the driver's table showed, which on Linux before
 *      7.3.9 that commit may not keep - nothing staged them again, fan_od_kept_text);
 *      a refused power-limit write (no commit) is followed by a read of the power limit: amdgpu sets the firmware's
 *      message limit before the step that can fail, so it may have moved; then the earlier value is written back
 *      (through the planner's checks) and the answer says what the card reads;
 *      4.2.1 (drm/amd 5935): the power limit is written BETWEEN the staged lines and the commit (burner_plan.h says why),
 *      and that power-limit write is checked like a commit (the table, SRS's own lines as staged, the fan settings, the
 *      card's identity): on older kernels it sends the staged table to the card. One that reached the driver and failed
 *      is handled like a commit that failed (it may have reached the card);
 *   6. after a commit in a plan that does not write the power limit: the power limit is read again and, if the commit
 *      changed it (SMU 14 can), the earlier value is written back - through the planner's checks; a failed write-back is
 *      an error, never ignored. (4.2.1, drm/amd 5935: when the earlier limit or the one it reads now is above factory,
 *      the write-back is a repair - the plan's values and the card's others staged again, the earlier limit, one more
 *      commit - and only if that does not hold the limit alone, with a warning (cap_repair); at or below factory the
 *      limit alone, which sends no table on the older kernels either and cannot drop the undervolt);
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
#include "burnerd_nvidia.h"
#include "burner_card.h"
#include "burner_plan.h"
#include "gpu_tune.h"   /* GTUNE_ERR_MAX only: the size check at msg[] below (no GUI, no I/O in this header) */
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
    int last_reached;               /* the last write was handed to the driver */
    int commit_unknown;             /* a commit ("c" / "r") was handed to the driver and failed: it may have reached the card (M29) */
    int commit_i;                   /* run_plan: the index of that commit in its plan (RTM fix F1 M2: the return tries it once more) */
    int commit_ok;                  /* run_plan: a commit write ("c" / "r") succeeded (R3 review B1: the return's second try) */
    int cap_moved;                  /* run_plan: SRS's own commit moved the power limit (SMU 14), not another program */
    int cap_repair;                 /* 4.2.1, run_plan step 6: 1 = the limit was put back by staging the values again, the power
                                       limit and one more commit; 2 = only by writing the power limit alone after the commit */
} wr_log;

typedef struct {
    const bd_ctx *ctx;
    bc_card_dirs d;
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
    L->last_reached = 0;
    if (dir < 0) err = ENOENT;
    else if (bc_dirs_asleep(&w->d)) err = EHOSTDOWN;   /* checked right before every write: never wake it, never race it */
    else if (rw_quiet_left_ms(w->card.pci) > 0) err = ECANCELED;   /* a reset reported during the change (or the set-back) */
    else if ((fd = openat(dir, file == BPF_OD ? "pp_od_clk_voltage" : "power1_cap", O_WRONLY | O_CLOEXEC | O_NOCTTY | O_NOFOLLOW)) < 0) err = errno;
    else {
        if (reached) *reached = 1;
        L->reached = L->last_reached = 1;
        r = write(fd, text, l);
        if (r < 0) err = errno;
        else if ((size_t)r != l) err = EIO;
        if (close(fd) && !err) err = errno;
        /* amdgpu (smu_v14_0_2_set_ppt_limit) first sets the firmware's message limit, then uploads the percentage
           above it: a failure there leaves the limit moved */
        if (err && file == BPF_POWER) L->power_failed = 1;
        if (err && file == BPF_OD && (!strcmp(text, "c") || !strcmp(text, "r"))) L->commit_unknown = 1;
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

/* RTM review L41: a value the card does not report (BC_NONE: an RDNA 3 card has no core clock offset, a power limit that
   cannot be read again) is left out of the text, never printed as -2147483648 */
static void values_text(const bc_card *g, char *b, size_t n)
{
    size_t o = 0;
    if (n) b[0] = 0;
#define VT(v, ...) do { if ((v) != BC_NONE && o < n) { o += (size_t)snprintf(b + o, n - o, "%s", o ? ", " : ""); \
                        if (o < n) o += (size_t)snprintf(b + o, n - o, __VA_ARGS__); } } while (0)
    VT(g->vo_mv, "voltage offset %d mV", g->vo_mv);
    VT(g->sclk_off_mhz, "core clock offset %d MHz", g->sclk_off_mhz);
    VT(g->mclk_max_mhz, "memory clock %d MHz", g->mclk_max_mhz);
    VT(g->cap_w, "power limit %d W", g->cap_w);
#undef VT
    if (!o && n) snprintf(b, n, "no value SRS can read");
}

/* (RTM review L41) a power limit for a message: "N W", or "not reported" when it cannot be read */
static const char *w_txt(int v, char *b, size_t n)
{
    if (v == BC_NONE) snprintf(b, n, "not reported"); else snprintf(b, n, "%d W", v);
    return b;
}

/* (RTM review L41) how WHAT ("the commit") moved the power limit: "the commit VERB the power limit from A W to B W",
   or, when it cannot be read any more, "after the commit the power limit is not reported (it was A W)" */
static const char *moved_txt(const char *what, const char *verb, int was, int now, char *b, size_t n)
{
    char x[24], y[24];
    if (now == BC_NONE) snprintf(b, n, "after %s the power limit is not reported (it was %s)", what, w_txt(was, x, sizeof x));
    else snprintf(b, n, "%s %s the power limit from %s to %s", what, verb, w_txt(was, x, sizeof x), w_txt(now, y, sizeof y));
    return b;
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
    pw.no_recommit = 1;   /* (4.2.1: one write, never a re-commit; see bd_write's step 6) */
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

/* RTM fix F1 M1 / p1-F24: after a change that committed (or whose commit may have reached the card, M29) and was then put
   back, the power limit must read as in `was` again: SMU 14 can move it with any commit, and the put-back's own commit
   compares with the card as it read after the failed one. *fin = the card now (read again here, always first). 0 = it
   reads as before (or nothing is known to compare); 1 = it had moved and was written back (m says so); -1 = it is not as
   before (m: what it reads and why it was not written back); -2 = the card cannot be read now (*fin is not usable: the
   caller says so and never "put back") */
static int power_settle(const wr_card *w, const bp_limits *L, const bc_card *was, bc_card *fin, wr_log *R, char *m, size_t n)
{
    char mv[160], pm[400], wx[24];
    bc_card now;
    int pb;
    if (n) m[0] = 0;
    if (reread(w, fin) || fin->asleep) { snprintf(m, n, "the card cannot be read again (its power limit was %s)", w_txt(was->cap_w, wx, sizeof wx)); return -2; }
    if (was->cap_w == BC_NONE) return 0;
    if (bp_power_ok(was->cap_w, fin->cap_w, fin->cap_default_w, fin->cap_max_w)) return 0;
    moved_txt("the commit", "moved", was->cap_w, fin->cap_w, mv, sizeof mv);
    if (fin->cap_w == BC_NONE) { snprintf(m, n, "%s", mv); return -1; }
    now = *fin;
    pb = power_back(w, L, was, &now, R, pm, sizeof pm);
    if (!reread(w, &now)) *fin = now;
    if (!pb) { snprintf(m, n, "%c%s; SRS wrote the earlier %d W back, and it reads %s again", mv[0] == 'a' ? 'A' : 'T', mv + 1, was->cap_w, w_txt(fin->cap_w, wx, sizeof wx)); return 1; }
    snprintf(m, n, "%s, and SRS %s (%s): the card runs at %s now", mv, pb == 1 ? "did not write it back" : pb == 2 ? "could not write it back" :
             "wrote it back but it does not read as before", pm[0] ? pm : "it does not read as before", w_txt(fin->cap_w, wx, sizeof wx));
    return -1;
}

static int is_commit(const bp_write *w) { return w->file == BPF_OD && (!strcmp(w->text, "c") || !strcmp(w->text, "r")); }

/* the plan's writes in order. *committed = a commit ("c" or "r") went through. *staged = how far the staged table may
   differ from before: up to and including a refused staging write that reached the driver (amdgpu can keep part of a
   refused value: it assigns a highest memory clock before refusing one below the lowest). Right before every "c"
   (also the one after "r": nothing may be staged between the two) the table is read again: SRS's own values must show as staged, and every
   other value the commit sends along must be inside the limits; *nc / carry list those. The OverDrive fan settings
   (gpu_od/fan_ctrl, which the commit sends too and this path never sets) are read at the start and again right before every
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
        /* 4.2.1 (drm/amd 5935): a power-limit write after SRS staged its lines, in a plan that commits, is checked like the
           commit itself - on older kernels it sends the driver's STAGED table to the card (with the power limit) */
        int uploads = is_commit(&p->w[i]) || (p->w[i].file == BPF_POWER && p->commit && i > 0 && p->w[i - 1].file == BPF_OD && !is_commit(&p->w[i - 1]));
        if (uploads && rq && !same_card(w, rq)) {   /* the identity once more, right before it counts */
            snprintf(why, n, "the card at PCI %s no longer reads as the card the request names; nothing was committed", rq->pci);
            RET(-1);
        }
        /* 3.0 phase 11 triple check: the other GPU tools once more right before a write that counts (the commit, the power
           limit) - not for "back to factory settings", the automatic return or a set-back (rq NULL), which only move the
           card back */
        if ((is_commit(&p->w[i]) || p->w[i].file == BPF_POWER) && rq && !rq->want.reset && w->ctx && !w->ctx->internal) {
            char sp[400];
            struct stat sb;
            int cc;
            snprintf(sp, sizeof sp, "%s/run/tux-burnerd.sock", w->ctx->root);
            if (!stat(sp, &sb)) { snprintf(why, n, "Tux Burner's service (tux-burnerd) started during the change; \"%s\" was not written", p->w[i].text); RET(-1); }
            if ((cc = bc_corectrl_running(w->ctx->root))) {
                snprintf(why, n, "%s; \"%s\" was not written", cc < 0 ? "the list of running programs (/proc) cannot be read now" : "CoreCtrl's helper started during the change", p->w[i].text);
                RET(-1);
            }
            if (bc_lact_running(w->ctx->root) && !(rq->want.override_lact && L->allow_lact_override)) { snprintf(why, n, "LACT's service started during the change; \"%s\" was not written", p->w[i].text); RET(-1); }
        }
        /* RTM review M30 / L46 (the owner's decision of 2026-11-28): a power limit written with no commit of SRS's in the plan -
           on some kernels a power-limit write may send the driver's staged table too (Linux 7.4 sends the committed one;
           others were not checked) - so right before it the table must hold nothing outside SRS's limits and the fan files
           must read as at the start, as before a commit. Not for the service's own set-backs (rq NULL), back to factory or the
           session's automatic return (RTM fix F1 L4, the decision of 2026-11-28: putting the start values back must always work) */
        if (p->w[i].file == BPF_POWER && !p->commit && rq && !rq->want.reset && !(w->ctx && w->ctx->internal)) {
            bc_card t;
            bp_plan none;
            int k = 0;
            char bad[600];
            memset(&none, 0, sizeof none);
            none.want_vo = none.want_sclk = none.want_mclk = none.want_power_w = BC_NONE;
            /* (RTM fix F1 L5 / p1-F11: a table that cannot be read right now - bc_read_dirs leaves it BC_OD_NONE - cannot be judged) */
            if (reread(w, &t) || t.asleep || t.od != BC_OD_OFFSETS) {
                snprintf(why, n, "the card's table cannot be read right before the power-limit write (is it going to sleep?); nothing was written");
                RET(-1);
            }
            if (bp_carried(&t, L, &none, 0, &k, NULL, bad, sizeof bad)) {
                snprintf(why, n, "right before the power-limit write the driver's table holds something outside SRS's limits: %s", bad);
                RET(-3);
            }
            bc_read_fan(&w->d, fan1);
            if (bp_fan_changed(fan0, fan1, bad, sizeof bad)) {
                snprintf(why, n, "right before the power-limit write the card's OverDrive fan settings differ from the start of this change "
                         "(another program staged fan values): %s", bad);
                RET(-3);
            }
        }
        if ((!strcmp(p->w[i].text, "c") && p->w[i].file == BPF_OD) || (uploads && p->w[i].file == BPF_POWER)) {   /* "c" sends the whole staged table (also the one after "r") */
            bc_card t;
            bp_carry cc[BP_MAX_CARRY];
            int k = 0;
            char bad[600];
            const char *wh = p->w[i].file == BPF_POWER ? "the power-limit write (which on older kernels sends the staged table too)" : "the commit";
            if (reread(w, &t) || t.asleep) { snprintf(why, n, "the card's table cannot be read right before %s (is it going to sleep?); nothing was committed", wh); RET(-1); }
            if (bp_carried(&t, L, p, 1, &k, cc, bad, sizeof bad)) {
                snprintf(why, n, "right before %s the driver's table holds something SRS will not commit: %s", wh, bad);
                RET(-3);
            }
            bc_read_fan(&w->d, fan1);
            if (bp_fan_changed(fan0, fan1, bad, sizeof bad)) {
                snprintf(why, n, "right before %s the card's OverDrive fan settings differ from the start of this change "
                         "(another program staged fan values; the commit would send them to the card): %s", wh, bad);
                RET(-3);
            }
            if (nc && carry) { *nc = k; memcpy(carry, cc, sizeof cc); }
        }
        if (p->restaged && i >= p->restage_at && i < p->restage_at + p->restaged && p->w[i].file == BPF_OD && !(w->ctx && w->ctx->internal)) {
            /* (Fable review of 4.2.1, finding 1) a line staged again only so that the upload carries it: right before it the
               table must still show the value planned, else another program staged that line meanwhile - SRS's write would
               overwrite it unseen, and the check before the commit could no longer tell. (Not in a session's automatic
               return: what it stages are the start values, which it puts back whatever another program staged, as it does
               for the lines it changes) */
            bc_card t;
            int v = 0, now = BC_NONE;
            const char *what = "", *unit = "";
            if (reread(w, &t) || t.asleep) { snprintf(why, n, "the card's table cannot be read right before \"%s\" (is it going to sleep?); nothing was committed", p->w[i].text); RET(-1); }
            if (sscanf(p->w[i].text, "vo %d", &v) == 1) { now = t.vo_mv; what = "voltage offset"; unit = "mV"; }
            else if (sscanf(p->w[i].text, "s %d", &v) == 1) { now = t.sclk_off_mhz; what = "core clock offset"; unit = "MHz"; }
            else if (sscanf(p->w[i].text, "m 1 %d", &v) == 1) { now = t.mclk_max_mhz; what = "memory clock"; unit = "MHz"; }
            if (what[0] && now != v) {
                if (now == BC_NONE) snprintf(why, n, "right before staging the %s again (as it was, so that the commit keeps it) the line is gone "
                                         "from the driver's table (another program changed the table)", what);
                else snprintf(why, n, "right before staging the %s again (as it was, so that the commit keeps it) the driver's table shows "
                              "%s %d %s, not the %d %s it showed at the start of this change (another program changed the table)", what, what, now, unit, v, unit);
                RET(-3);
            }
        }
        err = write_one(w, p->w[i].file, p->w[i].text, Lg, &reached);
        if (err) {
            if (staged && reached && p->w[i].file == BPF_OD && !is_commit(&p->w[i])) *staged = i + 1;   /* it may have changed the table anyway */
            if (err == EHOSTDOWN) snprintf(why, n, "the card is going to sleep (powered down by the kernel), or its power state cannot be read; \"%s\" was not written", p->w[i].text);
            else if (err == ECANCELED) snprintf(why, n, "the kernel reported a GPU reset of this card during the change; \"%s\" and what follows were not written", p->w[i].text);
            else snprintf(why, n, "the driver refused \"%s\" (%s)", p->w[i].text, strerror(err));
            if (reached && is_commit(&p->w[i])) Lg->commit_i = i;
            /* 4.2.1: a power-limit write that reached the driver after SRS's lines were staged: on older kernels that upload
               carried the staged table, so like a commit that failed it may have reached the card (handled as committed) */
            if (reached && uploads && p->w[i].file == BPF_POWER) {   /* (only lines the request set count: a line staged again at
                                                                        its own value changes nothing on the card) */
                int k2, lines = 0;
                for (k2 = 0; k2 < i; k2++) if (p->w[k2].file == BPF_OD && !is_commit(&p->w[k2])) lines++;
                if (lines > p->restaged) { Lg->commit_unknown = 1; Lg->commit_i = i; }
            }
            RET(-1);
        }
        if (!strcmp(p->w[i].text, "r") && p->w[i].file == BPF_OD) bc_read_fan(&w->d, fan0);   /* the factory fan settings, committed */
        if (is_commit(&p->w[i])) Lg->commit_ok = 1;
        if (is_commit(&p->w[i]) || p->w[i].file == BPF_POWER) *committed = 1;   /* a power limit takes effect at once */
        else if (p->w[i].file == BPF_OD && staged) *staged = i + 1;
        /* (RTM review L91: not after "back to factory settings" - its power limit is the driver's to set; see bd_write's note) */
        if (!strcmp(p->w[i].text, "c") && !sets_power && g->cap_w != BC_NONE && strcmp(p->w[0].text, "r") && !(rq && rq->want.reset)) {
            bc_card now;
            if (reread(w, &now)) { snprintf(why, n, "the card cannot be read after the commit"); RET(-1); }
            if (now.cap_w != g->cap_w) {   /* SMU 14: a commit can put the power limit back to its default */
                char m[400], mv[160];
                int pb;
                /* (4.2.1: the repair only when the earlier limit or the one it reads now is above factory: at or below it the
                   power-limit write sends no table on the older kernels either, so the limit alone is safe there) */
                int above = now.cap_default_w != BC_NONE && (g->cap_w > now.cap_default_w || now.cap_w > now.cap_default_w);
                Lg->cap_moved = 1;
                /* 4.2.1 (drm/amd 5935): on older kernels a commit without the power bit puts a limit above factory back to the
                   firmware's own, and a power limit written alone after the commit then drops the undervolt. So first the
                   repair: this plan's values staged again with the card's other values, the earlier power limit, one more
                   commit (bp_make's order). Only when the limit still does not read as before: the earlier limit alone */
                {
                    bp_want rw;
                    bp_plan rp;
                    const char *code;
                    char rm[600];
                    int c2 = 0, s2 = 0, j;
                    memset(&rw, 0, sizeof rw);
                    rw.rewrite = rw.override_lact = rw.past_suggested_cap = rw.above_factory_power = 1;   /* the service's own follow-up */
                    if (p->want_vo != BC_NONE) { rw.has_vo = 1; rw.vo_mv = p->want_vo; }
                    if (p->want_sclk != BC_NONE) { rw.has_sclk = 1; rw.sclk_off_mhz = p->want_sclk; }
                    if (p->want_mclk != BC_NONE) { rw.has_mclk = 1; rw.mclk_max_mhz = p->want_mclk; }
                    rw.has_power = 1; rw.power_w = g->cap_w;
                    if (above && (rw.has_vo || rw.has_sclk || rw.has_mclk) && !bp_make(&now, L, &rw, 0, &rp, &code, rm, sizeof rm) && rp.commit) {
                        for (j = 0; j < rp.n; j++)   /* (the power limit exactly as it was) */
                            if (rp.w[j].file == BPF_POWER && g->cap_uw >= 0 && (g->cap_uw + 500000) / 1000000 == g->cap_w)
                                snprintf(rp.w[j].text, sizeof rp.w[j].text, "%lld", g->cap_uw);
                        int cu = Lg->commit_unknown, ci = Lg->commit_i, rr;
                        rr = run_plan(w, rq, &now, L, &rp, Lg, &c2, &s2, NULL, NULL, rm, sizeof rm);
                        Lg->commit_unknown = cu;   /* (the repair's own failure is this plan's: its commit already counted, and a
                                                      failure below is handled as committed; commit_i stays an index of THIS plan) */
                        Lg->commit_i = ci;
                        if (!rr && !reread(w, &now) && bp_power_ok(g->cap_w, now.cap_w, now.cap_default_w, now.cap_max_w)) { Lg->cap_repair = 1; continue; }
                        if (reread(w, &now)) { snprintf(why, n, "the card cannot be read after the commit"); RET(-1); }
                    }
                }
                pb = power_back(w, L, g, &now, Lg, m, sizeof m);
                if (!pb && above) Lg->cap_repair = 2;
                moved_txt("the commit", "changed", g->cap_w, now.cap_w, mv, sizeof mv);
                if (pb == 1) snprintf(why, n, "%s, and %d W cannot be written back (%s)", mv, g->cap_w, m);
                else if (pb == 2) snprintf(why, n, "%s, and writing it back failed (%s)", mv, m);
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

/* 3.0: cards on which a fan change of SRS left fan curve points STAGED in the driver's table (its "r" could not be
   written: a GPU reset or sleep in the middle, or another program's value in the table). A later commit by SRS - any
   voltage, clock or memory-clock change, the session's automatic return, the start-up profile - would send that
   unchecked curve, so while a card is on this list such commits on it are refused ("fan-staged"), and so is a power
   limit above the factory one (3.0 phase 10 triple check: on SMU 14 in Linux 7.4 a power limit uploads the committed
   table, not the staged one, but that is not known for other kernels and SMU 13). "Back to factory settings" ("r" in
   the OverDrive table, which puts the card's own fan settings back too) and gpu_reset_fan clear it, and so does a whole
   curve inside SRS's rules that reads back as committed. Only touched under the write lock (and at the service's start,
   before the socket is served).
   3.0 phase 10 triple check: kept on disk too, in the state folder ("fan-staged", with the boot's id, as the session
   record), so a restart of the service in the same boot keeps it; an earlier boot's record is dropped (a reboot clears
   the driver's staged table). A card is put on the list BEFORE the first point of a curve is written (so a service
   killed in the middle of a curve still knows), and taken off when the change ends without anything staged. A list
   that is full counts every card as marked (fail closed). At the start of the service every card that is awake is also
   checked once (a card that is asleep then: at the first change that reads it): a staged fan curve outside SRS's rules
   (not the all-zero curve RDNA 3 shows before any is set) marks it as well, with its own words (FD_FOUND) - the
   service cannot tell a curve another program committed from points left staged */
#define BD_FAN_DIRTY_MAX 16
enum { FD_NONE = 0, FD_SRS = 1, FD_FOUND = 2 };
static char fan_dirty[BD_FAN_DIRTY_MAX][16];
static int fan_dirty_kind[BD_FAN_DIRTY_MAX];
static int fan_dirty_all;           /* the list was full, or its record could not be trusted: every card counts as marked */
static char fan_checked[BC_MAXGPU * 2][16];   /* the cards checked since the start (FD_FOUND) */
static const char *fd_root = "";
static int fan_dirty_kind_of(const char *pci)   /* FD_NONE, FD_SRS, FD_FOUND */
{
    int i;
    for (i = 0; i < BD_FAN_DIRTY_MAX; i++) if (fan_dirty[i][0] && !strcmp(fan_dirty[i], pci)) return fan_dirty_kind[i];
    return fan_dirty_all ? FD_SRS : FD_NONE;
}
static int fan_dirty_has(const char *pci) { return fan_dirty_kind_of(pci) != FD_NONE; }
/* the list to disk (state folder usable: 0 = written, -1 = not; no state folder: 0, memory only) */
static int fan_dirty_save(void)
{
    char b[1200];
    size_t o = 0;
    int i, any = fan_dirty_all;
    if (!bs_state_disk()) return 0;
    o += (size_t)snprintf(b + o, sizeof b - o, "boot = %s\n", bs_boot_id());
    if (fan_dirty_all) o += (size_t)snprintf(b + o, sizeof b - o, "all = 1\n");
    /* only SRS's own unfinished changes (FD_SRS): a curve found outside the rules is judged afresh at every start, so a mark
       for it never outlives the curve */
    for (i = 0; i < BD_FAN_DIRTY_MAX && o < sizeof b; i++)
        if (fan_dirty[i][0] && fan_dirty_kind[i] == FD_SRS) { any = 1; o += (size_t)snprintf(b + o, sizeof b - o, "card = %s %d\n", fan_dirty[i], fan_dirty_kind[i]); }
    if (!any) { bs_state_drop("fan-staged"); return 0; }
    return o < sizeof b ? bs_state_put("fan-staged", b) : -1;
}
/* mark (kind FD_SRS / FD_FOUND) or clear (FD_NONE) a card. 0 = kept on disk too (or there is no state folder) */
static int fan_dirty_set(const char *pci, int kind)
{
    int i, free_i = -1;
    if (kind == FD_NONE && fan_dirty_all) {   /* fail closed: every OTHER card the service finds now stays marked */
        bc_card cards[BC_MAXGPU];
        int n = bc_cards(fd_root, cards, BC_MAXGPU, 0), k;
        fan_dirty_all = 0;
        for (k = 0; k < n; k++) if (strcmp(cards[k].pci, pci) && !fan_dirty_has(cards[k].pci)) fan_dirty_set(cards[k].pci, FD_SRS);
    }
    for (i = 0; i < BD_FAN_DIRTY_MAX; i++) {
        if (fan_dirty[i][0] && !strcmp(fan_dirty[i], pci)) {
            if (kind == FD_NONE) fan_dirty[i][0] = 0;
            else fan_dirty_kind[i] = kind;
            return fan_dirty_save();
        }
        if (!fan_dirty[i][0] && free_i < 0) free_i = i;
    }
    if (kind != FD_NONE) {
        if (free_i < 0) fan_dirty_all = 1;   /* full: fail closed */
        else { snprintf(fan_dirty[free_i], sizeof fan_dirty[0], "%s", pci); fan_dirty_kind[free_i] = kind; }
    }
    return fan_dirty_save();
}
static int fan_checked_has(const char *pci)
{
    size_t i;
    for (i = 0; i < sizeof fan_checked / sizeof fan_checked[0]; i++) if (fan_checked[i][0] && !strcmp(fan_checked[i], pci)) return 1;
    return 0;
}

/* the card's OWN curve: what its fan_curve file showed right after a successful "r" of SRS (the card's own automatic fan
   control), per card (PCI address and ids), kept on disk across boots in the state folder ("fan-own"). The start check
   never marks a card for that curve - else a card whose own (factory) curve is outside SRS's rules would be marked at
   every start of the service, and Fans back to automatic could never clear it for good */
#define BD_FAN_OWN_MAX 16
static struct { char key[64], pts[BF_POINTS_TEXT]; } fan_own[BD_FAN_OWN_MAX];
static void own_key(const bc_card *c, char *k, size_t n)
{
    snprintf(k, n, "%s %04x:%04x:%04x:%04x", c->pci, c->vendor_id & 0xffff, c->device_id & 0xffff, c->sub_vendor & 0xffff, c->sub_device & 0xffff);
}
static const char *fan_own_of(const bc_card *c)
{
    char k[64];
    int i;
    own_key(c, k, sizeof k);
    for (i = 0; i < BD_FAN_OWN_MAX; i++) if (fan_own[i].key[0] && !strcmp(fan_own[i].key, k)) return fan_own[i].pts;
    return NULL;
}
static void fan_own_save(void)
{
    char b[BD_FAN_OWN_MAX * (64 + BF_POINTS_TEXT + 12) + 8];
    size_t o = 0;
    int i;
    if (!bs_state_disk()) return;
    for (i = 0; i < BD_FAN_OWN_MAX; i++) if (fan_own[i].key[0]) o += (size_t)snprintf(b + o, sizeof b - o, "card = %s %s\n", fan_own[i].key, fan_own[i].pts);
    if (o && o < sizeof b && bs_state_put("fan-own", b)) fprintf(stderr, "<4>srs-burnerd: the card's own fan curve could not be noted in the state folder\n");
}
/* right after a successful "r": note the curve the card shows now as its own */
static void fan_own_note(const bc_card_dirs *d, const bc_card *card)
{
    bc_fan *f = malloc(sizeof *f);
    bf_curve c;
    char k[64], t[BF_POINTS_TEXT];
    int i, j, slot = -1;
    if (!f) return;
    bc_read_fan(d, f);
    for (j = 0; j < BC_FAN_FILES && strcmp(bc_fan_names[j], "fan_curve"); j++) ;
    if (j < BC_FAN_FILES && f->state[j] == 1 && !bf_parse_curve(f->text[j], &c)) {
        own_key(card, k, sizeof k);
        bf_points_text(c.p, c.n, t, sizeof t);
        for (i = 0; i < BD_FAN_OWN_MAX; i++) {
            if (fan_own[i].key[0] && !strcmp(fan_own[i].key, k)) { slot = i; break; }
            if (!fan_own[i].key[0] && slot < 0) slot = i;
        }
        if (slot < 0) slot = 0;
        if (strcmp(fan_own[slot].key, k) || strcmp(fan_own[slot].pts, t)) {
            snprintf(fan_own[slot].key, sizeof fan_own[slot].key, "%s", k);
            snprintf(fan_own[slot].pts, sizeof fan_own[slot].pts, "%s", t);
            fan_own_save();
        }
    }
    free(f);
}

/* the start-of-service check of one card that is awake (its folders open): a staged fan curve outside SRS's rules marks it
   (FD_FOUND) - only a curve SRS can judge (points, the driver's range, 100 % allowed; not the all-zero curve) and not
   the card's own curve SRS saw after its "r". Each card once per run of the service */
static void fan_start_check(const bc_card_dirs *d, const bc_card *card)
{
    size_t i;
    bc_fan *f;
    bf_curve c;
    char why[400], t[BF_POINTS_TEXT];
    const char *pci = card->pci, *own = fan_own_of(card);
    int k;
    if (fan_checked_has(pci) || bc_dirs_asleep(d)) return;
    for (i = 0; i < sizeof fan_checked / sizeof fan_checked[0]; i++) if (!fan_checked[i][0]) { snprintf(fan_checked[i], sizeof fan_checked[0], "%s", pci); break; }
    if (!(f = malloc(sizeof *f))) return;
    bc_read_fan(d, f);
    for (k = 0; k < BC_FAN_FILES && strcmp(bc_fan_names[k], "fan_curve"); k++) ;
    if (k < BC_FAN_FILES && f->state[k] == 1 && !bf_parse_curve(f->text[k], &c) && !bf_curve_all_zero(&c) && c.n >= 2 &&
        c.t_lo != BF_NONE && c.t_hi != BF_NONE && c.s_lo != BF_NONE && c.s_hi != BF_NONE && c.s_hi >= 100 &&
        !(own && !strcmp(own, bf_points_text(c.p, c.n, t, sizeof t))) &&
        bf_check_curve(&c, c.p, c.n, why, sizeof why) && !fan_dirty_has(pci)) {
        fan_dirty_set(pci, FD_FOUND);
        fprintf(stderr, "<4>srs-burnerd: the fan curve the card at PCI %s shows is outside SRS's fan rules (%s): SRS commits no voltage or clock "
                        "change on it until its fan is back to automatic or to factory settings\n", pci, why);
    }
    free(f);
}

void bd_write_fan_load(const char *root)
{
    char b[1300], why[300];
    int r;
    bc_card cards[BC_MAXGPU];
    int n, k;
    fd_root = root ? root : "";
    {   /* the cards' own curves (kept across boots) */
        char ob[BD_FAN_OWN_MAX * (64 + BF_POINTS_TEXT + 12) + 8], *l, *nl;
        int n2 = 0;
        if (bs_state_get("fan-own", ob, sizeof ob, why, sizeof why) == 1)
            for (l = ob; l && *l && n2 < BD_FAN_OWN_MAX; l = nl) {
                char pci[16], ids[24], pts[BF_POINTS_TEXT];
                if ((nl = strchr(l, '\n'))) *nl++ = 0;
                if (sscanf(l, "card = %15s %23s %159s", pci, ids, pts) == 3 && bc_pci_ok(pci)) {
                    snprintf(fan_own[n2].key, sizeof fan_own[n2].key, "%s %s", pci, ids);
                    snprintf(fan_own[n2].pts, sizeof fan_own[n2].pts, "%s", pts);
                    n2++;
                }
            }
    }
    r = bs_state_get("fan-staged", b, sizeof b, why, sizeof why);
    if (r < 0) {
        fan_dirty_all = 1;
        fprintf(stderr, "<3>srs-burnerd: the record of fan curves left staged cannot be trusted (%s): every card counts as marked (fan-staged) "
                        "until its fan is put back to automatic or to factory settings\n", why);
    } else if (r == 1) {
        char *l = b, *nl;
        int same = 0;
        for (; l && *l; l = nl) {
            char pci[16];
            int kind = FD_SRS;
            if ((nl = strchr(l, '\n'))) *nl++ = 0;
            if (!strncmp(l, "boot = ", 7)) same = bs_boot_id()[0] && !strcmp(l + 7, bs_boot_id());
            else if (same && !strcmp(l, "all = 1")) fan_dirty_all = 1;
            else if (same && sscanf(l, "card = %15s %d", pci, &kind) >= 1 && bc_pci_ok(pci)) fan_dirty_set(pci, kind == FD_FOUND ? FD_FOUND : FD_SRS);
        }
        if (!same) bs_state_drop("fan-staged");   /* an earlier boot's: the driver's staged table is gone */
        else {
            int i;
            if (fan_dirty_all) fprintf(stderr, "<4>srs-burnerd: every card is marked fan-staged (kept from before this start of the service)\n");
            for (i = 0; i < BD_FAN_DIRTY_MAX; i++)
                if (fan_dirty[i][0]) fprintf(stderr, "<4>srs-burnerd: the card at PCI %s is marked fan-staged (kept from before this start of the service)\n", fan_dirty[i]);
        }
    }
    n = bc_cards(fd_root, cards, BC_MAXGPU, 0);
    for (k = 0; k < n; k++) {
        bc_card_dirs d;
        if (cards[k].asleep || strcmp(cards[k].vendor, "amd") || bc_open_dirs(fd_root, &cards[k], &d)) continue;
        fan_start_check(&d, &cards[k]);
        bc_close_dirs(&d);
    }
}

static int fan_auto_back(const wr_card *w, const bp_limits *L, char *done, size_t dn);   /* below, with the fan */
static int fan_curve_is_own(const wr_card *w, const bc_card *card);
static int fan_dir(const wr_card *w);
static int fan_owner(const char *root, const char **code, char *msg, size_t n);

/* the checks every change begins with (the write lock is held): the agreement and the limits, the tuning session's gate
   (*gated set once it passed), the quiet wait after a reset, no other GPU service (Tux Burner's, CoreCtrl's helper), the
   card found among the service's own list, held open, and its identity. 0 = go on; -1 = refused (the answer is in o) */
static int pre_write(bd_ctx *ctx, const bd_request *rq, bd_buf *o, bd_gates *gt, wr_card *W, bc_card *before, int *gated)
{
    bc_card cards[BC_MAXGPU];
    const char *code = NULL;
    char msg[1400], p[400];
    struct stat sb;
    int rc, n, i, found = 0;
    memset(gt, 0, sizeof *gt);
    bp_limits_default(&gt->limits);
    gt->limits_ok = 1;
    if (ctx->gates) ctx->gates(gt);
    if (!bd_writes_allowed(gt, &code, msg, sizeof msg)) { bd_error(o, code, msg); return -1; }
    /* the tuning session (phase 5): only a request that names the open session may change its card */
    if (bs_write_gate(ctx, rq, &code, msg, sizeof msg)) { bd_error(o, code, msg); return -1; }
    *gated = 1;
    /* the quiet wait: nothing is written to a card for 15 s after the kernel reported a reset of it (design 4.6) */
    {
        long long q = rw_quiet_left_ms(rq->pci);
        if (q > 0) {
            snprintf(msg, sizeof msg, "the GPU was just reset: the kernel reported a reset of the card at PCI %s (or lost some of its device events) less "
                                      "than %d s ago. SRS's GPU service writes nothing to it until the kernel has reported no reset for that long "
                                      "(%lld s left); nothing was changed", rq->pci, RW_QUIET_MS / 1000, (q + 999) / 1000);
            bd_error(o, "reset-wait", msg);
            return -1;
        }
    }
    snprintf(p, sizeof p, "%s/run/tux-burnerd.sock", ctx->root);
    if (!stat(p, &sb)) {
        bd_error(o, "other-service", "Tux Burner's service (tux-burnerd) is running too. Two GPU services must not change the same card, and "
                                     "SRS 3.0 replaces Tux Burner: switch it off with Switch them off... on the SRS Burner tab's Try a "
                                     "setting page (its files are kept), or: sudo systemctl disable --now tux-burnerd.service");
        return -1;
    }
    if ((rc = bc_corectrl_running(ctx->root))) {
        if (rc < 0) bd_error(o, "other-service", "the GPU service cannot read the list of running programs (/proc), so it cannot tell whether "
                                                 "CoreCtrl's helper runs; nothing was changed");
        else bd_error(o, "other-service", "CoreCtrl's helper is running. Two programs must not change the same card's settings; quit CoreCtrl "
                                          "(and stop its helper) first");
        return -1;
    }
    /* the card: found among the service's own list (never woken), then held open */
    n = bc_cards(ctx->root, cards, BC_MAXGPU, 0);
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, rq->pci)) { W->card = cards[i]; found = 1; break; }
    if (!found || bc_open_dirs(ctx->root, &W->card, &W->d) || reread(W, before)) {
        snprintf(msg, sizeof msg, "no graphics card at PCI %s", rq->pci);
        bd_error(o, "no-card", msg);
        return -1;
    }
    if (strcmp(before->pci, rq->pci) || before->vendor_id != rq->vendor_id || before->device_id != rq->device_id || before->sub_vendor != rq->sub_vendor ||
        before->sub_device != rq->sub_device) {
        snprintf(msg, sizeof msg, "the card at PCI %s is not the one the request names: it is %04x:%04x (subsystem %04x:%04x), the request "
                                  "names %04x:%04x (subsystem %04x:%04x). Nothing was changed; ask gpu_capabilities again",
                 rq->pci, before->vendor_id & 0xffff, before->device_id & 0xffff, before->sub_vendor & 0xffff, before->sub_device & 0xffff,
                 rq->vendor_id & 0xffff, rq->device_id & 0xffff, rq->sub_vendor & 0xffff, rq->sub_device & 0xffff);
        bd_error(o, "wrong-card", msg);
        return -1;
    }
    return 0;
}

void bd_write(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_gates gt;
    bc_card before, after;
    bp_plan plan;
    wr_card W;
    bp_want want = rq->want;
    const char *code = NULL;
    char msg[1400], why[600];
    wr_log L;
    bp_carry carry[BP_MAX_CARRY];
    int lact, failed = 0, committed = 0, staged = 0, nc = 0, rc, i, after_read = 1, noted = 0, gated = 0;
    char fan_back_log[400] = "";
    int staged_refuses, retried = 0, fab = 0, keep_fan = 0;
    o->n = 0;
    o->full = 0;
    memset(&L, 0, sizeof L);
    memset(&W, 0, sizeof W);
    W.d.dev = W.d.hw = -1;
    W.ctx = ctx;
    L.o = o;
    L.first = 1;
    L.commit_i = -1;
    if (bd_write_lock(BD_LOCK_WAIT_MS)) { bd_error(o, "busy", "another change to a graphics card is still in progress; try again in a moment"); return; }
    if (pre_write(ctx, rq, o, &gt, &W, &before, &gated)) goto out;
    if (ctx->test_build && !ctx->internal) {   /* (the test build only, SRS_BURNERD_TEST_GATE_PAUSE_MS: a moment after the gates - RTM fix p1-F14's test) */
        const char *gp = getenv("SRS_BURNERD_TEST_GATE_PAUSE_MS");
        int ms = gp ? atoi(gp) : 0;
        if (ms > 0 && ms <= 10000) { struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&ts, NULL); }
    }
    /* 3.0: an NVIDIA card goes its own way from here (burnerd_nvidia.c: NVML), after the same first checks */
    if (!strcmp(before.vendor, "nvidia")) { bd_nv_write(ctx, rq, o, &gt, &W.d, &before); goto out; }
    /* a card that was asleep when the service started is checked at its first change (FD_FOUND: a staged fan curve
       outside SRS's rules) */
    if (!fan_checked_has(before.pci)) fan_start_check(&W.d, &before);
    /* the automatic return of a session (internal) first puts the card's own automatic fan back ("r" in fan_curve), when
       the fan may be written and the table may be committed: the safest fan state, and the staged curve is gone. Only on
       a card SRS itself left staged (FD_SRS): a curve the service found outside its rules at its start (FD_FOUND) may be
       another program's, and the return does not change it. The start-up profile's note of this boot comes first (the
       "r" is a write to the card); the return's own "returning = 1" does not - a second "r" after a restart is the same */
    /* (one rule for both: what fan-staged refuses is what the return first puts the fan back for) */
    /* RTM review M30 / L46 (the owner's decision of 2026-11-28): every power-limit write counts, raising or lowering - on some
       kernels it may send the staged table (Linux 7.4 does not; others were not checked) */
    staged_refuses = want.has_vo || want.has_sclk || want.has_mclk || want.has_power;
    if (ctx->internal && !want.reset && fan_dirty_kind_of(before.pci) == FD_SRS && staged_refuses &&
        !bb_note_tuned() && (fab = fan_auto_back(&W, &gt.limits, fan_back_log, sizeof fan_back_log))) {
        bc_card now;
        /* RTM fix F1 L3: an "r" the driver answered with an error may or may not have reached the card. Only a fan curve that
           reads as the card's own (noted after an earlier "r" of SRS) clears the mark then; else the mark stays, the
           return's one attempt counts as spent (writes_started: no "r" again after every quiet wait) and the outcome says so */
        if (fab > 0 || fan_curve_is_own(&W, &before)) {
            fan_dirty_set(before.pci, FD_NONE);
            fan_own_note(&W.d, &before);
        } else ctx->writes_started = 1;
        /* RTM review L92: that "r" committed the whole table and reached the card - said in the outcome even if the return is
           refused below (ctx->fan_back) - and SMU 14 can move the power limit with a commit: checked and written back as after
           any commit */
        ctx->fan_back = fab > 0 ? 1 : 2;
        if (!reread(&W, &now)) {
            if (before.cap_w != BC_NONE && now.cap_w != before.cap_w) {
                bd_buf tmp = { 0 };
                wr_log R;
                char m[400];
                int pb;
                size_t fl = strlen(fan_back_log);
                memset(&R, 0, sizeof R);
                R.o = &tmp;
                R.first = 1;
                pb = power_back(&W, &gt.limits, &before, &now, &R, m, sizeof m);
                char mv[160];
                snprintf(fan_back_log + fl, sizeof fan_back_log - fl, "; %s, %s", moved_txt("that commit", "moved", before.cap_w, now.cap_w, mv, sizeof mv),
                         pb ? "and it could not be written back" : "written back");
                bd_buf_free(&tmp);
                if (reread(&W, &now)) now = before;
            }
            before = now;   /* the card as it is now: the return's plan starts from here */
        }
    }
    /* (the owner's answer of 2026-11-29: the automatic return of a power-limit-only change is not refused on a fan-staged card
       either - the same rule as its M30 / L46 exemption: putting start values back must always work. A return that commits
       - voltage, clock, memory clock - stays refused: its commit would send the staged fan values) */
    if (!want.reset && fan_dirty_has(before.pci) && staged_refuses && !(ctx->internal && !want.has_vo && !want.has_sclk && !want.has_mclk)) {
        int found = fan_dirty_kind_of(before.pci) == FD_FOUND, vc = want.has_vo || want.has_sclk || want.has_mclk;
        snprintf(msg, sizeof msg, "%s; a commit now would send that curve to the card, so SRS commits %s on it until the fan is put back: Fans back "
                 "to automatic (sysreport-search burner fan auto) or Go back to factory settings (burner restore stock) - while LACT or CoolerControl "
                 "controls the fan neither does it, so quit that program first, or use its own reset. Nothing was changed",
                 found ? "the fan curve this card's driver shows is outside SRS's fan rules (SRS's GPU service found it so when it started, or at "
                         "the card's first change since then; it cannot tell a curve another program set from points left staged)" :
                         "a fan change of SRS (a fan curve or zero RPM) did not finish on this card and left fan values staged in the driver's table",
                 vc ? "no voltage or clock change (and no power-limit change)" : "no power-limit change either (on some kernels a power-limit write "
                      "may send the staged table too; Linux 7.4 does not, other kernels were not checked)");
        bd_error(o, "fan-staged", msg);
        goto out;
    }
    lact = bc_lact_running(ctx->root);
    if (fan_dirty_has(before.pci)) want.no_recommit = 1;   /* (4.2.1: no re-commit on a fan-staged card: it would send the staged fan values) */
    if (bp_make(&before, &gt.limits, &want, lact, &plan, &code, msg, sizeof msg)) { bd_error(o, code, msg); goto out; }
    /* RTM fix p1-F7 (the decision of 2026-11-28): "back to factory settings" while LACT or CoolerControl controls the card's fan.
       The driver's own reset ("r") puts the card's own fan settings back too, and SRS changes the fan only when neither of
       them controls it - so then the values SRS sets are reset line by line instead ("vo 0", "s 0", one "c"; the factory
       power limit as always), and the fan is left as it is. The memory clock (and an RDNA 3 card's core clock limits) are
       not written: their factory values are known only to the driver's own reset. (4.2.1: on Linux before 7.3.9 that one "c"
       can still put the memory clock back to factory, as it is not staged again here - said in the answer; staging it
       again is fan-release work.) Said in the answer */
    if (want.reset) {
        int fd = fan_dir(&W);
        const char *oc = NULL;
        char ow[600];
        if (fd >= 0) {
            close(fd);
            if (fan_owner(ctx->root, &oc, ow, sizeof ow)) keep_fan = oc && !strcmp(oc, "lact-fan") ? 1 : 2;
        }
    }
    if (keep_fan) {
        bp_plan k = plan;
        int j;
        const char *who = keep_fan == 1 ? "LACT" : "CoolerControl";
        if (fan_dirty_has(before.pci)) {
            snprintf(msg, sizeof msg, "%s controls this card's fan, and the driver's table holds fan values SRS cannot vouch for (%s). The driver's own "
                     "reset would also reset the fan %s controls, and a commit line by line would send those fan values to the card, so SRS "
                     "does not go back to factory settings now. Quit %s (or turn its control of this card's fan off) and try again, or use the "
                     "factory reset of %s. Nothing was changed", who, fan_dirty_kind_of(before.pci) == FD_FOUND ? "a fan curve outside SRS's fan rules" :
                     "a fan change of SRS did not finish and left values staged", who, who, who);
            bd_error(o, "fan-staged", msg);
            goto out;
        }
        k.n = 0;
        k.commit = 0;
        k.want_vo = k.want_sclk = BC_NONE;
        if (before.vo_mv != BC_NONE && before.r_vo[0] != BC_NONE && before.r_vo[0] <= 0 && before.r_vo[1] >= 0) {
            snprintf(k.w[k.n].text, sizeof k.w[k.n].text, "vo 0"); k.w[k.n++].file = BPF_OD; k.want_vo = 0;
        }
        if (before.sclk_off_mhz != BC_NONE && before.r_sclk[0] != BC_NONE && before.r_sclk[0] <= 0 && before.r_sclk[1] >= 0) {
            snprintf(k.w[k.n].text, sizeof k.w[k.n].text, "s 0"); k.w[k.n++].file = BPF_OD; k.want_sclk = 0;
        }
        if (k.n) { snprintf(k.w[k.n].text, sizeof k.w[k.n].text, "c"); k.w[k.n++].file = BPF_OD; k.commit = 1; }
        for (j = 0; j < plan.n; j++) if (plan.w[j].file == BPF_POWER && k.n < BP_MAX_WRITES) k.w[k.n++] = plan.w[j];
        plan = k;
    }
    /* (RTM review M30 / L46: a power-limit change alone while the table shows a value outside SRS's limits is refused by bp_make
       itself - foreign-value - and checked again right before the power write in run_plan) */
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
    /* RTM fix F1 M2: the session's automatic return whose commit the driver answered with an error (M29: it may have reached
       the card). Its "before" is the TRIAL state, so it never puts that back (that would commit the values the return is
       there to remove). When the card is awake and its table still shows the start values staged, the rest of the plan from
       that commit on is tried ONCE more (with every check before a commit again); a second error ends it as failed with
       nothing more written */
    if (rc == -1 && ctx->internal && !want.reset && L.commit_unknown && L.commit_i >= 0 && L.commit_i < plan.n) {
        bc_card t;
        if (!reread(&W, &t) && !t.asleep && t.od == BC_OD_OFFSETS) {   /* (run_plan checks again that the start values show as staged) */
            bp_plan rest = plan;
            int c2 = 0, s2 = 0, nc2 = 0, k, ci0 = L.commit_i;
            bp_carry cr[BP_MAX_CARRY];
            char why2[600];
            rest.n = 0;
            for (k = L.commit_i; k < plan.n; k++) rest.w[rest.n++] = plan.w[k];
            L.commit_unknown = 0;
            L.commit_i = -1;
            L.commit_ok = 0;
            if (!run_plan(&W, rq, &before, &gt.limits, &rest, &L, &c2, &s2, &nc2, cr, why2, sizeof why2)) {
                rc = 0;
                committed = 1;
                nc = nc2;
                memcpy(carry, cr, sizeof cr);
                retried = 1;
            } else {
                size_t wl = strlen(why);
                /* what the second try reached (R2 review N7, R3 review B1): its commit made and something after it failed,
                   its commit answered with an error, or a failure before its commit */
                int made2 = L.commit_ok, err2 = !made2 && L.commit_i >= 0;
                /* (R4) the second try began at a power-limit write (the first failure was that upload) and it went through, then
                   the check before the commit refused: on the older kernels that write sent the staged table to the card */
                int pw2 = !made2 && !err2 && c2 && rest.n && rest.w[0].file == BPF_POWER;
                L.commit_unknown = 1;
                /* rest's index as plan's: what failed is named below; else the first try's commit (the one the try was for) */
                L.commit_i = err2 ? L.commit_i + ci0 : ci0;
                if (c2) committed = 1;
                snprintf(why + wl, sizeof why - wl, made2 ? "; SRS committed the start values once more (that commit was made), and after it: %s" :
                         err2 ? "; SRS committed the start values once more and that failed too: %s" :
                         pw2 ? "; SRS tried to commit the start values once more and wrote the power limit again, but that failed before "
                               "its commit (on Linux before 7.3.9 that power-limit write sends the staged table to the card, as a commit "
                               "does, so the start values may or may not have reached the card): %s" :
                         "; SRS tried to commit the start values once more, but that failed before its commit: %s", why2);
            }
        }
    }
    ctx->writes_reached = L.reached;
    ctx->unreached_err = L.unreached_err;
    if (rc) failed = rc == -3 ? 3 : 2;
    /* nothing of this first change reached the card (refused before the commit, or by the driver while staging): the
       note is taken back, so a later first change does not go back to it (design 7.w item 15) */
    if (noted && !committed && !L.power_failed && !L.commit_unknown) bs_forget_start(&before);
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
        memset(&back, 0, sizeof back);   /* (p1-F23: every want BC_NONE, also when bp_restore is skipped) */
        back.want_vo = back.want_sclk = back.want_mclk = back.want_power_w = BC_NONE;
#define ADD(...) do { if (l < sizeof msg) l += (size_t)snprintf(msg + l, sizeof msg - l, __VA_ARGS__); } while (0)
        if (!committed && !want.reset && L.power_failed && !L.commit_unknown) {   /* a power limit alone, refused: it may have moved anyway */
            /* RTM fix F1 M2 (the power-limit-only return): "before" is the session's trial limit then - never written back; the
               return's own start value is written once more instead (through the same checks), and what the card reads is said */
            bc_card now = after, tgt = before;
            char m[400], wx[24];
            const char *wd = ctx->internal ? "start" : "earlier", *bk = ctx->internal ? " once more" : " back";
            int pb;
            if (ctx->internal && plan.want_power_w != BC_NONE) { tgt.cap_w = plan.want_power_w; tgt.cap_uw = -1; }
            l = (size_t)snprintf(msg, sizeof msg, "the power limit was not set: %s.", why);
            if (!after_read || after.cap_w == BC_NONE)
                ADD(" The power limit cannot be read again, so SRS cannot say what the card runs now (it was %s before).", w_txt(before.cap_w, wx, sizeof wx));
            else if (after.cap_w == before.cap_w && (after.cap_uw < 0 || before.cap_uw < 0 || after.cap_uw == before.cap_uw))
                ADD(" The power limit still reads %d W, as before: the card runs what it ran before.", before.cap_w);
            else {   /* amdgpu sets the firmware's message limit before the step that failed */
                ADD(" The driver had moved the power limit anyway: it read %d W afterwards (it was %d W).", after.cap_w, before.cap_w);
                pb = power_back(&W, &gt.limits, &tgt, &now, &R, m, sizeof m);
                if (!pb) ADD(" SRS wrote the %s %d W%s, and it reads %d W%s.", wd, tgt.cap_w, bk, now.cap_w, ctx->internal ? "" : " again");
                else if (pb == 1) ADD(" SRS did not write the %s %d W%s (%s): the card runs at %d W now.", wd, tgt.cap_w, bk, m, after.cap_w);
                else if (pb == 2) {
                    if (reread(&W, &fin) || fin.cap_w == BC_NONE) snprintf(state, sizeof state, "nothing (it cannot be read)");
                    else snprintf(state, sizeof state, "%d W", fin.cap_w);
                    ADD(" Writing the %s %d W%s failed too (%s); the power limit now reads %s.", wd, tgt.cap_w, bk, m, state);
                }
                else if (now.cap_w == BC_NONE) ADD(" SRS wrote the %s %d W%s, but the power limit cannot be read again.", wd, tgt.cap_w, bk);
                else ADD(" SRS wrote the %s %d W%s, but it reads %d W: the card runs at %d W now.", wd, tgt.cap_w, bk, now.cap_w, now.cap_w);
            }
        } else if (!committed && !want.reset && !L.commit_unknown) {   /* nothing reached the card: only the staged table is set back */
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
                                 why, state, committed ? "" : L.commit_unknown ? " (the driver reported an error for the reset after it was handed over: "
                                 "amdgpu can send the table to the card before it reports one, so the reset may or may not have reached the card)" :
                                 " (the reset was not committed; these may be staged values)");
            if (keep_fan) ADD(" NOT reset in any case: the fan and the memory clock - %s controls the fan, so the driver's own reset was not used (the "
                              "voltage and core clock offsets were set line by line; on Linux before 7.3.9 a commit of those can still put the "
                              "memory clock back to factory while the file shows the old value). To reset them too: quit %s, then use Go back "
                              "to factory settings again.", keep_fan == 1 ? "LACT" : "CoolerControl", keep_fan == 1 ? "LACT" : "CoolerControl");
        } else if (ctx->internal) {
            /* RTM fix F1 M2: the session's automatic return committed (or its commit may have reached the card, and the one
               more try above did not work). Its "before" is the trial state the return is there to remove, so nothing of it
               is put back; the power limit is written back only where the return does not set one (then "before" holds the
               start value) and a commit moved it. What the card reads is said */
            char pmsg[500] = "", wx[200];
            int gone = !after_read || after.asleep, ps = 0;
            if (!gone && plan.want_power_w == BC_NONE) ps = power_settle(&W, &gt.limits, &before, &fin, &R, pmsg, sizeof pmsg);
            else if (!gone && (reread(&W, &fin) || fin.asleep)) ps = -2;
            if (ps == -2) { gone = 1; after_read = 0; }   /* (never the values from before as "what the file shows now") */
            values_text(&fin, wx, sizeof wx);
            /* (Fable review of 4.2.1, finding 12: the failed write may be the power limit, which uploads the table on older kernels) */
            int pw = L.commit_i >= 0 && L.commit_i < plan.n && plan.w[L.commit_i].file == BPF_POWER;
            l = (size_t)snprintf(msg, sizeof msg, "%s.%s%s%s", why, committed ? "" : " The driver reported this error after ",
                                 committed ? "" : pw ? "the power-limit write was handed to it (on Linux before 7.3.9 that write sends the staged "
                                                       "table to the card, as a commit does)" : "the commit was handed to it",
                                 committed ? "" : ": amdgpu can send the table to the card before it reports an error, so the start values may or "
                                 "may not have reached the card - SRS cannot tell from the file, which shows the staged table either way.");
            if (gone) ADD(" The card %s now, so SRS wrote nothing more to it.", after_read ? "is asleep (powered down by the kernel)" : "cannot be read");
            else ADD(" SRS writes nothing more: the values the card had before this return are the session's trial values, and putting those back "
                     "would undo the return. The card's file now shows: %s.", wx);
            ADD(" To be sure of the card's state: Go back to how it was (sysreport-search burner restore start) or Go back to factory settings "
                "(sysreport-search burner restore stock), or restart the PC.");
            if (ps == 1 || ps == -1) ADD(" %c%s.", pmsg[0] >= 'a' && pmsg[0] <= 'z' ? pmsg[0] - 'a' + 'A' : pmsg[0], pmsg + 1);
        } else {   /* committed (or a commit that may have reached the card), then something failed: the earlier values back,
                      inside the limits only, with a commit */
            int gone = !after_read || after.asleep;   /* asleep (or unreadable) now: nothing more is written, nothing is planned from it */
            int ps = 0, vals_ok;
            char pmsg[500] = "";
            if (!gone) bp_restore(&after, &before, &gt.limits, &plan, &back, skipped, sizeof skipped);
            if (back.n) { int c2, s2; run_plan(&W, NULL, &after, &gt.limits, &back, &R, &c2, &s2, NULL, NULL, rwhy, sizeof rwhy); }
            /* RTM fix F1 M1 / p1-F24: whatever was or was not put back, the power limit must read as before again (a commit of
               this change, or of the put-back, can move it on SMU 14) - never "put back" while it does not */
            if (!gone) ps = power_settle(&W, &gt.limits, &before, &fin, &R, pmsg, sizeof pmsg);
            if (ps == -2) { gone = 1; after_read = 0; }   /* unreadable after the put-back: nothing is said to be put back */
            if (gone) fin = after;
            else if (back.n) mismatch(&back, &fin, left, sizeof left);
            vals_ok = back.n && !rwhy[0] && !left[0];
            if (!committed)   /* RTM review M29 */
                l = (size_t)snprintf(msg, sizeof msg, "%s. The driver reported this error after %s was handed to it: amdgpu can send the "
                                     "table to the card before it reports an error, so this change may have reached the card - SRS cannot tell "
                                     "from the file, which shows the staged table either way. So it is handled as committed.", why,
                                     L.commit_i >= 0 && L.commit_i < plan.n && plan.w[L.commit_i].file == BPF_POWER ?
                                     "the power-limit write (on older kernels it sends the staged table to the card)" : "the commit");
            else l = (size_t)snprintf(msg, sizeof msg, "the card did not take the whole change: %s.%s", why,
                                      L.cap_moved ? "" : " Another program may be changing this card.");   /* (not when SRS's own commit moved the limit) */
            if (gone && ps == -2 && back.n)
                ADD(" SRS wrote the earlier values back, but the card cannot be read again afterwards, so they are NOT known to be put back. Use "
                    "Go back to how it was (sysreport-search burner restore start) or Go back to factory settings (burner restore stock).");
            else if (gone)
                ADD(" The card %s now, so SRS wrote nothing more to it: the earlier values were NOT put back. Once it is awake, use Go back to "
                    "how it was (sysreport-search burner restore start) or Go back to factory settings (burner restore stock).",
                    after_read ? "is asleep (powered down by the kernel)" : "cannot be read");
            else if (vals_ok && ps >= 0) ADD(" The earlier values were put back%s.", committed ? "" : " (staged, committed and read back)");
            else if (vals_ok) ADD(" The earlier voltage and clock values were put back%s, but the power limit was NOT put back: %s.",
                                  committed ? "" : " (staged, committed and read back)", pmsg);
            else if (!back.n && !committed && !skipped[0] && ps >= 0) ADD(" The file shows nothing to put back.");
            else if (back.n) ADD(" Putting the earlier values back did not fully work: %s%s%s.", rwhy, rwhy[0] && left[0] ? "; " : "", left);
            else if (ps == -1) ADD(" The power limit was NOT put back: %s.", pmsg);
            if (ps > 0 || (ps == -1 && back.n && !vals_ok)) ADD(" %c%s.", pmsg[0] >= 'a' && pmsg[0] <= 'z' ? pmsg[0] - 'a' + 'A' : pmsg[0], pmsg + 1);
            if (skipped[0]) ADD(" Not put back, because SRS never writes a value outside its limits: %s.", skipped);
        }
#undef ADD
        bd_buf_free(&tmp);
        bd_error(o, failed == 3 ? "foreign-value" : failed == 2 ? "write-failed" : "read-back", msg);
        snprintf(ctx->log, sizeof ctx->log, "user %u: %s on %s (PCI %s) FAILED: %s; writes: %s; set back: %s", ctx->uid,
                 bd_method_name(rq->method), before.card, before.pci, why, L.dn ? L.done : "none", R.dn ? R.done : "none");
        goto out;
    }
    if (want.reset && committed && !keep_fan) { fan_dirty_set(before.pci, FD_NONE); fan_own_note(&W.d, &before); }   /* "r" put the card's own fan settings back too */
    if (want.reset && plan.want_power_w == BC_NONE && after_read && after.cap_w != before.cap_w) {   /* (RTM review L91) */
        size_t nl = strlen(plan.note);
        char mv[160];
        snprintf(plan.note + nl, sizeof plan.note - nl, "%s%s (the driver set it; SRS wrote none)", nl ? "; " : "",
                 moved_txt("the reset", "moved", before.cap_w, after.cap_w, mv, sizeof mv));
    }
    values(o, "before", &before);
    values(o, "after", &after);
    bd_putf(o, ",\"changed\":%s,\"also_committed\":{", plan.n ? "true" : "false");
    for (i = 0; i < nc; i++) { bd_puts(o, i ? "," : ""); bd_jint(o, carry[i].key, carry[i].value); }
    bd_puts(o, "},\"note\":");
    {   /* the plan's remark, and what the commit sent along: amdgpu's "c" sends the whole table, not only SRS's values */
        char note[2000], ct[400];
        size_t l = (size_t)snprintf(note, sizeof note, "%s", plan.note);
        if (keep_fan && l < sizeof note)   /* (RTM fix p1-F7) */
            l += (size_t)snprintf(note + l, sizeof note - l, "%sNOT reset: the fan%s%s. %s controls this card's fan, and SRS changes a fan "
                                  "only when LACT and CoolerControl do not, so the driver's own reset (which resets the fan too, and is the only thing "
                                  "that knows the factory memory clock) was not used: the voltage%s offset%s set to 0 and committed%s. On Linux before 7.3.9 "
                                  "that commit can also put the memory clock back to factory while the driver's file still shows the old value. To "
                                  "reset the rest too: quit %s (and turn its service off), then use Go back to factory settings (sysreport-search "
                                  "burner restore stock) again", l ? "; " : "", before.mclk_max_mhz != BC_NONE ? ", the memory clock" : "",
                                  before.sclk_max_mhz != BC_NONE ? ", the core clock limits" : "", keep_fan == 1 ? "LACT" : "CoolerControl",
                                  before.sclk_off_mhz != BC_NONE ? " and core clock" : "", before.sclk_off_mhz != BC_NONE ? "s were" : " was",
                                  plan.want_power_w != BC_NONE ? ", and the factory power limit was written" : "", keep_fan == 1 ? "LACT" : "CoolerControl");
        if (L.cap_repair && l < sizeof note)   /* (4.2.1, drm/amd 5935) */
            l += (size_t)snprintf(note + l, sizeof note - l, L.cap_repair == 1 ?
                                  "%sthe commit put the power limit back to the firmware's own (older kernels do that), so SRS staged the values "
                                  "again, wrote the earlier power limit and committed once more - the order that keeps the card's values" :
                                  "%sthe commit put the power limit back to the firmware's own and SRS could only write the earlier limit again "
                                  "after it: on Linux before 7.3.9 that can put the card's voltage and clock values back to factory while the file still "
                                  "shows them - check the card's voltage under load, or use a newer kernel", l ? "; " : "");
        if (retried && l < sizeof note)   /* (RTM fix F1 M2) */
            l += (size_t)snprintf(note + l, sizeof note - l, "%sthe driver answered the first commit with an error (it may or may not have reached the "
                                  "card), so the start values, still staged, were committed once more and read back", l ? "; " : "");
        bp_carry_text(carry, nc, ct, sizeof ct);
        if (nc && l < sizeof note && keep_fan)   /* (R3 review B2: the line-by-line reset stages nothing again - as the fan answers) */
            snprintf(note + l, sizeof note - l, "%sthe driver's table also showed these values, all inside SRS's limits: %s (already on the "
                     "card, or staged by another program: the driver does not say which)", l ? "; " : "", ct);
        else if (nc && l < sizeof note)
            snprintf(note + l, sizeof note - l, "%sthe commit also sent the driver's other values as its table showed them, all inside SRS's "
                     "limits: %s (already on the card, or staged by another program: the driver does not say which)", l ? "; " : "", ct);
        bd_jstr(o, note);
    }
    bd_puts(o, "}}\n");
    if (plan.n)
        snprintf(ctx->log, sizeof ctx->log, "user %u: %s on %s (PCI %s)%s: %s; read back as written", ctx->uid, bd_method_name(rq->method),
                 before.card, before.pci, lact ? " while LACT runs (override_lact)" : "", L.done);
out:
    if (fan_back_log[0]) {   /* (3.0 phase 10 triple check: the return's "r" in fan_curve is a root write to the card: logged) */
        size_t l = strlen(ctx->log);
        if (l) snprintf(ctx->log + l, sizeof ctx->log - l, "; before it the card's own automatic fan was put back first (%s)", fan_back_log);
        else snprintf(ctx->log, sizeof ctx->log, "user %u: %s on %s (PCI %s): the card's own automatic fan was put back first (%s)", ctx->uid,
                      bd_method_name(rq->method), before.card, before.pci, fan_back_log);
    }
    if (gated) bs_write_seen(ctx, rq);   /* the end of a change that named the session: a heartbeat too (3.0 triple check) */
    bc_close_dirs(&W.d);
    bd_write_unlock();
}

/* ================================================================== the fan (SRS 3.0)
 * gpu_apply_fan_curve, gpu_apply_zero_rpm, gpu_reset_fan: the OverDrive fan files of an AMD card (burner_fan.h), with
 * every gate of the other changes (pre_write: agreement, limits, session, quiet wait, no other GPU service, the card by
 * address and ids) and, for the fan only and with NO override: never while LACT runs or is set to start (LACT owns the
 * fan then), never while CoolerControl runs or is set to start AND its settings control a graphics card's fan or cannot be
 * read (bc_coolercontrol_fan reads them; owner F6 - a CoolerControl that only reads the card's temperature does not
 * block the fan). A fan commit ("c" or "r" in a fan file) sends the
 * driver's WHOLE OverDrive table on Linux 7.3.9 and newer; before 7.3.9 it can instead put the voltage offset, core clock
 * offset and memory clock back to factory (they are not staged again before a fan commit - fan-release work; the
 * answer says so). Either way the table's other values must be inside SRS's limits (bp_carried; else
 * foreign-value) before the first write and right before every commit, and the fan files SRS does not write must not
 * change meanwhile. Only three files are ever opened for writing: fan_curve, fan_zero_rpm_enable and
 * fan_zero_rpm_stop_temperature (never hwmon pwm1 / pwm1_enable, fan_minimum_pwm, fan_target_temperature or the
 * acoustic thresholds). A curve is always written whole (every point), checked by bf_check_curve first (the safe
 * minimum, the floor line, 100 % at 85 C or lower) and confirmed by the number the user typed (fan_full_c). If a curve
 * did not reach the card as asked, the card's own automatic fan control is put back ("r" in fan_curve) whenever the
 * table may be committed - the safest fan state there is; else nothing more is committed and the answer says so. */

/* 4.2.1 (R2/R3 review N1): a fan commit (and the line-by-line factory reset) does not stage the card's other OverDrive lines
   again, so on the older kernels it can put them back to factory. The plain sentence for the answer of every such commit,
   starting lower case; "" on a card with none of those lines */
static const char *fan_od_kept_text(const bc_card *c)
{
    if (c->vo_mv == BC_NONE && c->sclk_off_mhz == BC_NONE && c->mclk_max_mhz == BC_NONE) return "";
    return "on Linux 7.3.9 and newer this commit keeps the card's voltage offset, clock offset and memory clock, but on older "
           "kernels it can put them back to factory while the driver's file still shows them: there, set them again after "
           "this fan change";
}

/* the card's fan folder, held open (O_PATH, no link followed): -1 = none */
static int fan_dir(const wr_card *w)
{
    int od, fc;
    if (w->d.dev < 0 || (od = openat(w->d.dev, "gpu_od", O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) < 0) return -1;
    fc = openat(od, "fan_ctrl", O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    close(od);
    return fc;
}

static int fan_name_ok(const char *name)
{
    return !strcmp(name, "fan_curve") || !strcmp(name, "fan_zero_rpm_enable") || !strcmp(name, "fan_zero_rpm_stop_temperature");
}

/* one write of the kernel's own command text to fan file NAME (one of the three); as write_one */
static int fan_write(const wr_card *w, int fc, const char *name, const char *text, wr_log *L)
{
    int fd, err = 0;
    size_t l = strlen(text);
    ssize_t r;
    char shown[80];
    L->last_reached = 0;
    if (!fan_name_ok(name)) err = EPERM;   /* never any other file */
    else if (fc < 0) err = ENOENT;
    else if (bc_dirs_asleep(&w->d)) err = EHOSTDOWN;
    else if (rw_quiet_left_ms(w->card.pci) > 0) err = ECANCELED;
    else if ((fd = openat(fc, name, O_WRONLY | O_CLOEXEC | O_NOCTTY | O_NOFOLLOW)) < 0) err = errno;
    else {
        L->reached = L->last_reached = 1;
        r = write(fd, text, l);
        if (r < 0) err = errno;
        else if ((size_t)r != l) err = EIO;
        if (close(fd) && !err) err = errno;
        if (err && (!strcmp(text, "c") || !strcmp(text, "r"))) L->commit_unknown = 1;   /* (M29) */
    }
    if (err && !L->reached && !L->unreached_err) L->unreached_err = err;
    snprintf(shown, sizeof shown, "gpu_od/fan_ctrl/%s", name);
    bd_puts(L->o, L->first ? "" : ",");
    L->first = 0;
    bd_puts(L->o, "{\"file\":");
    bd_jstr(L->o, shown);
    bd_puts(L->o, ",\"text\":");
    bd_jstr(L->o, text);
    bd_puts(L->o, ",\"result\":");
    bd_jstr(L->o, err == EHOSTDOWN ? "not written: the card is asleep or going to sleep (or its power state cannot be read)" :
                  err == ECANCELED ? "not written: the kernel reported a GPU reset of this card during the change" : err ? strerror(err) : "ok");
    bd_puts(L->o, "}");
    if (L->dn < sizeof L->done)
        L->dn += (size_t)snprintf(L->done + L->dn, sizeof L->done - L->dn, "%s%s: %s%s", L->dn ? ", " : "", name, text, err ? " (refused)" : "");
    return err;
}

typedef struct {
    bf_curve curve;                 /* curve.n 0 = no curve file */
    bf_value zero, stop;
    int curve_state, zero_state, stop_state;   /* bc_fan states: 1 read, 0 none, -1 unreadable */
} fan_now;

static void fan_read(const wr_card *w, fan_now *f, bc_fan *raw)
{
    int k;
    memset(f, 0, sizeof *f);
    bc_read_fan(&w->d, raw);
    f->curve.t_lo = f->curve.t_hi = f->curve.s_lo = f->curve.s_hi = BF_NONE;
    f->zero.v = f->stop.v = BF_NONE;
    for (k = 0; k < BC_FAN_FILES; k++) {
        if (!strcmp(bc_fan_names[k], "fan_curve")) {
            f->curve_state = raw->state[k];
            if (raw->state[k] == 1 && bf_parse_curve(raw->text[k], &f->curve)) f->curve_state = -1;
        } else if (!strcmp(bc_fan_names[k], "fan_zero_rpm_enable")) {
            f->zero_state = raw->state[k];
            if (raw->state[k] == 1 && bf_parse_value(raw->text[k], "FAN_ZERO_RPM_ENABLE", "ZERO_RPM_ENABLE", &f->zero)) f->zero_state = -1;
        } else if (!strcmp(bc_fan_names[k], "fan_zero_rpm_stop_temperature")) {
            f->stop_state = raw->state[k];
            if (raw->state[k] == 1 && bf_parse_value(raw->text[k], "FAN_ZERO_RPM_STOP_TEMPERATURE", "ZERO_RPM_STOP_TEMPERATURE", &f->stop)) f->stop_state = -1;
        }
    }
}

/* LACT or CoolerControl own the fan now (running or set to start; LACT: its socket or a lact* process, CoolerControl: a
   coolercontrol* process in any case whose settings set a graphics card's fan, or cannot be read - owner F6; a /proc that
   cannot be read counts as running). 0 = neither; else *code / msg */
static int fan_owner(const char *root, const char **code, char *msg, size_t n)
{
    int lact = bc_lact_fan_running(root), lact_on = bc_lact_enabled(root), cc;
    if (lact || lact_on) {
        *code = "lact-fan";
        snprintf(msg, n, "LACT %s: LACT controls this card's fan, so SRS's GPU service never changes the fan - also not with \"test anyway\". "
                 "Change the fan in LACT, or stop LACT's service and turn it off at start-up first (sudo systemctl disable --now lactd.service; "
                 "that also ends LACT's own settings for the card)", lact < 0 ? "may be running (the list of running programs, /proc, cannot be read)" :
                 lact ? "is running" : "is set to start with the PC");
        return 1;
    }
    /* 3.0 RTM (owner F6): CoolerControl owns a graphics card's fan only when its own settings set one (bc_coolercontrol_fan);
       settings it cannot read, or a process list it cannot read, keep the block. The same rule for every caller: a fan
       change, the re-check right before its commit, and "back to factory settings" (p1-F7) */
    if ((cc = bc_coolercontrol_fan(root, msg, n, NULL, 0)) == BC_CC_OWNS || cc == BC_CC_UNKNOWN) {
        *code = "other-service";
        return 1;
    }
    if (n) msg[0] = 0;
    return 0;
}

/* hwmon pwm1_enable, when the card has it (SMU 13 / RDNA 3 has; RDNA 4 has not): 2 = automatic. 1 (manual, a fixed speed
   another program set: fancontrol, fan2go, ...) or 0 (no control: full speed) means the firmware does not follow a curve.
   0 = no such file or automatic; else why (read only, through the held hwmon folder) */
static int fan_pwm_manual(const wr_card *w, char *why, size_t n)
{
    char b[16];
    int fd;
    ssize_t r;
    if (w->d.hw < 0) return 0;
    if ((fd = openat(w->d.hw, "pwm1_enable", O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NOFOLLOW | O_NONBLOCK)) < 0) {
        if (errno == ENOENT) return 0;
        snprintf(why, n, "the card's hwmon pwm1_enable cannot be read (%s), so SRS cannot tell whether a fan program holds the fan at a fixed speed", strerror(errno));
        return -1;
    }
    r = read(fd, b, sizeof b - 1);
    close(fd);
    if (r <= 0) { snprintf(why, n, "the card's hwmon pwm1_enable cannot be read, so SRS cannot tell whether a fan program holds the fan at a fixed speed"); return -1; }
    b[r] = 0;
    b[strcspn(b, "\n")] = 0;
    if (!strcmp(b, "2")) return 0;
    snprintf(why, n, "the card's fan is %s (hwmon pwm1_enable = %s): its firmware does not follow a fan curve then. Put the fan back to automatic in "
             "the program that set it (pwm1_enable 2), or use Fans back to automatic, first", !strcmp(b, "1") ? "on a fixed speed set by a fan "
             "program (manual: fancontrol, fan2go or the like)" : !strcmp(b, "0") ? "at full speed with no control" : "in a mode SRS does not know", b);
    return -1;
}

/* the fan files SRS does not write in this request must read as at the start (another program may have staged one) */
static int fan_others_changed(const bc_fan *was, const bc_fan *now, int method, int sets_stop, char *why, size_t n)
{
    bc_fan a = *was, b = *now;
    int k;
    for (k = 0; k < BC_FAN_FILES; k++) {
        int mine = method == BDM_RESET_FAN ? fan_name_ok(bc_fan_names[k]) :
                   method == BDM_APPLY_FAN_CURVE ? !strcmp(bc_fan_names[k], "fan_curve") :
                   !strcmp(bc_fan_names[k], "fan_zero_rpm_enable") || (sets_stop && !strcmp(bc_fan_names[k], "fan_zero_rpm_stop_temperature"));
        if (mine) { a.state[k] = b.state[k] = 0; a.text[k][0] = b.text[k][0] = 0; }
    }
    return bp_fan_changed(&a, &b, why, n);
}

/* fan_commit_ok's flags */
enum { FCO_OTHERS = 1,      /* RTM review L40 / L94: Tux Burner's service and CoreCtrl's helper once more too, as run_plan does
                               before every commit of a change the user asked for - not for a set-back, the automatic return
                               or Fans back to automatic, which only move the fan back */
       FCO_OWN_MARK = 2 };  /* the card's fan-staged mark is this request's own (set before its first write): it does not refuse */
/* may the driver's table be committed now? (every OverDrive value inside SRS's limits, the other fan files unchanged
   since the start). 0 = yes; else why (nc / carry: the values the commit sends along) */
static int fan_commit_ok(const wr_card *w, const bp_limits *L, const bc_fan *fan0, int method, int sets_stop, int flags, int *nc, bp_carry *carry,
                         char *why, size_t n, const char **code)
{
    bc_card t;
    bp_plan none;
    bc_fan *now;
    char bad[600];
    int rc = 0;
    struct stat st;
    const char *oc = NULL;
    if (code) *code = NULL;
    /* 3.0 phase 10 triple check: LACT or CoolerControl may have started since the first check: again right before every commit */
    if (fan_owner(w->ctx && w->ctx->root ? w->ctx->root : "", &oc, bad, sizeof bad)) {
        snprintf(why, n, "right before the commit: %s", bad);
        if (code) *code = oc;
        return -4;
    }
    if (flags & FCO_OTHERS) {
        const char *root = w->ctx && w->ctx->root ? w->ctx->root : "";
        char sp[400];
        struct stat sb;
        int cc;
        snprintf(sp, sizeof sp, "%s/run/tux-burnerd.sock", root);
        if (!stat(sp, &sb)) { snprintf(why, n, "right before the commit: Tux Burner's service (tux-burnerd) started during the change"); if (code) *code = "other-service"; return -4; }
        if ((cc = bc_corectrl_running(root))) {
            snprintf(why, n, "right before the commit: %s", cc < 0 ? "the list of running programs (/proc) cannot be read now, so SRS cannot tell whether "
                     "CoreCtrl's helper runs" : "CoreCtrl's helper started during the change");
            if (code) *code = "other-service";
            return -4;
        }
    }
    now = malloc(sizeof *now);
    memset(&none, 0, sizeof none);
    none.want_vo = none.want_sclk = none.want_mclk = none.want_power_w = BC_NONE;
    if (!now) { snprintf(why, n, "out of memory"); return -1; }
    if (reread(w, &t) || t.asleep) { snprintf(why, n, "the card's table cannot be read (is it going to sleep?)"); rc = -1; }
    else if (t.od != BC_OD_OFFSETS && !fstatat(w->d.dev, "pp_od_clk_voltage", &st, AT_SYMLINK_NOFOLLOW)) {
        /* RTM review L90: the table is there but was not read as a table SRS knows: nothing can be judged, so nothing is committed */
        snprintf(why, n, "the card's OverDrive table (pp_od_clk_voltage) cannot be read as SRS knows it, so SRS cannot check what a fan commit "
                 "would send with it");
        rc = -1;
    } else if (bp_carried(&t, L, &none, 0, nc, carry, bad, sizeof bad)) {
        snprintf(why, n, "the driver's table holds something SRS will not commit: %s. A fan change is committed with the driver's whole "
                 "OverDrive table, so SRS does not change the fan while such a value is in it. Go back to factory settings first, or "
                 "bring that value inside SRS's limits", bad);
        rc = -3;
    } else {
        bc_read_fan(&w->d, now);
        if (fan_others_changed(fan0, now, method, sets_stop, bad, sizeof bad)) {
            snprintf(why, n, "another program staged fan values meanwhile (the commit would send them to the card): %s", bad);
            rc = -3;
        }
    }
    free(now);
    if (!rc && fan_dirty_has(w->card.pci) && !(flags & FCO_OWN_MARK) && method != BDM_RESET_FAN && method != BDM_APPLY_FAN_CURVE) {
        snprintf(why, n, "%s; SRS commits nothing else on it until the fan is put back (Fans back to automatic, or Go back to factory settings)",
                 fan_dirty_kind_of(w->card.pci) == FD_FOUND ? "the fan curve this card's driver shows is outside SRS's fan rules" :
                 "a fan change of SRS (a fan curve or zero RPM) did not finish on this card and left fan values staged");
        if (code) *code = "fan-staged";
        rc = -3;
    }
    return rc;
}

/* the session's automatic return on a card marked fan-staged: "r" in fan_curve, only when the fan may be written (no
   LACT, no CoolerControl, awake) and the driver's table may be committed. done gets the write for the log. 1 = done
   (the card's own fan is back); 0 = not written (or refused before the driver); -1 = "r" was handed to the driver and it
   answered an error (RTM fix F1 L3, as M29: it may have reached the card - a commit of the whole table) */
static int fan_auto_back(const wr_card *w, const bp_limits *L, char *done, size_t dn)
{
    bc_fan *f0 = malloc(sizeof *f0);
    bd_buf tmp = { 0 };
    wr_log R;
    bp_carry c[BP_MAX_CARRY];
    char why[600];
    int nc = 0, fc, ok = 0;
    const char *root = w->ctx && w->ctx->root ? w->ctx->root : "", *code;
    if (dn) done[0] = 0;
    if (!f0) return 0;
    memset(&R, 0, sizeof R);
    R.o = &tmp;
    R.first = 1;
    if (!fan_owner(root, &code, why, sizeof why) && !bc_dirs_asleep(&w->d) && (fc = fan_dir(w)) >= 0) {
        bc_read_fan(&w->d, f0);
        if (!fan_commit_ok(w, L, f0, BDM_APPLY_FAN_CURVE, 0, 0, &nc, c, why, sizeof why, &code)) {
            if (!fan_write(w, fc, "fan_curve", "r", &R)) ok = 1;
            else if (R.commit_unknown) ok = -1;
        }
        close(fc);
    }
    if (R.dn) snprintf(done, dn, "%s", R.done);
    bd_buf_free(&tmp);
    free(f0);
    return ok;
}

/* does the fan curve read as the card's own curve (noted after an earlier successful "r" of SRS)? (RTM fix F1 L3) */
static int fan_curve_is_own(const wr_card *w, const bc_card *card)
{
    const char *own = fan_own_of(card);
    bc_fan *f;
    bf_curve c;
    char t[BF_POINTS_TEXT];
    int j, yes = 0;
    if (!own || !(f = malloc(sizeof *f))) return 0;
    bc_read_fan(&w->d, f);
    for (j = 0; j < BC_FAN_FILES && strcmp(bc_fan_names[j], "fan_curve"); j++) ;
    if (j < BC_FAN_FILES && f->state[j] == 1 && !bf_parse_curve(f->text[j], &c) && !strcmp(own, bf_points_text(c.p, c.n, t, sizeof t))) yes = 1;
    free(f);
    return yes;
}

/* the fan state as JSON ("fan_before" / "fan_after") */
static void fan_json(bd_buf *o, const char *key, const fan_now *f)
{
    char t[BF_POINTS_TEXT];
    bd_putf(o, ",\"%s\":{\"fan_curve\":", key);
    if (f->curve_state == 1) bd_jstr(o, bf_points_text(f->curve.p, f->curve.n, t, sizeof t)); else bd_puts(o, "null");
    bd_puts(o, ",\"zero_rpm\":");
    bd_puts(o, f->zero_state == 1 ? (f->zero.v ? "true" : "false") : "null");
    bd_puts(o, ",");
    bd_jint(o, "zero_rpm_stop_c", f->stop_state == 1 ? f->stop.v : BC_NONE);
    bd_puts(o, "}");
}

/* the words for a fan commit ("c") the driver refused (RTM review M29: handed to the driver, it may have reached the card) */
static void fan_commit_err(char *why, size_t n, int err, int reached)
{
    snprintf(why, n, "the driver %s the commit (%s)%s", reached ? "reported an error for" : "refused", strerror(err),
             reached ? "; it was handed to the driver, and amdgpu sends the table to the card before it can report such an error, so the "
                       "change may have reached the card - SRS cannot tell from the files" : "");
}

void bd_write_fan(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_gates gt;
    bc_card before, after;
    wr_card W;
    wr_log L;
    bp_carry carry[BP_MAX_CARRY];
    fan_now f0, f1;
    bc_fan *raw0 = NULL, *raw1 = NULL;
    char msg[2400], why[900], cmd[64], shown[BF_POINTS_TEXT * 2];   /* (msg: R4, room for a triple fault; gtune_result.error matches) */
    _Static_assert(sizeof msg == GTUNE_ERR_MAX, "burnerd_write.c msg[] and gpu_tune.h GTUNE_ERR_MAX (gtune_result.error) must be the same size");
    int gated = 0, rc, i, fc = -1, committed = 0, failed = 0, nc = 0, noted = 0, staged_pts = 0, k, was_dirty = FD_NONE, marked = 0;
    int curve_raw = 0, zero_raw = 0, stop_raw = 0;   /* the three files as read (bc_fan states), parsed or not */
    char pw_moved[600] = "";        /* what became of the power limit a commit of this request moved ("" = it did not) */
    char unread[120] = "";          /* Fans back to automatic: the fan files that are there but cannot be read (RTM fix p1-F22) */
    int curve_back = 0;             /* ... and its "r" in fan_curve went through */
    const char *fcode = NULL;
    int sets_stop = rq->method == BDM_APPLY_ZERO_RPM && rq->zero_stop_c != BF_NONE;
    int user_fl = rq->method == BDM_RESET_FAN ? 0 : FCO_OTHERS;   /* (Fans back to automatic only moves the fan back, as "back to factory") */
    const char *what = rq->method == BDM_APPLY_FAN_CURVE ? "the fan curve" : rq->method == BDM_APPLY_ZERO_RPM ? "zero RPM" : "the card's own fan settings";
    o->n = 0;
    o->full = 0;
    memset(&L, 0, sizeof L);
    memset(&W, 0, sizeof W);
    W.d.dev = W.d.hw = -1;
    W.ctx = ctx;
    L.o = o;
    L.first = 1;
    why[0] = 0;
    if (bd_write_lock(BD_LOCK_WAIT_MS)) { bd_error(o, "busy", "another change to a graphics card is still in progress; try again in a moment"); return; }
    if (pre_write(ctx, rq, o, &gt, &W, &before, &gated)) goto out;
    /* the fan's own gates: LACT owns the fan while it runs or is set to start; CoolerControl may drive it. No override.
       (Checked again right before every commit: fan_commit_ok) */
    {
        const char *oc = NULL;
        if (fan_owner(ctx->root, &oc, msg, sizeof msg - 30)) {
            size_t l = strlen(msg);
            snprintf(msg + l, sizeof msg - l, ". Nothing was changed");
            bd_error(o, oc, msg);
            goto out;
        }
    }
    if (bc_dirs_asleep(&W.d)) {
        bd_error(o, "asleep", "the card is powered down by the kernel (or its power state cannot be read); SRS never wakes it for a change. Nothing was changed");
        goto out;
    }
    /* RTM review M6 / L47: a card that was asleep when the service started is checked at its first change - a fan change
       too (as bd_write does): a zero-RPM commit sends the whole table, so a staged curve outside SRS's rules must be seen */
    if (!strcmp(before.vendor, "amd") && !fan_checked_has(before.pci)) fan_start_check(&W.d, &before);
    if (!(raw0 = malloc(2 * sizeof *raw0))) { bd_error(o, "write-failed", "out of memory; nothing was changed"); goto out; }
    raw1 = raw0 + 1;
    fan_read(&W, &f0, raw0);
    for (k = 0; k < BC_FAN_FILES; k++) {
        if (!strcmp(bc_fan_names[k], "fan_curve")) curve_raw = raw0->state[k];
        else if (!strcmp(bc_fan_names[k], "fan_zero_rpm_enable")) zero_raw = raw0->state[k];
        else if (!strcmp(bc_fan_names[k], "fan_zero_rpm_stop_temperature")) stop_raw = raw0->state[k];
    }
    was_dirty = fan_dirty_kind_of(before.pci);
    /* (3.0 phase 10 triple check: "back to automatic" needs no curve SRS can read - "r" takes no numbers - only the file) */
    if ((fc = fan_dir(&W)) < 0 || (rq->method == BDM_RESET_FAN ? curve_raw != 1 : f0.curve_state != 1)) {
        bd_error(o, "unsupported", f0.curve_state == -1 ? "the card's fan curve file cannot be read as amdgpu prints it, so SRS does not change the fan. Nothing was changed" :
                 "this card's driver offers no OverDrive fan curve (gpu_od/fan_ctrl/fan_curve: amdgpu on RDNA 3 and RDNA 4 cards). Nothing was changed");
        goto out;
    }
    /* what is asked, against SRS's fan rules and the driver's ranges (as the file shows them now) */
    if (rq->method == BDM_APPLY_FAN_CURVE) {
        int full = bf_full_c(rq->fan, rq->fan_n);
        if (bf_check_curve(&f0.curve, rq->fan, rq->fan_n, why, sizeof why)) {
            snprintf(msg, sizeof msg, "SRS does not set this fan curve: %s. Nothing was changed", why);
            bd_error(o, "fan-unsafe", msg);
            goto out;
        }
        if (bf_check_curve_zero(f0.zero_state, &f0.zero, f0.stop_state, &f0.stop, why, sizeof why)) {
            snprintf(msg, sizeof msg, "SRS does not set this fan curve now: %s. Nothing was changed", why);
            bd_error(o, "fan-unsafe", msg);
            goto out;
        }
        if (fan_pwm_manual(&W, why, sizeof why)) {
            snprintf(msg, sizeof msg, "SRS does not set a fan curve now: %s. Nothing was changed", why);
            bd_error(o, "other-service", msg);
            goto out;
        }
        if (rq->fan_full_c != full) {
            snprintf(msg, sizeof msg, "the fan curve was not confirmed: the request must carry fan_full_c = %d (the temperature where this curve "
                     "reaches full speed, as the user typed it); it carries %d. Nothing was changed", full, rq->fan_full_c);
            bd_error(o, "not-confirmed", msg);
            goto out;
        }
    } else if (rq->method == BDM_APPLY_ZERO_RPM) {
        if (f0.zero_state != 1) {
            bd_error(o, "unsupported", "this card's driver offers no zero-RPM setting (gpu_od/fan_ctrl/fan_zero_rpm_enable). Nothing was changed");
            goto out;
        }
        if ((rc = bf_check_zero(&f0.zero, f0.stop_state == 1 ? &f0.stop : NULL, rq->zero_rpm, rq->zero_stop_c, why, sizeof why))) {
            snprintf(msg, sizeof msg, "SRS does not set this: %s. Nothing was changed", why);
            bd_error(o, rc == BF_UNSAFE ? "fan-unsafe" : "out-of-range", msg);
            goto out;
        }
    }
    if ((rc = fan_commit_ok(&W, &gt.limits, raw0, rq->method, sets_stop, user_fl, &nc, carry, why, sizeof why, &fcode))) {
        snprintf(msg, sizeof msg, "%s. Nothing was changed", why);
        bd_error(o, fcode ? fcode : rc == -3 ? "foreign-value" : "write-failed", msg);
        goto out;
    }
    /* as every change: the start-up profile's guard needs its note of this boot - except Fans back to automatic (RTM review
       L49), which only puts the card's own fan settings back, as "back to factory settings" is let through in bd_write */
    if (bb_note_tuned() && rq->method != BDM_RESET_FAN) {
        bd_error(o, "state-unwritable", "the GPU service cannot note in its state folder that it changes a card in this start of the PC (a full or "
                                         "read-only disk?). A start-up profile is on, so the service writes nothing; Fans back to automatic still "
                                         "works, or turn the start-up profile off first (sysreport-search burner startup off)");
        goto out;
    }
    ctx->writes_started = 1;
    bd_puts(o, "{\"ok\":true,\"result\":{\"pci\":");
    bd_jstr(o, before.pci);
    bd_puts(o, ",\"card\":");
    bd_jstr(o, before.card);
    bd_putf(o, ",\"method\":\"%s\",\"writes\":[", bd_method_name(rq->method));
    noted = bs_note_start(&before) == 1;
    /* the writes */
    if (rq->method == BDM_APPLY_FAN_CURVE) {
        /* 3.0 phase 10 triple check: the card is marked fan-staged BEFORE the first point (on disk too), so a service that
           stops in the middle still knows after a restart; taken off below when nothing is left staged */
        if (fan_dirty_set(before.pci, FD_SRS)) {
            if (was_dirty == FD_NONE) fan_dirty_set(before.pci, FD_NONE);
            else fan_dirty_set(before.pci, was_dirty);
            bd_puts(o, "]");
            o->n = 0;
            o->full = 0;
            bd_error(o, "state-unwritable", "the GPU service cannot note in its state folder that it begins a fan curve on this card (a full or "
                                            "read-only disk?): if the service stopped in the middle, it would not know the curve was left half "
                                            "written. Nothing was changed");
            if (noted) bs_forget_start(&before);
            goto out;
        }
        marked = 1;
        for (i = 0; i < rq->fan_n && !failed; i++) {
            snprintf(cmd, sizeof cmd, "%d %d %d", i, rq->fan[i].t_c, rq->fan[i].pct);
            if ((rc = fan_write(&W, fc, "fan_curve", cmd, &L))) { failed = 2; snprintf(why, sizeof why, "the driver refused \"%s\" (%s)", cmd, strerror(rc)); }
            if (L.reached) staged_pts = 1;   /* (a refused point may still have been assigned, as the driver does for the memory clock) */
        }
        if (!failed) {   /* right before the commit: the curve shows as staged, the table may be committed */
            bf_curve st;
            bc_read_fan(&W.d, raw1);
            for (i = 0; i < BC_FAN_FILES && strcmp(bc_fan_names[i], "fan_curve"); i++) ;
            if (i >= BC_FAN_FILES || raw1->state[i] != 1 || bf_parse_curve(raw1->text[i], &st) || !bf_curve_is(&st, rq->fan, rq->fan_n)) {
                failed = 3; snprintf(why, sizeof why, "right before the commit the fan curve file does not show the curve SRS staged (another program changed it?)");
            } else if ((rc = fan_commit_ok(&W, &gt.limits, raw0, rq->method, sets_stop, user_fl, &nc, carry, why, sizeof why, &fcode))) failed = rc == -3 || rc == -4 ? 3 : 2;
        }
        if (!failed && !same_card(&W, rq)) { failed = 2; snprintf(why, sizeof why, "the card at PCI %s no longer reads as the card the request names; nothing was committed", rq->pci); }
        if (!failed) {
            if ((rc = fan_write(&W, fc, "fan_curve", "c", &L))) { failed = 2; fan_commit_err(why, sizeof why, rc, L.last_reached); }
            else committed = 1;
        }
    } else if (rq->method == BDM_APPLY_ZERO_RPM) {
        /* RTM review M9: the card is marked fan-staged BEFORE the first write (on disk too), as for a curve, so a service that
           stops in the middle - or a stage-back that fails - still knows that zero-RPM values wait in the driver; and the stop
           temperature is staged BEFORE "on", so an interrupted change never leaves "on" staged beside an earlier stop
           temperature above SRS's 50 C */
        if (fan_dirty_set(before.pci, FD_SRS)) {
            fan_dirty_set(before.pci, was_dirty);
            bd_puts(o, "]");
            o->n = 0;
            o->full = 0;
            bd_error(o, "state-unwritable", "the GPU service cannot note in its state folder that it begins a fan change on this card (a full or "
                                            "read-only disk?): if the service stopped in the middle, it would not know the change was left half "
                                            "written. Nothing was changed");
            if (noted) bs_forget_start(&before);
            goto out;
        }
        marked = 1;
        if (rq->zero_stop_c != BF_NONE) {
            snprintf(cmd, sizeof cmd, "%d", rq->zero_stop_c);
            if ((rc = fan_write(&W, fc, "fan_zero_rpm_stop_temperature", cmd, &L))) { failed = 2; snprintf(why, sizeof why, "the driver refused the stop temperature %s (%s)", cmd, strerror(rc)); }
        }
        if (!failed) {
            snprintf(cmd, sizeof cmd, "%d", rq->zero_rpm);
            if ((rc = fan_write(&W, fc, "fan_zero_rpm_enable", cmd, &L))) { failed = 2; snprintf(why, sizeof why, "the driver refused zero RPM %s (%s)", cmd, strerror(rc)); }
        }
        if (!failed) {   /* RTM review L93: right before the commit SRS's own zero-RPM values must show as staged */
            fan_read(&W, &f1, raw1);
            if (f1.zero_state != 1 || f1.zero.v != rq->zero_rpm || (sets_stop && (f1.stop_state != 1 || f1.stop.v != rq->zero_stop_c))) {
                failed = 3;
                snprintf(why, sizeof why, "right before the commit the zero-RPM files do not show what SRS staged (another program changed them?); "
                         "nothing was committed");
            }
        }
        if (!failed && (rc = fan_commit_ok(&W, &gt.limits, raw0, rq->method, sets_stop, user_fl | FCO_OWN_MARK, &nc, carry, why, sizeof why, &fcode))) failed = rc == -3 || rc == -4 ? 3 : 2;
        if (!failed && !same_card(&W, rq)) { failed = 2; snprintf(why, sizeof why, "the card at PCI %s no longer reads as the card the request names; nothing was committed", rq->pci); }
        if (!failed) {
            if ((rc = fan_write(&W, fc, "fan_zero_rpm_enable", "c", &L))) { failed = 2; fan_commit_err(why, sizeof why, rc, L.last_reached); }
            else committed = 1;
        }
    } else {   /* back to the card's own fan settings: "r" in each file restores its part of the boot table and commits */
        /* (RTM review M9: the stop temperature before zero RPM itself, so a reset that stops part way never leaves the factory
           "on" committed beside another program's stop temperature) */
        static const char *const files[] = { "fan_curve", "fan_zero_rpm_stop_temperature", "fan_zero_rpm_enable" };
        int states[3] = { curve_raw, stop_raw, zero_raw };   /* (the file is there and read: "r" needs no numbers) */
        size_t ul = 0;
        for (i = 0; i < 3 && !failed; i++) {
            if (states[i] == -1 && ul < sizeof unread)   /* (RTM fix p1-F22: there, but it cannot be read - said, never "all back") */
                ul += (size_t)snprintf(unread + ul, sizeof unread - ul, "%s%s", ul ? " and " : "", files[i]);
            if (states[i] != 1) continue;
            if (i && (rc = fan_commit_ok(&W, &gt.limits, raw0, rq->method, sets_stop, user_fl, &nc, carry, why, sizeof why, &fcode))) { failed = rc == -3 || rc == -4 ? 3 : 2; break; }
            if (!same_card(&W, rq)) { failed = 2; snprintf(why, sizeof why, "the card at PCI %s no longer reads as the card the request names; nothing more was committed", rq->pci); break; }
            if ((rc = fan_write(&W, fc, files[i], "r", &L))) {
                failed = 2;
                snprintf(why, sizeof why, "the driver refused \"r\" in %s (%s)%s", files[i], strerror(rc), L.last_reached ? "; it was handed to the driver, so "
                         "it may have reached the card anyway (amdgpu sends the table before it can report such an error)" : "");
            }
            else { committed = 1; if (!i) curve_back = 1; }
        }
        if (!failed && unread[0]) {
            failed = 1;
            snprintf(why, sizeof why, "%s cannot be read, so SRS did not reset it and cannot tell what it holds (the other fan files were reset: "
                     "\"r\" in each); check it, or use Go back to factory settings (sysreport-search burner restore stock)", unread);
        }
    }
    ctx->writes_reached = L.reached;
    ctx->unreached_err = L.unreached_err;
    if (noted && !committed && !L.commit_unknown) bs_forget_start(&before);
    /* the power limit after a commit (SMU 14 can put it back): written back through the planner's checks - also after a
       commit the driver answered with an error (RTM fix F1 M1: M29, it may have reached the card), and a failed write-back is
       said even when the request had failed already (RTM fix F1 L6) */
    if ((committed || L.commit_unknown) && before.cap_w != BC_NONE && !reread(&W, &after) && after.cap_w != before.cap_w) {
        bc_card now = after;
        char m[400];
        int pb = power_back(&W, &gt.limits, &before, &now, &L, m, sizeof m);
        char mv[160];
        moved_txt("the commit", "changed", before.cap_w, after.cap_w, mv, sizeof mv);
        if (pb) {
            snprintf(pw_moved, sizeof pw_moved, "%s and it could not be put back (%s)", mv, m[0] ? m : "it does not read as before");
            if (!failed) { failed = 1; snprintf(why, sizeof why, "%s", pw_moved); }
        } else snprintf(pw_moved, sizeof pw_moved, "%s; SRS wrote the earlier %d W back", mv, before.cap_w);
    }
    /* the read-back */
    fan_read(&W, &f1, raw1);
    if (!failed) {
        if (rq->method == BDM_APPLY_FAN_CURVE && (f1.curve_state != 1 || !bf_curve_is(&f1.curve, rq->fan, rq->fan_n))) {
            failed = 1; snprintf(why, sizeof why, "after the commit the fan curve does not read as written");
        } else if (rq->method == BDM_APPLY_ZERO_RPM && (f1.zero_state != 1 || f1.zero.v != rq->zero_rpm ||
                   (rq->zero_stop_c != BF_NONE && (f1.stop_state != 1 || f1.stop.v != rq->zero_stop_c)))) {
            failed = 1; snprintf(why, sizeof why, "after the commit the zero-RPM setting does not read as written");
        }
    }
    bd_puts(o, "]");
    if (failed) {
        bd_buf tmp = { 0 };
        wr_log R;
        size_t l;
        char rwhy[600] = "";
        int back = 0, fan_c = committed || L.commit_unknown;   /* (a fan commit reached the driver in this request: R3 N1 item 4) */
        memset(&R, 0, sizeof R);
        R.o = &tmp;
        R.first = 1;
#define ADD(...) do { if (l < sizeof msg) l += (size_t)snprintf(msg + l, sizeof msg - l, __VA_ARGS__); } while (0)
        l = (size_t)snprintf(msg, sizeof msg, "%s was not set as asked: %s.", what, why);
        if (pw_moved[0] && !strstr(why, pw_moved)) ADD(" %c%s.", pw_moved[0] == 'a' ? 'A' : 'T', pw_moved + 1);   /* (RTM fix F1 L6) */
        if (rq->method == BDM_APPLY_FAN_CURVE || (rq->method == BDM_RESET_FAN && curve_raw == 1 && !(curve_back && unread[0]))) {
            /* the safest fan state: the card's own automatic fan control ("r" commits the table - only when it may) */
            int nc2 = 0;
            bp_carry c2[BP_MAX_CARRY];
            /* (only fan_curve is SRS's here: a value another program staged in another fan file is never committed by this "r";
               3.0 phase 10 triple check: after a reset that went part of the way, its own files are SRS's - BDM_RESET_FAN - so
               the zero-RPM files it already put back do not stop this "r") */
            if (!fan_commit_ok(&W, &gt.limits, raw0, rq->method == BDM_RESET_FAN ? BDM_RESET_FAN : BDM_APPLY_FAN_CURVE, 0, 0, &nc2, c2, rwhy, sizeof rwhy, NULL) &&
                !fan_write(&W, fc, "fan_curve", "r", &R)) back = 1;
            if (back) {
                fan_c = 1;
                fan_dirty_set(before.pci, FD_NONE);
                fan_own_note(&W.d, &before);
                ADD(" SRS put the card's own automatic fan control back (\"r\" in the fan curve file, committed with the driver's table,"
                    " all of it inside SRS's limits).");
                /* (3.0 phase 10 triple check: "r" commits the whole table, and SMU 14 can put the power limit back then) */
                if (before.cap_w != BC_NONE && !reread(&W, &after) && after.cap_w != before.cap_w) {
                    bc_card now = after;
                    char m[400];
                    int pb = power_back(&W, &gt.limits, &before, &now, &R, m, sizeof m);
                    char mv[160];
                    moved_txt("that commit", "moved", before.cap_w, after.cap_w, mv, sizeof mv);
                    if (!pb) ADD(" %c%s; SRS wrote the earlier %d W back.", mv[0] == 'a' ? 'A' : 'T', mv + 1, before.cap_w);
                    else ADD(" %c%s, and SRS could not put it back (%s): check it on this page.", mv[0] == 'a' ? 'A' : 'T', mv + 1,
                             m[0] ? m : "it does not read as before");
                }
            } else {
                ADD(" SRS could not put the card's own automatic fan control back (%s): a fan curve point SRS staged may wait in the driver "
                    "and would reach the card at the next commit by any program. Use Go back to factory settings (sysreport-search burner "
                    "restore stock), or switch the PC fully off and on.", rwhy[0] ? rwhy : "the driver refused \"r\"");
                const char *oc2 = NULL;
                char ow[600];
                int owner_now = fan_owner(ctx->root, &oc2, ow, sizeof ow);
                if (owner_now) ADD(" LACT or CoolerControl runs now (%s), so SRS writes nothing more to the fan.", oc2 && !strcmp(oc2, "lact-fan") ? "LACT" : "CoolerControl");
                if (L.commit_unknown || R.commit_unknown) ADD(" The failed commit may have reached the card, so the card may run what SRS asked for.");   /* (4.2.2, R4 minor: also a put-back "r" the driver answered with an error) */
                if (rq->method == BDM_APPLY_FAN_CURVE && staged_pts && !committed && !owner_now) {
                    /* "r" was not possible: the points the file showed before are staged back (staging only), as the OverDrive
                       stage-back does. The card STAYS marked (fan-staged) - 3.0 phase 10 triple check: every point written put
                       the staged table on the manual curve, which the file does not show; only a successful "r" clears it */
                    int sb = 1;
                    for (i = 0; i < f0.curve.n && sb; i++) {
                        snprintf(cmd, sizeof cmd, "%d %d %d", i, f0.curve.p[i].t_c, f0.curve.p[i].pct);
                        if (fan_write(&W, fc, "fan_curve", cmd, &R)) sb = 0;
                    }
                    if (sb) ADD(" The points the fan curve file showed before were staged back (staged, not committed).");
                }
            }
        } else if (rq->method == BDM_APPLY_ZERO_RPM && f0.zero_state == 1) {
            /* staged (not committed): the earlier values staged back; committed: the earlier values written and committed if the
               table may be - but never zero RPM on with a stop temperature above SRS's 50 C or not known (3.0 phase 10 triple
               check): then zero RPM is put OFF (the fans always spin) and the answer says so */
            int may = committed || L.commit_unknown;   /* (M29: a failed commit may have reached the card: put back with a commit) */
            int back_on = f0.zero.v, unsafe_back = may && f0.zero.v == 1 && (f0.stop_state != 1 || f0.stop.v > BF_ZERO_STOP_MAX_C);
            const char *oc2 = NULL;
            char ow[600], pw_after[500] = "";
            int pb_after = 0;
            if (unsafe_back) back_on = 0;
            if (fan_owner(ctx->root, &oc2, ow, sizeof ow)) {
                /* RTM review L48: LACT or CoolerControl appeared in the middle: SRS writes nothing more to the fan, no set-back
                   either (as for a curve) */
                ADD(" LACT or CoolerControl runs now (%s), so SRS writes nothing more to the fan, not even the earlier zero-RPM setting%s.",
                    oc2 && !strcmp(oc2, "lact-fan") ? "LACT" : "CoolerControl", committed ? "" : " (what SRS staged waits in the driver)");
                goto zero_done;
            }
            snprintf(cmd, sizeof cmd, "%d", back_on);
            back = !fan_write(&W, fc, "fan_zero_rpm_enable", cmd, &R);
            if (back && !unsafe_back && rq->zero_stop_c != BF_NONE && f0.stop_state == 1) { snprintf(cmd, sizeof cmd, "%d", f0.stop.v); back = !fan_write(&W, fc, "fan_zero_rpm_stop_temperature", cmd, &R); }
            if (back && may) {
                int nc2 = 0;
                bp_carry c2[BP_MAX_CARRY];
                back = !fan_commit_ok(&W, &gt.limits, raw0, BDM_APPLY_ZERO_RPM, sets_stop, FCO_OWN_MARK, &nc2, c2, rwhy, sizeof rwhy, NULL) && !fan_write(&W, fc, "fan_zero_rpm_enable", "c", &R);
                if (back) fan_c = 1;
            }
            if (may) {   /* (RTM fix F1 M1: the put-back's own commit can move the power limit too) */
                char pm[500];
                bc_card fin;
                int ps = power_settle(&W, &gt.limits, &before, &fin, &R, pm, sizeof pm);
                if (ps) { pb_after = ps; snprintf(pw_after, sizeof pw_after, "%s", pm); }
            }
            if (unsafe_back)
                ADD(back ? " Zero RPM was put OFF (the fans always spin): SRS does not put back zero RPM on with a stop temperature above %d C or not known."
                         : " Putting zero RPM off did not work: check it on this page (SRS does not put back zero RPM on with a stop temperature above %d C).",
                    BF_ZERO_STOP_MAX_C);
            else ADD(back ? " The earlier zero-RPM setting was put back%s." : " Putting the earlier zero-RPM setting back did not work%s: check it on this page.",
                     committed ? "" : L.commit_unknown ? " (and committed: the failed commit may have reached the card)" : " (staged; nothing was committed)");
            if (pb_after) ADD(" %s%s.", pb_after < 0 ? "The power limit was NOT put back: " : "", pw_after);
            if (back) fan_dirty_set(before.pci, was_dirty);   /* nothing of SRS's waits in the driver any more */
zero_done:;
        }
        /* the fan-staged mark (set before the first point of a curve): off after a successful "r" (above); kept while any write
           reached the driver; as before this request when nothing did */
        if (marked && !back && !L.reached) fan_dirty_set(before.pci, was_dirty);
        fan_c |= R.commit_unknown;   /* (R4: a put-back "r" / "c" that the driver answered with an error may have reached the card too) */
        if (fan_c && fan_od_kept_text(&before)[0]) ADD(" O%s.", fan_od_kept_text(&before) + 1);   /* ("on Linux ..." -> "On Linux ...") */
        if (marked && fan_dirty_has(before.pci))
            ADD(" Until the fan is put back, SRS commits no voltage or clock change on this card (code fan-staged): a commit would send the staged fan values.");
        fan_read(&W, &f1, raw1);
        if (f1.curve_state == 1) ADD(" The fan curve file now shows: %s.", bf_points_words(f1.curve.p, f1.curve.n, shown, sizeof shown));
#undef ADD
        bd_buf_free(&tmp);
        bd_error(o, failed == 3 ? (fcode ? fcode : "foreign-value") : failed == 2 ? "write-failed" : "read-back", msg);
        snprintf(ctx->log, sizeof ctx->log, "user %u: %s on %s (PCI %s) FAILED: %s; writes: %s; set back: %s", ctx->uid, bd_method_name(rq->method),
                 before.card, before.pci, why, L.dn ? L.done : "none", R.dn ? R.done : "none");
        goto out;
    }
    /* the card's own curve ("r"), or a whole curve inside SRS's rules that reads back as committed (3.0 phase 10 triple check,
       a choice: the staged table then holds exactly that checked, committed curve - nothing unchecked is left to send) */
    if (rq->method == BDM_RESET_FAN || rq->method == BDM_APPLY_FAN_CURVE) fan_dirty_set(before.pci, FD_NONE);
    else if (marked) fan_dirty_set(before.pci, was_dirty);   /* zero RPM committed as asked: nothing of SRS's left staged (RTM review M9) */
    if (rq->method == BDM_RESET_FAN) fan_own_note(&W.d, &before);   /* the card's own curve, never marked by the start check */
    fan_json(o, "fan_before", &f0);
    fan_json(o, "fan_after", &f1);
    bd_puts(o, ",\"changed\":true,\"also_committed\":{");
    for (i = 0; i < nc; i++) { bd_puts(o, i ? "," : ""); bd_jint(o, carry[i].key, carry[i].value); }
    bd_puts(o, "},\"note\":");
    {
        char note[1000], ct[400];
        bp_carry_text(carry, nc, ct, sizeof ct);
        const char *kt = fan_od_kept_text(&before);
        snprintf(note, sizeof note, "%s%s%s%s%s", rq->method == BDM_RESET_FAN ? "the card's own fan settings are back (its automatic fan control)" :
                 rq->method == BDM_APPLY_FAN_CURVE ? "the driver took this fan curve and committed it (above its last point the curve asks for full speed; how "
                                                     "a real card's firmware follows a curve between and above its points is not checked yet)" :
                 "zero RPM is set", nc ? "; the driver's table also showed these values, all inside SRS's limits: " : "", nc ? ct : "",
                 kt[0] ? "; " : "", kt);
        bd_jstr(o, note);
    }
    bd_puts(o, "}}\n");
    snprintf(ctx->log, sizeof ctx->log, "user %u: %s on %s (PCI %s): %s; read back as written", ctx->uid, bd_method_name(rq->method), before.card, before.pci, L.done);
out:
    if (gated) bs_write_seen(ctx, rq);
    if (fc >= 0) close(fc);
    free(raw0);
    bc_close_dirs(&W.d);
    bd_write_unlock();
}
