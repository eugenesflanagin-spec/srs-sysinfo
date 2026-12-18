/* SPDX-License-Identifier: GPL-3.0-only */
/* burnerd_api.c - srs-burnerd's answers (see burnerd_api.h).
 *
 * Based on Tux Burner's service (tux-burnerd, from PenguinBurner's daemon): its answer shape where the meaning is the
 * same ("ok", "result", "error", protocol_major, a list of capability words), ported to C for SRS. Tux Burner is
 * Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek (Tux Burner: GPL-3.0-or-later;
 * PenguinBurner's daemon: GPL-3.0-only). Changes from it:
 * cards named by PCI address (not an index), all cards in one answer, the limits reported by the service, a "code"
 * on refusals, a sleeping card is not read, the writes locked until the agreement is accepted (status says why).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-only (this file; the rest of SRS is
 * GPL-3.0-or-later). This file is ported from PenguinBurner's daemon by way of Tux Burner, and PenguinBurner 0.8.3's
 * daemon (its burnerd/Cargo.toml) says GPL-3.0-only, the strictest of its labels, so this file keeps that licence:
 * GPL version 3 only, not "or any later version". It can become GPL-3.0-or-later like the rest of SRS if
 * PenguinBurner's author confirms that licence for the daemon. */
#include "burnerd_api.h"
#include "burnerd_boot.h"
#include "burnerd_cpu.h"
#include "burnerd_hwread.h"   /* 4.0 chain C: the CPU hardware reads */
#include "burnerd_nvidia.h"
#include "burner_nvplan.h"
#include "burner_card.h"
#include "burnerd_req.h"
#include "burnerd_session.h"
#include "burnerd_watch.h"
#include "cpu_smu.h"
#include "srs.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

/* what this service can do (the same words as Tux Burner where the behaviour is the same). fan-curve-v1 (3.0):
   gpu_apply_fan_curve, gpu_apply_zero_rpm, gpu_reset_fan. nvidia-tuning-v1 (3.0, protocol 1.5; untested on real hardware):
   an NVIDIA card's offsets, power limit (never above factory) and clock lock through NVML, and its curve READ
   (gpu_vf_snapshot). The profiles themselves are the user's files; the service keeps only the start-up one. cpu-co-read-v1
   (3.2, protocol 1.6): cpu_co_read, every CPU core's Curve Optimizer value (cpu_smu.c; read only, no agreement). cpu-co-tune-v1
   (4.0, protocol 1.7): the CPU CO session (burnerd_cpu.c; the CPU agreement) and status "cpu". cpu-boost-tune-v1 (4.0, protocol 1.9,
   chain D): cpu_boost_set, boost / EPP / each core's highest clock in the same session. cpu-limits-tune-v1 (4.0, protocol 1.9, chain D
   Task 11): cpu_limits_set, the PBO limits (PPT, TDC, EDC, Tctl) in the same session, each write read back from the PM table.
   nvme-ps-read-v1 (4.2.2, protocol 1.10): nvme_ps_read, every NVMe controller's current power state and that state's RATED maximum power
   (never a measurement), read only - burnerd_nvme.c sends nothing to a drive but Identify Controller (0x06, CNS 1) and Get Features
   FID 0x02 (0x0A); no field in the request names a device or a command; at most one fresh read per user in 5 s (burnerd_hwread.c) */
static const char *const caps[] = { "srs-burnerd-v1", "gpu-capabilities-v1", "gpu-telemetry-v1", "amd-tuning-v1", "amd-lact-gate-v1",
                                    "amd-sclk-ceiling-v1", "amd-limits-file-v1", "gpu-reset-defaults-v1", "tuning-session-v1",
                                    "gpu-reset-events-v1", "start-values-v1", "boot-profile-v1", "fan-curve-v1", "nvidia-tuning-v1",
                                    "cpu-co-read-v1", "cpu-co-tune-v1",
                                    /* 4.0 chain C (protocol 1.8): cpu_pm_read (the PM table, once a second per user) and umc_read (one
                                       memory channel's named UMC registers); task 10: msr_read (msr-read-v1); task 11: ec_read (ec-read-v1,
                                       the EC's 256 registers, read only) */
                                    "cpu-pm-read-v1", "umc-read-v1", "msr-read-v1", "ec-read-v1",
                                    /* 4.0 chain D (protocol 1.9): cpu_boost_set; cpu_limits_set (Task 11) */
                                    "cpu-boost-tune-v1", "cpu-limits-tune-v1",
                                    /* 4.2.2 (protocol 1.10): nvme_ps_read - each NVMe drive's current power state and that state's rated
                                       maximum power, READ only (burnerd_nvme.c: Admin Identify Controller and Get Features FID 0x02 are the
                                       only commands ever sent; burnerd_hwread.c answers, at most one fresh read per user in 5 s) */
                                    "nvme-ps-read-v1" };

/* ------------------------------------------------------------------ the answer buffer */
static void put(bd_buf *o, const char *s, size_t l)
{
    if (o->full) return;
    if (o->n + l + 2 > BD_MAX_ANSWER) { o->full = 1; return; }
    if (o->n + l + 2 > o->cap) {
        size_t c = o->cap ? o->cap : 4096;
        char *nb;
        while (c < o->n + l + 2) c *= 2;
        if (c > BD_MAX_ANSWER) c = BD_MAX_ANSWER;
        if (!(nb = realloc(o->b, c))) { o->full = 1; return; }
        o->b = nb;
        o->cap = c;
    }
    memcpy(o->b + o->n, s, l);
    o->n += l;
    o->b[o->n] = 0;
}

static void puts_(bd_buf *o, const char *s) { put(o, s, strlen(s)); }
void bd_puts(bd_buf *o, const char *s) { put(o, s, strlen(s)); }

static void vputf(bd_buf *o, const char *fmt, va_list ap)
{
    char t[256];
    int l = vsnprintf(t, sizeof t, fmt, ap);
    if (l > 0) put(o, t, (size_t)l < sizeof t ? (size_t)l : sizeof t - 1);
}

static void putf(bd_buf *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void putf(bd_buf *o, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vputf(o, fmt, ap);
    va_end(ap);
}

void bd_putf(bd_buf *o, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vputf(o, fmt, ap);
    va_end(ap);
}

/* a JSON string: quotes, backslashes and control characters escaped; bytes that are not ASCII become "?" (every
   word this service sends is its own or comes from a kernel file, so nothing of value is lost) */
static void jstr(bd_buf *o, const char *s)
{
    put(o, "\"", 1);
    for (; s && *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { char e[2] = { '\\', (char)ch }; put(o, e, 2); }
        else if (ch < 0x20) putf(o, "\\u%04x", ch);
        else if (ch >= 0x7f) put(o, "?", 1);
        else put(o, (const char *)&ch, 1);
    }
    put(o, "\"", 1);
}

void bd_jstr(bd_buf *o, const char *s) { jstr(o, s); }

static void jint(bd_buf *o, const char *k, int v)
{
    if (v == BC_NONE) putf(o, "\"%s\":null", k);
    else putf(o, "\"%s\":%d", k, v);
}

void bd_jint(bd_buf *o, const char *k, int v) { jint(o, k, v); }

int bd_writes_allowed(const bd_gates *g, const char **code, char *why, size_t n)
{
    if (g->agreement != BD_AGREEMENT_VERSION) {
        *code = "no-agreement";
        if (!g->agreement)
            snprintf(why, n, "changes are locked: the GPU tuning agreement has not been accepted for this service. Read it "
                             "(/usr/lib/srs/srs-burnerd --agreement), then: pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=%d",
                     BD_AGREEMENT_VERSION);
        else
            snprintf(why, n, "changes are locked: the settings file holds agreement version %d, this srs-burnerd shows version %d. "
                             "Read it (/usr/lib/srs/srs-burnerd --agreement), then: pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=%d",
                     g->agreement, BD_AGREEMENT_VERSION, BD_AGREEMENT_VERSION);
        return 0;
    }
    if (!g->limits_ok) {
        *code = "bad-limits";
        snprintf(why, n, "changes are locked: %s. Fix it or put the defaults back: pkexec /usr/lib/srs/srs-burnerd --set-limit voltage-floor=default",
                 g->limits_why[0] ? g->limits_why : "the limits file cannot be read");
        return 0;
    }
    *code = NULL;
    if (n) why[0] = 0;
    return 1;
}

static void get_gates(bd_ctx *ctx, bd_gates *g)
{
    memset(g, 0, sizeof *g);
    bp_limits_default(&g->limits);
    g->limits_ok = 1;
    if (ctx->gates) ctx->gates(g);
}

static void jpair(bd_buf *o, const char *k, const int r[2])
{
    if (r[0] == BC_NONE || r[1] == BC_NONE) putf(o, "\"%s\":null", k);
    else putf(o, "\"%s\":[%d,%d]", k, r[0], r[1]);
}

static void jdbl(bd_buf *o, const char *k, double v)
{
    if (v < 0 || v > 1e9) putf(o, "\"%s\":null", k);
    else putf(o, "\"%s\":%.1f", k, v);
}

void bd_buf_free(bd_buf *o) { free(o->b); memset(o, 0, sizeof *o); }

void bd_error(bd_buf *o, const char *code, const char *msg)
{
    o->n = 0;
    o->full = 0;
    puts_(o, "{\"ok\":false,\"error\":");
    jstr(o, msg);
    if (code) { puts_(o, ",\"code\":"); jstr(o, code); }
    puts_(o, "}\n");
}

/* a new id each time the service starts (3.0 phase 6 review 3): its counts begin again at 0 then, so a client that sees
   another id knows the service restarted, even when the counts were 0 before and after. Random; not a secret */
static char start_id[17];
static pthread_once_t start_once = PTHREAD_ONCE_INIT;
static void start_id_make(void)
{
    unsigned char r[8];
    size_t got = 0;
    int k;
    while (got < sizeof r) {
        ssize_t n = getrandom(r + got, sizeof r - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
    }
    if (got < sizeof r) {   /* no random bytes: the start time and the process id still differ between starts */
        struct timespec ts;
        unsigned long long x;
        clock_gettime(CLOCK_REALTIME, &ts);
        x = (unsigned long long)ts.tv_sec * 1000003ULL ^ (unsigned long long)ts.tv_nsec ^ ((unsigned long long)getpid() << 40);
        for (k = 0; k < 8; k++) r[k] = (unsigned char)(x >> (8 * k));
    }
    for (k = 0; k < 8; k++) snprintf(start_id + 2 * k, 3, "%02x", r[k]);
}

/* ,"reset_watch":{...}: what the service watches for GPU resets, and how long writes to the card (pci; NULL = any)
   must still wait */
static void reset_watch_json(bd_buf *o, const char *pci)
{
    rw_info i;
    pthread_once(&start_once, start_id_make);
    rw_status(&i);
    puts_(o, ",\"reset_watch\":{\"source\":");
    jstr(o, i.source);
    putf(o, ",\"listening\":%s,\"why_not\":", i.listening ? "true" : "false");
    if (i.listening) puts_(o, "null"); else jstr(o, i.why[0] ? i.why : "not started");
    putf(o, ",\"events_seen\":%lu,\"resets\":%lu,\"events_lost\":%lu,\"quiet_wait_s\":%d,\"writes_wait_s\":%lld,\"start_id\":\"%s\"}", i.seen, i.resets,
         i.lost, i.quiet_ms / 1000, (rw_quiet_left_ms(pci) + 999) / 1000, start_id);
}

/* ------------------------------------------------------------------ the answers */
static void a_status(bd_buf *o, bd_ctx *ctx)
{
    size_t i;
    bd_gates g;
    const char *code;
    char why[400];
    int can;
    get_gates(ctx, &g);
    can = bd_writes_allowed(&g, &code, why, sizeof why);
    puts_(o, "{\"ok\":true,\"result\":{\"service\":\"srs-burnerd\",\"version\":");
    jstr(o, SRS_VERSION);
    puts_(o, ",\"build\":");
    jstr(o, SRS_VERSION);
    putf(o, ",\"protocol_major\":%d,\"protocol_minor\":%d,\"capabilities\":[", BD_PROTOCOL_MAJOR, BD_PROTOCOL_MINOR);
    for (i = 0; i < sizeof caps / sizeof caps[0]; i++) { if (i) puts_(o, ","); jstr(o, caps[i]); }
    puts_(o, "],\"mode\":");
    jstr(o, can ? "tuning" : "read-only");
    putf(o, ",\"agreement_version\":%d,\"agreement_accepted\":%s,\"writes_locked\":", BD_AGREEMENT_VERSION, g.agreement == BD_AGREEMENT_VERSION ? "true" : "false");
    if (can) puts_(o, "null");
    else { puts_(o, "{\"code\":"); jstr(o, code); puts_(o, ",\"why\":"); jstr(o, why); puts_(o, "}"); }
    bs_status_json(o, ctx->uid);
    bb_status_json(o, ctx->uid);
    bcp_status_json(o, ctx->uid);   /* (4.0) the CPU CO session: "cpu" */
    reset_watch_json(o, NULL);
    bhr_status(o);   /* 4.0 chain C, task 10: "hw_read":{"msr_cpus":N} (the MSR descriptors systemd handed over) */
    {   /* 3.0 RTM (owner F6): CoolerControl and the graphics cards' fans, as the service decides it (only it can read
           CoolerControl's settings file, mode 0600): "none", "reads-only" (the fan may be changed), "controls", "unknown" */
        char ccm[1200], ccg[200];
        int cc = bc_coolercontrol_fan(ctx->root ? ctx->root : "", ccm, sizeof ccm, ccg, sizeof ccg);
        puts_(o, ",\"coolercontrol\":{\"state\":");
        jstr(o, bc_cc_word(cc));
        puts_(o, ",\"devices\":");
        jstr(o, ccg);
        puts_(o, ",\"text\":");
        jstr(o, ccm);
        puts_(o, "}");
    }
    puts_(o, ",\"profile\":null");
    if (ctx->test_build) puts_(o, ",\"test_build\":true");
    puts_(o, "}}\n");
}

static const char *od_word(int od)
{
    return od == BC_OD_OFFSETS ? "offsets" : od == BC_OD_OLDER ? "older-table" : od == BC_OD_UNREADABLE ? "not-readable" : "none";
}

static void card_head(bd_buf *o, const bc_card *g, int i)
{
    putf(o, "{\"index\":%d,\"card\":", i);
    jstr(o, g->card);
    puts_(o, ",\"pci\":");
    if (g->pci[0]) jstr(o, g->pci); else puts_(o, "null");
    puts_(o, ",\"vendor\":");
    jstr(o, g->vendor);
    putf(o, ",\"asleep\":%s", g->asleep ? "true" : "false");
}

/* what the service would change on this card (the planner's own checks, with no value given) */
static void can_change(bd_buf *o, const bc_card *g)
{
    int first = 1, ok = !strcmp(g->vendor, "amd") && !strcmp(g->driver, "amdgpu") && !g->asleep && g->od == BC_OD_OFFSETS;
    puts_(o, ",\"can_change\":[");
#define ITEM(cond, w) do { if (ok && (cond)) { putf(o, "%s\"%s\"", first ? "" : ",", w); first = 0; } } while (0)
    ITEM(g->vo_mv != BC_NONE && g->r_vo[0] != BC_NONE && g->r_vo[1] != BC_NONE, "voltage_offset");
    ITEM(g->sclk_off_mhz != BC_NONE && g->r_sclk[0] != BC_NONE && g->r_sclk[1] != BC_NONE, "sclk_offset");
    ITEM(g->mclk_max_mhz != BC_NONE && g->r_mclk[0] != BC_NONE && g->r_mclk[1] != BC_NONE, "mclk_max");
    ITEM(g->cap_w != BC_NONE && g->cap_min_w != BC_NONE && g->cap_max_w != BC_NONE && g->cap_default_w != BC_NONE, "power_limit");
    ITEM(1, "factory_reset");
#undef ITEM
    puts_(o, "]");
}

/* 3.0: an NVIDIA card's block in gpu_capabilities (NVML's values, SRS's NVIDIA limits); untested on real hardware */
static void nv_card_json(bd_buf *o, const bc_card *g, const bd_gates *gt, int can)
{
    bn_limits N;
    int r[2];
    bn_limits_of(&gt->limits, &N);
    puts_(o, ",\"nvidia\":{\"untested\":true,\"nvml\":");
    jstr(o, g->asleep ? "not-read" : g->nv == 1 ? "ok" : g->nv < 0 ? "unavailable" : "not-asked");
    puts_(o, ",\"why\":");
    if (g->nv < 0 && g->nv_why[0]) jstr(o, g->nv_why); else puts_(o, "null");
    puts_(o, ",\"name\":");
    if (g->nv == 1 && g->nv_name[0]) jstr(o, g->nv_name); else puts_(o, "null");
    puts_(o, ",\"core_offset\":{");
    jint(o, "current_mhz", g->nv_core_off); puts_(o, ","); jpair(o, "range_mhz", g->nv_r_core);
    puts_(o, "},\"memory_offset\":{");
    jint(o, "current_mhz", g->nv_mem_off); puts_(o, ","); jpair(o, "range_mhz", g->nv_r_mem);
    puts_(o, "},\"clock_lock\":{");
    r[0] = g->nv_clk_min; r[1] = g->nv_clk_max;
    jpair(o, "range_mhz", r); puts_(o, ",");
    jint(o, "srs_min_mhz", g->nv_lock_min); puts_(o, ","); jint(o, "srs_max_mhz", g->nv_lock_max);
    puts_(o, ",\"readable\":false},\"limited_by_mask\":");
    if (g->nv == 1 && g->nv_reasons != ~0ULL) putf(o, "%llu", g->nv_reasons); else puts_(o, "null");
    puts_(o, ",\"can_change\":[");
    if (g->nv == 1 && !g->asleep && can) {
        int first = 1;
#define NI(cond, w) do { if (cond) { putf(o, "%s\"%s\"", first ? "" : ",", w); first = 0; } } while (0)
        NI(g->nv_core_off != BC_NONE && g->nv_r_core[0] != BC_NONE, "core_offset");
        NI(g->nv_mem_off != BC_NONE && g->nv_r_mem[0] != BC_NONE, "memory_offset");
        NI(g->cap_w != BC_NONE && g->cap_min_w != BC_NONE && g->cap_default_w != BC_NONE, "power_limit");
        NI(g->nv_clk_min != BC_NONE, "clock_lock");
        NI(1, "factory_reset");
#undef NI
    }
    puts_(o, "],\"limits\":");
    if (gt->limits_ok)
        putf(o, "{\"core_offset_ceiling_mhz\":%d,\"core_offset_suggested_cap_mhz\":%d,\"memory_offset_ceiling_mhz\":%d,"
                "\"power_ceiling\":\"the card's default (factory) limit, as NVML reports it\",\"curve\":\"read only\",\"allow_lact_override\":%s}",
             N.core_ceiling, N.core_cap, N.mem_ceiling, gt->limits.allow_lact_override ? "true" : "false");
    else puts_(o, "null");
    puts_(o, "}");
}

static void a_capabilities(bd_buf *o, bd_ctx *ctx, const bc_card *cards, int n, const bd_request *rq)
{
    const char *root = ctx->root, *code;
    int i, first = 1, shown = 0, can;
    bd_gates gt;
    char why[400];
    get_gates(ctx, &gt);
    can = bd_writes_allowed(&gt, &code, why, sizeof why);
    puts_(o, "{\"ok\":true,\"result\":{");
    putf(o, "\"gpu_count\":%d,\"lact_running\":%s,\"gpus\":[", n, bc_lact_running(root) ? "true" : "false");
    for (i = 0; i < n; i++) {
        const bc_card *g = &cards[i];
        int od = g->od == BC_OD_OFFSETS, amd = !strcmp(g->vendor, "amd");
        int r_cap[2];
        if (rq->has_pci && strcmp(g->pci, rq->pci)) continue;
        if (!first) puts_(o, ",");
        first = 0;
        shown++;
        card_head(o, g, i);
        putf(o, ",\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\",\"subsystem_vendor_id\":\"0x%04x\",\"subsystem_device_id\":\"0x%04x\",\"revision\":\"0x%02x\",\"driver\":",
             g->vendor_id & 0xffff, g->device_id & 0xffff, g->sub_vendor & 0xffff, g->sub_device & 0xffff, g->revision & 0xff);
        if (g->driver[0]) jstr(o, g->driver); else puts_(o, "null");
        puts_(o, ",\"overdrive\":");
        jstr(o, g->asleep ? "not-read" : od_word(g->od));
        puts_(o, ",\"tuning\":");
        jstr(o, ((amd && od) || (!strcmp(g->vendor, "nvidia") && !strcmp(g->driver, "nvidia") && g->nv == 1 && !g->asleep)) && can ? "writable" : "read-only");
        can_change(o, g);
        puts_(o, ",\"voltage_offset\":{");
        jint(o, "current_mv", g->vo_mv); puts_(o, ","); jpair(o, "range_mv", g->r_vo);
        puts_(o, "},\"sclk_offset\":{");
        jint(o, "current_mhz", g->sclk_off_mhz); puts_(o, ","); jpair(o, "range_mhz", g->r_sclk);
        puts_(o, "},\"sclk_max\":{");
        jint(o, "current_mhz", g->sclk_max_mhz); puts_(o, ","); jpair(o, "range_mhz", g->r_sclk_abs);
        puts_(o, "},\"mclk_max\":{");
        jint(o, "current_mhz", g->mclk_max_mhz); puts_(o, ","); jpair(o, "range_mhz", g->r_mclk);
        puts_(o, "},\"power_limit\":{");
        r_cap[0] = g->cap_min_w; r_cap[1] = g->cap_max_w;
        jint(o, "current_w", g->cap_w); puts_(o, ","); jpair(o, "range_w", r_cap); puts_(o, ","); jint(o, "default_w", g->cap_default_w);
        puts_(o, "},\"limits\":");
        if (amd && od && gt.limits_ok) {   /* the limits are AMD OverDrive rules; for other cards there are none yet */
            putf(o, "{\"voltage_floor_mv\":%d,\"voltage_floor_source\":", gt.limits.floor_mv);
            jstr(o, gt.limits.floor_source);
            putf(o, ",\"suggested_floor_mv\":%d,\"sclk_ceiling_mhz\":%d,\"sclk_ceiling_source\":", gt.limits.suggested_floor_mv, gt.limits.ceiling_mhz);
            jstr(o, gt.limits.ceiling_source);
            putf(o, ",\"sclk_suggested_cap_mhz\":%d,\"power_ceiling\":\"the card's maximum (power1_cap_max)\",\"allow_lact_override\":%s}",
                 gt.limits.suggested_cap_mhz, gt.limits.allow_lact_override ? "true" : "false");
        } else if (amd && od) {   /* never a guess: a limits file that cannot be trusted shows no limits at all */
            puts_(o, "null,\"limits_error\":");
            jstr(o, gt.limits_why);
        } else puts_(o, "null");
        if (!strcmp(g->vendor, "nvidia")) nv_card_json(o, g, &gt, can);
        if ((amd && od) || (!strcmp(g->vendor, "nvidia") && g->nv == 1)) {   /* "how it was" (for Go back to how it was), the tuning session, the quiet wait after a reset */
            long long q = g->pci[0] ? rw_quiet_left_ms(g->pci) : 0;
            bs_card_json(o, g, ctx->uid);
            putf(o, ",\"reset_wait_s\":%lld", (q + 999) / 1000);
        }
        puts_(o, "}");
    }
    puts_(o, "]}}\n");
    if (rq->has_pci && !shown) {
        char m[96];
        snprintf(m, sizeof m, "no graphics card at PCI %s", rq->pci);
        bd_error(o, "no-card", m);
    }
}

/* gpu_reset_events: the reset watch's events (all cards, or one) since a moment after the PC started */
static void a_reset_events(bd_buf *o, const bd_request *rq)
{
    rw_event ev[RW_MAXEV];
    int n = rw_events(ev, RW_MAXEV, rq->has_pci ? rq->pci : NULL, (double)rq->since_boot_s), i;
    struct timespec ts;
    double now;
    clock_gettime(CLOCK_BOOTTIME, &ts);
    now = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
    puts_(o, "{\"ok\":true,\"result\":{\"pci\":");
    if (rq->has_pci) jstr(o, rq->pci); else puts_(o, "null");
    reset_watch_json(o, rq->has_pci ? rq->pci : NULL);
    putf(o, ",\"now_boot_s\":%.1f,\"events\":[", now);
    for (i = 0; i < n; i++) {
        putf(o, "%s{\"boot_s\":%.1f,\"ago_s\":%.1f,\"kind\":", i ? "," : "", ev[i].boot_s, now - ev[i].boot_s);
        jstr(o, ev[i].kind);
        puts_(o, ",\"pci\":");
        if (ev[i].pci[0]) jstr(o, ev[i].pci); else puts_(o, "null");
        puts_(o, ",\"wedged\":");
        if (ev[i].detail[0]) jstr(o, ev[i].detail); else puts_(o, "null");
        puts_(o, ",\"task\":");
        if (ev[i].task[0]) jstr(o, ev[i].task); else puts_(o, "null");
        if (ev[i].pid >= 0) putf(o, ",\"pid\":%d}", ev[i].pid); else puts_(o, ",\"pid\":null}");
    }
    puts_(o, "]}}\n");
}

static void a_telemetry(bd_buf *o, const bc_card *cards, int n, const bd_request *rq)
{
    int i, first = 1, shown = 0;
    puts_(o, "{\"ok\":true,\"result\":{\"gpus\":[");
    for (i = 0; i < n; i++) {
        const bc_card *g = &cards[i];
        if (rq->has_pci && strcmp(g->pci, rq->pci)) continue;
        if (!first) puts_(o, ",");
        first = 0;
        shown++;
        card_head(o, g, i);
        puts_(o, ",");
        jdbl(o, "edge_c", g->edge_c); puts_(o, ",");
        jdbl(o, "junction_c", g->junction_c); puts_(o, ",");
        jdbl(o, "power_w", g->power_w); puts_(o, ",");
        jdbl(o, "clock_mhz", g->clock_mhz); puts_(o, ",");
        jdbl(o, "vddgfx_mv", g->vddgfx_mv); puts_(o, ",");
        jdbl(o, "fan_rpm", g->fan_rpm);
        puts_(o, "}");
    }
    puts_(o, "]}}\n");
    if (rq->has_pci && !shown) {
        char m[96];
        snprintf(m, sizeof m, "no graphics card at PCI %s", rq->pci);
        bd_error(o, "no-card", m);
    }
}

/* cpu_co_read (3.2): every core's CO through cpu_smu.c, under the service's own root ("" = the real system) */
static void a_cpu_co(bd_buf *o, bd_ctx *ctx)
{
    cs_read r;
    char *j;
    cs_smu_read(ctx->root ? ctx->root : "", &r);
    if (!(j = cs_json(&r))) { bd_error(o, "out-of-memory", "out of memory"); return; }
    puts_(o, "{\"ok\":true,\"result\":");
    puts_(o, j);
    puts_(o, "}\n");
    free(j);
}

void bd_answer(bd_ctx *ctx, const char *line, size_t len, bd_buf *o)
{
    bd_request rq;
    char err[BD_ERR_MAX];   /* (4.0, Task 7) the unknown-method sentence names every method: it outgrew 200 bytes */
    o->n = 0;
    o->full = 0;
    ctx->log[0] = 0;
    if (bd_parse(line, len, &rq, err, sizeof err)) { bd_error(o, "bad-request", err); return; }
    if (rq.method == BDM_STATUS) a_status(o, ctx);
    else if (rq.method == BDM_RESET_EVENTS) a_reset_events(o, &rq);
    else if (BDM_IS_WRITE(rq.method)) bd_write(ctx, &rq, o);
    else if (BDM_IS_FAN(rq.method)) bd_write_fan(ctx, &rq, o);
    else if (BDM_IS_SESSION(rq.method)) bs_answer(ctx, &rq, o);
    else if (BDM_IS_BOOT(rq.method)) bb_answer(ctx, &rq, o);
    else if (rq.method == BDM_VF_SNAPSHOT) bd_nv_snapshot(ctx, &rq, o);
    else if (rq.method == BDM_CPU_CO_READ) a_cpu_co(o, ctx);
    else if (BDM_IS_CPU(rq.method)) bcp_answer(ctx, &rq, o);   /* (4.0 chain A Task 7) the CPU CO session (burnerd_cpu.c) */
    else if (BDM_IS_HWREAD(rq.method)) bhr_answer(ctx, &rq, o);
    else if (BDM_IS_CPU_TUNE(rq.method)) bcp_dispatch_ext(ctx, &rq, o);   /* (4.0 chain D Task 6) the same session's boost / limits (A's bcp_ext) */
    else {
        bc_card cards[BC_MAXGPU];
        /* 3.0 RTM final fixes (p1-F12 / p2-F15): "wake" with a "pci" wakes that card only (NVML included), never the others */
        int n = bc_cards_wake(ctx->root, cards, BC_MAXGPU, rq.wake, rq.has_pci ? rq.pci : NULL);
        if (rq.method == BDM_GPU_CAPABILITIES) a_capabilities(o, ctx, cards, n, &rq);
        else a_telemetry(o, cards, n, &rq);
    }
    if (o->full) bd_error(o, "too-long", "the answer would be too long");
}
