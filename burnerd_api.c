/* burnerd_api.c - srs-burnerd's answers (see burnerd_api.h).
 *
 * Based on Tux Burner's service (tux-burnerd, from PenguinBurner's daemon): its answer shape where the meaning is the
 * same ("ok", "result", "error", protocol_major, a list of capability words), ported to C for SRS. Tux Burner is
 * Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek; both GPL-3.0-or-later. Changes from it:
 * cards named by PCI address (not an index), all cards in one answer, the limits reported by the service, a "code"
 * on refusals, a sleeping card is not read.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burnerd_api.h"
#include "burner_card.h"
#include "burnerd_req.h"
#include "srs.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* what this service can do. No tuning word (amd-tuning-v1 ...) until the write path exists (design phase 3) */
static const char *const caps[] = { "srs-burnerd-v1", "gpu-capabilities-v1", "gpu-telemetry-v1" };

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

static void putf(bd_buf *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void putf(bd_buf *o, const char *fmt, ...)
{
    char t[256];
    va_list ap;
    int l;
    va_start(ap, fmt);
    l = vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    if (l > 0) put(o, t, (size_t)l < sizeof t ? (size_t)l : sizeof t - 1);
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

static void jint(bd_buf *o, const char *k, int v)
{
    if (v == BC_NONE) putf(o, "\"%s\":null", k);
    else putf(o, "\"%s\":%d", k, v);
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

/* ------------------------------------------------------------------ the three answers */
static void a_status(bd_buf *o, int test_build)
{
    size_t i;
    puts_(o, "{\"ok\":true,\"result\":{\"service\":\"srs-burnerd\",\"version\":");
    jstr(o, SRS_VERSION);
    puts_(o, ",\"build\":");
    jstr(o, SRS_VERSION);
    putf(o, ",\"protocol_major\":%d,\"protocol_minor\":%d,\"capabilities\":[", BD_PROTOCOL_MAJOR, BD_PROTOCOL_MINOR);
    for (i = 0; i < sizeof caps / sizeof caps[0]; i++) { if (i) puts_(o, ","); jstr(o, caps[i]); }
    puts_(o, "],\"mode\":\"read-only\",\"session\":null,\"profile\":null");
    if (test_build) puts_(o, ",\"test_build\":true");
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

static void a_capabilities(bd_buf *o, const char *root, const bc_card *cards, int n, const bd_request *rq)
{
    int i, first = 1, shown = 0;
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
        puts_(o, ",\"tuning\":\"read-only\",\"voltage_offset\":{");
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
        if (amd && od)   /* the limits are AMD OverDrive rules; for other cards there are none yet */
            putf(o, "{\"voltage_floor_mv\":%d,\"voltage_floor_source\":\"default\",\"suggested_floor_mv\":%d,"
                    "\"sclk_ceiling_mhz\":%d,\"sclk_ceiling_source\":\"default\",\"sclk_suggested_cap_mhz\":%d}",
                 BD_VOLTAGE_FLOOR_MV, BD_SUGGESTED_FLOOR_MV, BD_SCLK_CEILING_MHZ, BD_SCLK_SUGGESTED_CAP_MHZ);
        else puts_(o, "null");
        puts_(o, "}");
    }
    puts_(o, "]}}\n");
    if (rq->has_pci && !shown) {
        char m[96];
        snprintf(m, sizeof m, "no graphics card at PCI %s", rq->pci);
        bd_error(o, "no-card", m);
    }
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

void bd_answer(const char *root, int test_build, const char *line, size_t len, bd_buf *o)
{
    bd_request rq;
    char err[200];
    o->n = 0;
    o->full = 0;
    if (bd_parse(line, len, &rq, err, sizeof err)) { bd_error(o, "bad-request", err); return; }
    if (rq.method == BDM_STATUS) a_status(o, test_build);
    else {
        bc_card cards[BC_MAXGPU];
        int n = bc_cards(root, cards, BC_MAXGPU, rq.wake);
        if (rq.method == BDM_GPU_CAPABILITIES) a_capabilities(o, root, cards, n, &rq);
        else a_telemetry(o, cards, n, &rq);
    }
    if (o->full) bd_error(o, "too-long", "the answer would be too long");
}
