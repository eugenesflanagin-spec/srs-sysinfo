/* SPDX-License-Identifier: GPL-3.0-only */
/* burnerd_req.c - srs-burnerd's strict request reader (see burnerd_req.h).
 *
 * Based on Tux Burner's service (tux-burnerd, from PenguinBurner's daemon): its request rules (unknown request fields
 * are refused, "request method is required"), ported to C for SRS. Tux Burner is Copyright (C) 2026 Eugene Flanagin,
 * a fork of PenguinBurner by jpietek (Tux Burner: GPL-3.0-or-later; PenguinBurner's daemon: GPL-3.0-only). Changes
 * from it: one flat object only (no nested values), a field may not appear twice, nothing may follow the object, a NUL byte or U+0000 is refused; a write names its card
 * by PCI address and all four PCI ids (not an index); numbers must be plain whole numbers; "override_lact" and the
 * two confirmations must be true or false (null is not "false"); there are no requests that change a limit.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-only (this file; the rest of SRS is
 * GPL-3.0-or-later). This file is ported from PenguinBurner's daemon by way of Tux Burner, and PenguinBurner 0.8.3's
 * daemon (its burnerd/Cargo.toml) says GPL-3.0-only, the strictest of its labels, so this file keeps that licence:
 * GPL version 3 only, not "or any later version". It can become GPL-3.0-or-later like the rest of SRS if
 * PenguinBurner's author confirms that licence for the daemon. */
#include "burnerd_req.h"
#include "burner_card.h"
#include "cpu_hwread.h"   /* 4.0 chain C, task 10: the MSR allow-list (chr_msr_allowed) */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BD_MAX_FIELDS 16
#define BD_MAX_STR 256

enum { JV_STR, JV_TRUE, JV_FALSE, JV_NULL, JV_NUM };

typedef struct {
    char key[64];
    int type;
    char str[BD_MAX_STR];           /* a string's value; a number's own text (JV_NUM) */
    int whole;                      /* JV_NUM: a plain whole number (no fraction, no exponent) */
} bd_field;

typedef struct {
    const unsigned char *p, *end;
} bd_cur;

static void ws(bd_cur *c) { while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\r' || *c->p == '\n')) c->p++; }

static int hexval(unsigned char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

/* a JSON string into out (at most n - 1 bytes, NUL-terminated). -1 = broken, -2 = too long, -3 = holds U+0000 */
static int str(bd_cur *c, char *out, size_t n)
{
    size_t o = 0;
    if (c->p >= c->end || *c->p != '"') return -1;
    c->p++;
    while (c->p < c->end && *c->p != '"') {
        unsigned ch = *c->p++;
        if (ch < 0x20) return -1;                    /* a raw control character: not JSON */
        if (ch == '\\') {
            if (c->p >= c->end) return -1;
            ch = *c->p++;
            switch (ch) {
            case '"': case '\\': case '/': break;
            case 'b': ch = '\b'; break;
            case 'f': ch = '\f'; break;
            case 'n': ch = '\n'; break;
            case 'r': ch = '\r'; break;
            case 't': ch = '\t'; break;
            case 'u': {
                unsigned cp = 0;
                int k;
                if (c->end - c->p < 4) return -1;
                for (k = 0; k < 4; k++) { int h = hexval(c->p[k]); if (h < 0) return -1; cp = cp * 16 + (unsigned)h; }
                c->p += 4;
                if (!cp) return -3;
                if (cp >= 0x80) {   /* no request word is outside ASCII: keep a stand-in, the word then matches nothing */
                    if (cp >= 0xd800 && cp <= 0xdfff) return -1;   /* half of a pair: refused rather than guessed */
                    ch = '?';
                } else ch = cp;
                break;
            }
            default: return -1;
            }
        }
        if (o + 1 >= n) return -2;
        out[o++] = (char)ch;
    }
    if (c->p >= c->end) return -1;
    c->p++;
    out[o] = 0;
    return 0;
}

static int lit(bd_cur *c, const char *w)
{
    size_t l = strlen(w);
    if ((size_t)(c->end - c->p) < l || memcmp(c->p, w, l)) return 0;
    c->p += l;
    return 1;
}

/* a JSON number (its whole grammar). *whole = it has no fraction and no exponent */
static int num(bd_cur *c, int *whole)
{
    int digits = 0;
    *whole = 1;
    if (c->p < c->end && *c->p == '-') c->p++;
    if (c->p < c->end && *c->p == '0') { c->p++; digits = 1; }
    else while (c->p < c->end && *c->p >= '0' && *c->p <= '9') { c->p++; if (++digits > 40) return 0; }
    if (!digits) return 0;
    if (c->p < c->end && *c->p == '.') {
        *whole = 0;
        c->p++;
        digits = 0;
        while (c->p < c->end && *c->p >= '0' && *c->p <= '9') { c->p++; if (++digits > 40) return 0; }
        if (!digits) return 0;
    }
    if (c->p < c->end && (*c->p == 'e' || *c->p == 'E')) {
        *whole = 0;
        c->p++;
        if (c->p < c->end && (*c->p == '+' || *c->p == '-')) c->p++;
        digits = 0;
        while (c->p < c->end && *c->p >= '0' && *c->p <= '9') { c->p++; if (++digits > 6) return 0; }
        if (!digits) return 0;
    }
    return 1;
}

/* a word from the request, made safe to repeat in an answer: printable ASCII only, at most 40 letters */
static void shown(const char *s, char *out, size_t n)
{
    size_t o = 0;
    for (; *s && o + 4 < n && o < 40; s++) out[o++] = (*s >= 0x20 && *s < 0x7f && *s != '"' && *s != '\\') ? *s : '?';
    if (*s && o + 4 < n) { memcpy(out + o, "...", 3); o += 3; }
    out[o] = 0;
}

#define ID_FIELDS "pci", "vendor_id", "device_id", "subsystem_vendor_id", "subsystem_device_id"
static const struct { int id; const char *name; const char *fields[16]; const char *needs; } methods[] = {
    { BDM_STATUS, "status", { NULL }, NULL },
    { BDM_GPU_CAPABILITIES, "gpu_capabilities", { "pci", "wake", NULL }, NULL },
    { BDM_GPU_TELEMETRY, "gpu_telemetry", { "pci", "wake", NULL }, NULL },
    { BDM_RESET_EVENTS, "gpu_reset_events", { "pci", "since_boot_s", NULL }, NULL },
    { BDM_APPLY_VOLTAGE, "gpu_apply_voltage_offset", { ID_FIELDS, "voltage_offset_mv", "override_lact", "session", NULL }, "voltage_offset_mv" },
    { BDM_APPLY_CLOCK, "gpu_apply_clock_offsets", { ID_FIELDS, "sclk_offset_mhz", "memory_offset_mhz", "override_lact", "past_suggested_cap", "session", NULL }, NULL },
    { BDM_APPLY_MEMORY, "gpu_apply_memory_clock", { ID_FIELDS, "mclk_max_mhz", "override_lact", "session", NULL }, "mclk_max_mhz" },
    { BDM_APPLY_POWER, "gpu_apply_power_limit", { ID_FIELDS, "power_limit_w", "override_lact", "above_factory_power", "session", NULL }, "power_limit_w" },
    { BDM_APPLY_SETTINGS, "gpu_apply_settings", { ID_FIELDS, "voltage_offset_mv", "sclk_offset_mhz", "mclk_max_mhz", "power_limit_w",
                                                   "memory_offset_mhz", "override_lact", "past_suggested_cap", "above_factory_power", "session", NULL }, NULL },
    { BDM_RESET_DEFAULTS, "gpu_reset_defaults", { ID_FIELDS, "override_lact", "session", NULL }, NULL },
    { BDM_SESSION_BEGIN, "tuning_session_begin", { ID_FIELDS, "override_lact", "accept_no_return", "memory_clock_up_only", NULL }, NULL },
    { BDM_SESSION_HEARTBEAT, "tuning_session_heartbeat", { "session", NULL }, "session" },
    { BDM_SESSION_END, "tuning_session_end", { "session", "restore", NULL }, "session" },
    { BDM_BOOT_SET, "set_boot_profile", { ID_FIELDS, "name", "voltage_offset_mv", "sclk_offset_mhz", "mclk_max_mhz", "power_limit_w", NULL }, "name" },
    { BDM_BOOT_CLEAR, "clear_boot_profile", { NULL }, NULL },
    { BDM_BOOT_APPLY, "apply_boot_profile", { NULL }, NULL },
    /* the fan (3.0): no override_lact - SRS never writes the fan while LACT runs or is set to start */
    { BDM_APPLY_FAN_CURVE, "gpu_apply_fan_curve", { ID_FIELDS, "fan_curve", "fan_full_c", "session", NULL }, "fan_curve" },
    { BDM_APPLY_ZERO_RPM, "gpu_apply_zero_rpm", { ID_FIELDS, "zero_rpm", "zero_rpm_stop_c", "session", NULL }, "zero_rpm" },
    { BDM_RESET_FAN, "gpu_reset_fan", { ID_FIELDS, "session", NULL }, NULL },
    /* NVIDIA (3.0): the curve is only read; the clock lock and its removal */
    { BDM_VF_SNAPSHOT, "gpu_vf_snapshot", { "pci", NULL }, NULL },
    { BDM_APPLY_LOCK, "gpu_apply_locked_core_clock", { ID_FIELDS, "core_lock_min_mhz", "core_lock_max_mhz", "override_lact", "session", NULL }, "core_lock_min_mhz" },
    { BDM_RESET_LOCK, "gpu_reset_locked_core_clock", { ID_FIELDS, "override_lact", "session", NULL }, NULL },
    /* 3.2: every CPU core's Curve Optimizer value, read only; no fields (no message ID from the client) */
    { BDM_CPU_CO_READ, "cpu_co_read", { NULL }, NULL },
    /* 4.0 (chain A Task 7): the CPU CO session; "Core N" and a value only - never a message ID or a core mask */
    { BDM_CPU_SESSION_BEGIN, "cpu_co_session_begin", { "co_floor", "ignore_smu_tool", "accept_current", "accept_current_limits", "accept_current_boost", NULL }, NULL },   /* (chain D Task 12 fix round 1, I-3: accept_current_limits; final review M-3: accept_current_boost) */
    { BDM_CPU_SET, "cpu_co_set", { "session", "core", "co", "ignore_smu_tool", NULL }, "session" },
    { BDM_CPU_HEARTBEAT, "cpu_co_heartbeat", { "session", NULL }, "session" },
    { BDM_CPU_SESSION_END, "cpu_co_session_end", { "session", NULL }, "session" },
    /* 4.0 chain C: the CPU hardware reads (burnerd_hwread.c), read only; umc_read names a channel, never an address */
    { BDM_CPU_PM_READ, "cpu_pm_read", { NULL }, NULL },
    { BDM_MSR_READ, "msr_read", { "msr", NULL }, NULL },
    { BDM_UMC_READ, "umc_read", { "channel", NULL }, "channel" },
    { BDM_EC_READ, "ec_read", { NULL }, NULL },
    { BDM_NVME_PS_READ, "nvme_ps_read", { NULL }, NULL },   /* 4.2.2: no fields - never a controller, a path or an opcode */
    /* 4.0 (chain D Task 6): the same CPU session's limits (Task 11) and boost / EPP / highest clock; words and numbers only */
    { BDM_CPU_LIMITS_SET, "cpu_limits_set", { "session", "ppt_w", "tdc_a", "edc_a", "tctl_c", "ignore_smu_tool", NULL }, "session" },
    { BDM_CPU_BOOST_SET, "cpu_boost_set", { "session", "boost", "epp", "max_mhz", "core", "ignore_pstate_tool", NULL }, "session" },
};
_Static_assert(BDM_CPU_LIMITS_SET > BDM_CPU_SESSION_END + 8, "chain D's CPU tuning methods are numbered after A's (and C's) methods");

/* "0x1002": 0x and exactly four hex digits, as gpu_capabilities gives the ids */
static int pci_id(const char *s, unsigned *v)
{
    unsigned x = 0;
    int i;
    if (s[0] != '0' || (s[1] != 'x' && s[1] != 'X') || strlen(s) != 6) return 0;
    for (i = 2; i < 6; i++) {
        int h = hexval((unsigned char)s[i]);
        if (h < 0) return 0;
        x = x * 16 + (unsigned)h;
    }
    *v = x;
    return 1;
}

/* a plain whole number within lo .. hi */
static int int_field(const bd_field *x, long lo, long hi, int *out)
{
    char *e;
    long v;
    if (x->type != JV_NUM || !x->whole) return 0;
    if ((x->str[0] == '-' && x->str[1] == '0' && x->str[2]) || (x->str[0] == '0' && x->str[1])) return 0;   /* -0x, 0x: not JSON anyway */
    v = strtol(x->str, &e, 10);
    if (*e || v < lo || v > hi) return 0;
    *out = (int)v;
    return 1;
}

const char *bd_method_name(int method)
{
    size_t i;
    for (i = 0; i < sizeof methods / sizeof methods[0]; i++) if (methods[i].id == method) return methods[i].name;
    return "";
}

#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); return -1; } while (0)

int bd_parse(const char *line, size_t len, bd_request *rq, char *err, size_t errn)
{
    bd_field f[BD_MAX_FIELDS];
    bd_cur c;
    int nf = 0, i, m = -1, r;
    size_t k;
    char w[64];
    memset(rq, 0, sizeof *rq);
    if (errn) err[0] = 0;
    if (!line || len > BD_MAX_LINE) FAIL("the request line is longer than %d bytes", BD_MAX_LINE);
    if (memchr(line, 0, len)) FAIL("the request holds a NUL byte");
    c.p = (const unsigned char *)line;
    c.end = c.p + len;
    ws(&c);
    if (c.p >= c.end || *c.p != '{') FAIL("a request must be one JSON object, such as {\"method\":\"status\"}");
    c.p++;
    ws(&c);
    if (c.p < c.end && *c.p == '}') c.p++;
    else for (;;) {
        bd_field *x;
        if (nf >= BD_MAX_FIELDS) FAIL("the request has more than %d fields", BD_MAX_FIELDS);
        x = &f[nf];
        memset(x, 0, sizeof *x);
        if ((r = str(&c, x->key, sizeof x->key)) == -2) FAIL("a field name in the request is too long");
        if (r == -3) FAIL("a field name holds the character U+0000");
        if (r) FAIL("the request is not valid JSON (a field name was expected)");
        for (i = 0; i < nf; i++)
            if (!strcmp(f[i].key, x->key)) { shown(x->key, w, sizeof w); FAIL("the field %s appears twice in the request", w); }
        ws(&c);
        if (c.p >= c.end || *c.p != ':') FAIL("the request is not valid JSON (':' was expected)");
        c.p++;
        ws(&c);
        if (c.p >= c.end) FAIL("the request is not valid JSON (it ends too early)");
        if (*c.p == '"') {
            x->type = JV_STR;
            if ((r = str(&c, x->str, sizeof x->str)) == -2) { shown(x->key, w, sizeof w); FAIL("the value of %s is too long", w); }
            if (r == -3) FAIL("a value holds the character U+0000");
            if (r) FAIL("the request is not valid JSON (a broken string)");
        } else if (lit(&c, "true")) x->type = JV_TRUE;
        else if (lit(&c, "false")) x->type = JV_FALSE;
        else if (lit(&c, "null")) x->type = JV_NULL;
        else if (*c.p == '{' || *c.p == '[') { shown(x->key, w, sizeof w); FAIL("the field %s holds a list or an object; this service accepts only plain values", w); }
        else {
            const unsigned char *at = c.p;
            if (!num(&c, &x->whole)) FAIL("the request is not valid JSON (a value was expected)");
            x->type = JV_NUM;
            if ((size_t)(c.p - at) >= sizeof x->str) x->whole = 0;   /* 255 digits: not a value any field takes */
            else { memcpy(x->str, at, (size_t)(c.p - at)); x->str[c.p - at] = 0; }
        }
        nf++;
        ws(&c);
        if (c.p < c.end && *c.p == ',') { c.p++; ws(&c); continue; }
        if (c.p < c.end && *c.p == '}') { c.p++; break; }
        FAIL("the request is not valid JSON (',' or '}' was expected)");
    }
    ws(&c);
    if (c.p != c.end) FAIL("there is more after the request object; send one object per line");

    for (i = 0; i < nf; i++) if (!strcmp(f[i].key, "method")) break;
    if (i == nf || f[i].type != JV_STR || !f[i].str[0]) FAIL("request method is required");
    for (k = 0; k < sizeof methods / sizeof methods[0]; k++) if (!strcmp(methods[k].name, f[i].str)) m = (int)k;
    if (m < 0) {
        shown(f[i].str, w, sizeof w);
        FAIL("unknown method: %s (this srs-burnerd knows status, gpu_capabilities, gpu_telemetry, gpu_reset_events, "
             "gpu_apply_voltage_offset, gpu_apply_clock_offsets, gpu_apply_memory_clock, gpu_apply_power_limit, gpu_apply_settings, "
             "gpu_reset_defaults, tuning_session_begin, tuning_session_heartbeat, tuning_session_end, set_boot_profile, "
             "clear_boot_profile, apply_boot_profile, gpu_apply_fan_curve, gpu_apply_zero_rpm, gpu_reset_fan, gpu_vf_snapshot, "
             "gpu_apply_locked_core_clock, gpu_reset_locked_core_clock, cpu_limits_set, cpu_boost_set, cpu_co_read, cpu_pm_read, msr_read, "
             "umc_read, ec_read, nvme_ps_read, cpu_co_session_begin, cpu_co_set, cpu_co_heartbeat and cpu_co_session_end)", w);
    }
    rq->method = methods[m].id;
    rq->fan_full_c = rq->zero_stop_c = BF_NONE;
    for (i = 0; i < nf; i++) {
        const bd_field *x = &f[i];
        int known = 0, j;
        if (!strcmp(x->key, "method")) continue;
        for (j = 0; methods[m].fields[j]; j++) if (!strcmp(methods[m].fields[j], x->key)) known = 1;
        if (!known) { shown(x->key, w, sizeof w); FAIL("unknown request field: %s", w); }
        if (!strcmp(x->key, "pci")) {
            if (x->type != JV_STR || !bc_pci_ok(x->str)) FAIL("the field pci must be a PCI address such as 0000:03:00.0");
            for (j = 0; x->str[j]; j++) rq->pci[j] = (char)(x->str[j] >= 'A' && x->str[j] <= 'F' ? x->str[j] + 32 : x->str[j]);
            rq->pci[j] = 0;
            rq->has_pci = 1;
        } else if (!strcmp(x->key, "wake")) {
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field wake must be true or false");
            rq->wake = x->type == JV_TRUE;
        } else if (!strcmp(x->key, "override_lact") || !strcmp(x->key, "past_suggested_cap") || !strcmp(x->key, "above_factory_power")) {
            int *flag = x->key[0] == 'o' ? &rq->want.override_lact : x->key[0] == 'p' ? &rq->want.past_suggested_cap : &rq->want.above_factory_power;
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field %s must be true or false", x->key);
            *flag = x->type == JV_TRUE;
        } else if (!strcmp(x->key, "accept_no_return")) {
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field accept_no_return must be true or false");
            rq->accept_no_return = x->type == JV_TRUE;
        } else if (!strcmp(x->key, "memory_clock_up_only")) {   /* (3.1.0) */
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field memory_clock_up_only must be true or false");
            rq->mclk_up_only = x->type == JV_TRUE;
        } else if (!strcmp(x->key, "voltage_offset_mv")) {
            if (!int_field(x, -2000, 2000, &rq->want.vo_mv)) FAIL("the field voltage_offset_mv must be a whole number of mV (-2000 .. 2000)");
            rq->want.has_vo = 1;
        } else if (!strcmp(x->key, "sclk_offset_mhz")) {
            if (!int_field(x, -10000, 10000, &rq->want.sclk_off_mhz)) FAIL("the field sclk_offset_mhz must be a whole number of MHz (-10000 .. 10000)");
            rq->want.has_sclk = 1;
        } else if (!strcmp(x->key, "memory_offset_mhz")) {
            if (!int_field(x, -10000, 10000, &rq->want.nvmem_off_mhz)) FAIL("the field memory_offset_mhz must be a whole number of MHz (-10000 .. 10000)");
            rq->want.has_nvmem = 1;
        } else if (!strcmp(x->key, "core_lock_min_mhz") || !strcmp(x->key, "core_lock_max_mhz")) {
            int *dst = x->key[10] == 'm' && x->key[11] == 'i' ? &rq->want.lock_min_mhz : &rq->want.lock_max_mhz;
            if (!int_field(x, 1, 100000, dst)) FAIL("the field %s must be a whole number of MHz (1 .. 100000)", x->key);
            rq->want.has_lock = 1;
        } else if (!strcmp(x->key, "mclk_max_mhz")) {
            if (!int_field(x, 1, 100000, &rq->want.mclk_max_mhz)) FAIL("the field mclk_max_mhz must be a whole number of MHz (1 .. 100000)");
            rq->want.has_mclk = 1;
        } else if (!strcmp(x->key, "session")) {
            if (x->type != JV_STR || strlen(x->str) != BD_TOKEN_LEN || strspn(x->str, "0123456789abcdef") != BD_TOKEN_LEN)
                FAIL("the field session must be the session's name as tuning_session_begin gave it (%d hex digits)", BD_TOKEN_LEN);
            memcpy(rq->session, x->str, BD_TOKEN_LEN + 1);
            rq->has_session = 1;
        } else if (!strcmp(x->key, "restore")) {
            if (x->type != JV_STR || (strcmp(x->str, "start") && strcmp(x->str, "keep")))
                FAIL("the field restore must be \"start\" (put the session's start values back) or \"keep\" (leave the card as it is)");
            rq->restore = !strcmp(x->str, "start") ? BD_RESTORE_START : BD_RESTORE_KEEP;
        } else if (!strcmp(x->key, "since_boot_s")) {
            int v;
            if (!int_field(x, 0, 1000000000, &v)) FAIL("the field since_boot_s must be a whole number of seconds (0 .. 1000000000)");
            rq->since_boot_s = v;
        } else if (!strcmp(x->key, "name")) {
            size_t l = x->type == JV_STR ? strlen(x->str) : 0;
            if (!l || l > BD_BOOT_NAME_MAX || x->str[0] == ' ' || x->str[l - 1] == ' ' ||
                strspn(x->str, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_.+()") != l)
                FAIL("the field name must be 1 to %d of letters, digits, spaces and - _ . + ( ), not starting or ending with a space", BD_BOOT_NAME_MAX);
            memcpy(rq->name, x->str, l + 1);
            rq->has_name = 1;
        } else if (!strcmp(x->key, "fan_curve")) {
            char fw[200];
            if (x->type != JV_STR || bf_parse_points(x->str, rq->fan, BF_MAX_PTS, &rq->fan_n, fw, sizeof fw)) FAIL("the field fan_curve: %s", x->type == JV_STR ? fw : "it must be a text such as \"40:30,55:45,70:70,80:90,85:100\"");
        } else if (!strcmp(x->key, "fan_full_c")) {
            if (!int_field(x, 0, 255, &rq->fan_full_c)) FAIL("the field fan_full_c must be a whole number of C (0 .. 255): the temperature where the curve reaches 100 %%");
        } else if (!strcmp(x->key, "zero_rpm")) {
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field zero_rpm must be true or false");
            rq->has_zero = 1;
            rq->zero_rpm = x->type == JV_TRUE;
        } else if (!strcmp(x->key, "zero_rpm_stop_c")) {
            if (!int_field(x, 0, 255, &rq->zero_stop_c)) FAIL("the field zero_rpm_stop_c must be a whole number of C (0 .. 255)");
        } else if (!strcmp(x->key, "core")) {   /* (4.0) the CPU session: "Core N" */
            if (!int_field(x, 0, 255, &rq->co_core)) FAIL("the field core must be a whole number from 0 to 255 (Core N as cpu_co_read lists it)");
        } else if (!strcmp(x->key, "co")) {
            if (!int_field(x, -50, 50, &rq->co_value)) FAIL("the field co must be a whole number from -50 to 50 (a Curve Optimizer value)");
        } else if (!strcmp(x->key, "co_floor")) {
            if (!int_field(x, -50, 0, &rq->co_floor)) FAIL("the field co_floor must be a whole number from -50 to 0");
            rq->has_co_floor = 1;
        } else if (!strcmp(x->key, "ignore_smu_tool")) {
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field ignore_smu_tool must be true or false");
            rq->ignore_smu_tool = x->type == JV_TRUE;
        } else if (!strcmp(x->key, "accept_current")) {   /* (4.0 Task 8 fix round 1) */
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field accept_current must be true or false");
            rq->accept_current = x->type == JV_TRUE;
        } else if (!strcmp(x->key, "msr")) {   /* 4.0 chain C, task 10: msr_read's MSR - text "0x" + 1 .. 8 hex digits, of the allow-list only */
            size_t l = x->type == JV_STR ? strlen(x->str) : 0;
            unsigned v = 0;
            if (l < 3 || l > 10 || x->str[0] != '0' || x->str[1] != 'x' || strspn(x->str + 2, "0123456789abcdefABCDEF") != l - 2)
                FAIL("the field msr must be one MSR as text: 0x and 1 to 8 hex digits, such as \"0xC0010015\"");
            for (j = 2; x->str[j]; j++) v = v << 4 | (unsigned)hexval((unsigned char)x->str[j]);
            if (!chr_msr_allowed(v))   /* ruling C1-3: the named list only; RAPL, kernel and physical addresses never */
                FAIL("the field msr: 0x%08X is not an MSR SRS reads (SRS reads only its own list of named MSRs: never one that holds an address, never RAPL)", v);
            rq->msr = v;
            rq->has_msr = 1;
        } else if (!strcmp(x->key, "channel")) {   /* 4.0 chain C: umc_read's memory channel, a number only (never an address) */
            if (!int_field(x, 0, BD_UMC_MAX_CHANNEL, &rq->channel)) FAIL("the field channel must be a whole number, a memory channel (0 .. %d)", BD_UMC_MAX_CHANNEL);
            rq->has_channel = 1;
        } else if (!strcmp(x->key, "power_limit_w")) {
            if (!int_field(x, 1, 100000, &rq->want.power_w)) FAIL("the field power_limit_w must be a whole number of watts (1 .. 100000)");
            rq->want.has_power = 1;
        } else if (!strcmp(x->key, "ppt_w") || !strcmp(x->key, "tdc_a") || !strcmp(x->key, "edc_a") || !strcmp(x->key, "tctl_c")) {   /* (4.0 chain D Task 6) */
            static const int lo[CS_LIM_N] = { 1, 1, 1, 30 }, hi[CS_LIM_N] = { 5000, 2000, 2000, 115 };
            int li = x->key[0] == 'p' ? CS_LIM_PPT : x->key[0] == 'e' ? CS_LIM_EDC : x->key[1] == 'd' ? CS_LIM_TDC : CS_LIM_TCTL;
            if (!int_field(x, lo[li], hi[li], &rq->lim[li])) FAIL("the field %s must be a whole number from %d to %d", x->key, lo[li], hi[li]);
            rq->has_lim[li] = 1;
        } else if (!strcmp(x->key, "boost")) {
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field boost must be true or false");
            rq->has_boost = 1;
            rq->boost = x->type == JV_TRUE;
        } else if (!strcmp(x->key, "epp")) {
            if (x->type != JV_STR || !cpw_ps_epp_word_ok(x->str))
                FAIL("the field epp must be an EPP word: 1 to %d lower-case letters and _ (such as \"balance_performance\")", CPW_EPP_MAX - 1);
            snprintf(rq->epp, sizeof rq->epp, "%s", x->str);
        } else if (!strcmp(x->key, "max_mhz")) {
            if (!int_field(x, 100, 10000, &rq->max_mhz)) FAIL("the field max_mhz must be a whole number of MHz (100 .. 10000)");
            rq->has_max = 1;
        } else if (!strcmp(x->key, "ignore_pstate_tool")) {
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field ignore_pstate_tool must be true or false");
            rq->ignore_pstate_tool = x->type == JV_TRUE;
        } else if (!strcmp(x->key, "accept_current_limits")) {   /* (4.0 chain D Task 12 fix round 1, I-3) begin only: the limits' own answer */
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field accept_current_limits must be true or false");
            rq->accept_current_limits = x->type == JV_TRUE;
        } else if (!strcmp(x->key, "accept_current_boost")) {   /* (4.0 chain D final review M-3) begin only: the boost record's own answer */
            if (x->type != JV_TRUE && x->type != JV_FALSE) FAIL("the field accept_current_boost must be true or false");
            rq->accept_current_boost = x->type == JV_TRUE;
        } else {   /* the four ids */
            unsigned *id = !strcmp(x->key, "vendor_id") ? &rq->vendor_id : !strcmp(x->key, "device_id") ? &rq->device_id :
                           !strcmp(x->key, "subsystem_vendor_id") ? &rq->sub_vendor : &rq->sub_device;
            if (x->type != JV_STR || !pci_id(x->str, id)) FAIL("the field %s must be a PCI id such as \"0x1002\"", x->key);
        }
    }
    if (BDM_IS_WRITE(rq->method) || BDM_IS_FAN(rq->method) || rq->method == BDM_SESSION_BEGIN || rq->method == BDM_BOOT_SET) {
        static const char *const ids[] = { "pci", "vendor_id", "device_id", "subsystem_vendor_id", "subsystem_device_id" };
        size_t q;
        for (q = 0; q < sizeof ids / sizeof ids[0]; q++) {
            for (i = 0; i < nf; i++) if (!strcmp(f[i].key, ids[q])) break;
            if (i == nf) FAIL("the field %s is required: a change names its card by PCI address and all four PCI ids (as gpu_capabilities gives them)", ids[q]);
        }
        if (methods[m].needs) {
            for (i = 0; i < nf; i++) if (!strcmp(f[i].key, methods[m].needs)) break;
            if (i == nf) FAIL("the field %s is required", methods[m].needs);
        }
        if ((rq->method == BDM_APPLY_SETTINGS || rq->method == BDM_BOOT_SET) && !rq->want.has_vo && !rq->want.has_sclk && !rq->want.has_mclk &&
            !rq->want.has_power && !rq->want.has_nvmem)
            FAIL("%s needs at least one of voltage_offset_mv, sclk_offset_mhz, mclk_max_mhz, power_limit_w%s", methods[m].name,
                 rq->method == BDM_APPLY_SETTINGS ? ", memory_offset_mhz" : "");
        if (rq->method == BDM_APPLY_CLOCK && !rq->want.has_sclk && !rq->want.has_nvmem)
            FAIL("gpu_apply_clock_offsets needs sclk_offset_mhz (the core clock offset) or memory_offset_mhz (NVIDIA: the memory clock offset)");
        if (rq->method == BDM_APPLY_LOCK) {
            for (i = 0; i < nf; i++) if (!strcmp(f[i].key, "core_lock_max_mhz")) break;
            if (i == nf) FAIL("the field core_lock_max_mhz is required");
        }
        rq->want.unlock = rq->method == BDM_RESET_LOCK;
        rq->want.reset = rq->method == BDM_RESET_DEFAULTS;   /* a change never wakes a sleeping card: it is refused */
        if (rq->method == BDM_APPLY_FAN_CURVE && rq->fan_full_c == BF_NONE)
            FAIL("the field fan_full_c is required: the temperature where the curve reaches full speed, as the user typed it to confirm the curve");
    }
    if (rq->method == BDM_VF_SNAPSHOT && !rq->has_pci) FAIL("the field pci is required: gpu_vf_snapshot reads one card's curve");
    if (rq->method == BDM_UMC_READ && !rq->has_channel) FAIL("the field channel is required: umc_read reads one memory channel (0, 1, ...), never an address");
    if (rq->method == BDM_SESSION_END && !rq->restore) FAIL("the field restore is required: \"start\" or \"keep\"");
    if (BDM_IS_SESSION(rq->method) && rq->method != BDM_SESSION_BEGIN && !rq->has_session) FAIL("the field session is required");
    if (BDM_IS_CPU(rq->method) && rq->method != BDM_CPU_SESSION_BEGIN && !rq->has_session) FAIL("the field session is required");
    if (rq->method == BDM_CPU_SET) {   /* both, by name: a missing one is never read as 0 */
        static const char *const need[] = { "core", "co" };
        size_t q;
        for (q = 0; q < 2; q++) {
            for (i = 0; i < nf; i++) if (!strcmp(f[i].key, need[q])) break;
            if (i == nf) FAIL("the field %s is required", need[q]);
        }
    }
    if (BDM_IS_CPU_TUNE(rq->method)) {   /* (4.0 chain D Task 6) */
        if (!rq->has_session) FAIL("the field session is required");
        for (i = 0; i < nf; i++) if (!strcmp(f[i].key, "core")) rq->has_core = 1;
        if (rq->method == BDM_CPU_BOOST_SET && rq->has_core && !rq->has_max) FAIL("the field core goes with max_mhz (the highest clock of that core)");
        if (rq->method == BDM_CPU_BOOST_SET && !rq->has_boost && !rq->epp[0] && !rq->has_max) FAIL("cpu_boost_set needs at least one of boost, epp and max_mhz");
        if (rq->method == BDM_CPU_LIMITS_SET && !rq->has_lim[CS_LIM_PPT] && !rq->has_lim[CS_LIM_TDC] && !rq->has_lim[CS_LIM_EDC] && !rq->has_lim[CS_LIM_TCTL])
            FAIL("cpu_limits_set needs at least one of ppt_w, tdc_a, edc_a and tctl_c");
    }
    return 0;
}

/* ------------------------------------------------------------------ the settings file (moved from srs_burnerd.c so the fuzz target reaches it) */
/* the settings file: "allowed_uids = 1000, 1001" and, once accepted, "agreement = V". *agreement = V or 0 */
int bd_parse_settings(char *buf, unsigned *uids, int max, int *agreement, const char *file, char *why, size_t n)
{
    char *line, *save = NULL;
    int count = 0, seen_uids = 0;
    *agreement = 0;
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *p = line, *e, *v;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#') continue;
        e = p + strcspn(p, " \t=");
        v = e + strspn(e, " \t");
        if (*v == '=' && (size_t)(e - p) == 9 && !strncmp(p, "agreement", 9)) {
            unsigned long a;
            char *ae;
            v++;
            v += strspn(v, " \t");
            errno = 0;
            a = strtoul(v, &ae, 10);
            ae += strspn(ae, " \t");
            if (*agreement || errno || ae == v || *v < '1' || *v > '9' || (*ae && *ae != '#') || a > 1000000UL) {
                snprintf(why, n, "the line agreement in %s must appear once and be a version number", file);
                return -1;
            }
            *agreement = (int)a;
            continue;
        }
        if (*v != '=' || (size_t)(e - p) != 12 || strncmp(p, "allowed_uids", 12) || seen_uids++) {
            snprintf(why, n, "the settings file %s has a line srs-burnerd does not know", file);
            return -1;
        }
        for (v++; ; ) {
            unsigned long long u;
            v += strspn(v, " \t,");
            if (!*v || *v == '#') break;
            if (*v < '0' || *v > '9') { snprintf(why, n, "allowed_uids in %s must be user numbers", file); return -1; }
            errno = 0;
            /* RTM review L88: every user id up to 4294967294 (as the session and start-up records read them; --setup
               writes any uid_t, and a directory service may hand out ids at or above 2^31); 4294967295 is (uid_t)-1 */
            u = strtoull(v, &e, 10);
            if (errno || u > 4294967294ULL || (*e && *e != ',' && *e != ' ' && *e != '\t' && *e != '#')) {
                snprintf(why, n, "allowed_uids in %s must be user numbers", file);
                return -1;
            }
            if (count >= max) { snprintf(why, n, "allowed_uids in %s lists more than %d users", file, max); return -1; }
            uids[count++] = (unsigned)u;
            v = e;
        }
    }
    if (!count) snprintf(why, n, "srs-burnerd is not set up for any user (the list of allowed users is empty)");
    return count;
}

/* ------------------------------------------------------------------ the CPU file (3.3, Task 6) */
/* one whole number: an optional sign, digits, blanks around it (and a CR before the newline, as the limits file's reader takes) */
static int cpu_whole(const char *s, long *v)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s || (*s != '-' && *s != '+' && (*s < '0' || *s > '9'))) return 0;
    errno = 0;
    *v = strtol(s, &e, 10);
    if (errno || e == s || (e == s + 1 && (*s == '-' || *s == '+'))) return 0;
    while (*e == ' ' || *e == '\t' || *e == '\r') e++;
    return !*e;
}

int bd_parse_cpu_conf(char *buf, int *agreement, int *floor, int *floor_set, const char *file, char *why, size_t n)
{
    static const char *const reserved[] = { "cpu_ppt_max", "cpu_tdc_max", "cpu_edc_max", "cpu_tctl_max" };   /* chain D's (contract section 10) */
    char *line, *save = NULL;
    int seen_res[4] = { 0, 0, 0, 0 }, seen_agr = 0;
    *agreement = 0;
    *floor = BP_CPU_FLOOR_DEFAULT;
    *floor_set = 0;
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *p = line, *e, *v;
        long x;
        size_t kl, i;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#' || (*p == '\r' && !p[1])) continue;
        e = p + strcspn(p, " \t=");
        kl = (size_t)(e - p);
        v = e + strspn(e, " \t");
        if (*v != '=') { snprintf(why, n, "a line of %s is not \"name = value\"", file); return -1; }
        v++;
        if (kl == 13 && !strncmp(p, "cpu_agreement", 13)) {
            if (seen_agr++ || !cpu_whole(v, &x) || x < 1 || x > 1000000) {
                snprintf(why, n, "cpu_agreement in %s must appear once and be a version number", file);
                return -1;
            }
            *agreement = (int)x;
            continue;
        }
        if (kl == 12 && !strncmp(p, "cpu_co_floor", 12)) {
            if (*floor_set || !cpu_whole(v, &x) || x > 0 || x < BP_CPU_FLOOR_LOWEST) {
                snprintf(why, n, "cpu_co_floor in %s must appear once and be a whole number from %d to 0", file, BP_CPU_FLOOR_LOWEST);
                return -1;
            }
            *floor = (int)x;
            *floor_set = 1;
            continue;
        }
        for (i = 0; i < 4; i++)
            if (kl == strlen(reserved[i]) && !strncmp(p, reserved[i], kl)) break;
        if (i < 4) {
            if (seen_res[i]++ || !cpu_whole(v, &x)) {
                snprintf(why, n, "%s in %s must appear once and be a whole number", reserved[i], file);
                return -1;
            }
            continue;
        }
        snprintf(why, n, "%s has a name srs-burnerd does not know (%.*s)", file, (int)(kl < 40 ? kl : 40), p);
        return -1;
    }
    *why = 0;
    return 0;
}

int bd_cpu_agreement_ok(int accepted, int need, char *why, size_t n)
{
    if (accepted == need) { if (n) why[0] = 0; return 1; }
    if (accepted <= 0) snprintf(why, n, "the CPU agreement is not accepted");
    else snprintf(why, n, "not accepted (version %d; this build needs %d)", accepted, need);
    return 0;
}

int bd_cpu_conf_edit(const char *in, size_t inlen, const char *key, const char *value, char *out, size_t outn)
{
    size_t kl = strlen(key), o = 0, i = 0;
    int done = 0;
#define PUT(p, l) do { if (o + (l) > outn) return -1; memcpy(out + o, (p), (l)); o += (l); } while (0)
    while (i < inlen) {
        const char *nl = memchr(in + i, '\n', inlen - i);
        size_t ll = nl ? (size_t)(nl - (in + i)) + 1 : inlen - i, b = 0;
        const char *ln = in + i;
        while (b < ll && (ln[b] == ' ' || ln[b] == '\t')) b++;
        if (b + kl <= ll && !memcmp(ln + b, key, kl) && (b + kl == ll || ln[b + kl] == ' ' || ln[b + kl] == '\t' || ln[b + kl] == '=' || ln[b + kl] == '\n' || ln[b + kl] == '\r')) {
            if (value && !done) {
                char t[120];
                int tl = snprintf(t, sizeof t, "%s = %s\n", key, value);
                if (tl < 0 || (size_t)tl >= sizeof t) return -1;
                PUT(t, (size_t)tl);
            }
            done = 1;   /* (a repeated line goes too: the file with two of them was not trusted anyway) */
        } else PUT(ln, ll);
        i += ll;
    }
    if (value && !done) {
        char t[120];
        int tl = snprintf(t, sizeof t, "%s = %s\n", key, value);
        if (tl < 0 || (size_t)tl >= sizeof t) return -1;
        if (o && out[o - 1] != '\n') PUT("\n", 1);
        PUT(t, (size_t)tl);
    }
#undef PUT
    return (int)o;
}

/* ------------------------------------------------------------------ chain D (4.0 CPU writes, Task 5): the four PBO limit keys of cpu.conf */
/* (the codename of the one CPU the limit messages are confirmed for: desktop Raphael, cpu_smu_msgs.c; the range check of every
   limit value read from the file is cs_lim_arg's - the same one the write path uses - then the floor in code) */
#define BD_LIM_CODENAME 20
static const char *const lim_keys[CS_LIM_N] = { "cpu_ppt_max", "cpu_tdc_max", "cpu_edc_max", "cpu_tctl_max" };
static const char *const lim_names[CS_LIM_N] = { "cpu-ppt-max", "cpu-tdc-max", "cpu-edc-max", "cpu-tctl-max" };
static const char *const lim_units[CS_LIM_N] = { "W", "A", "A", "C" };

/* no default for Tctl: no line = the CPU's fused maximum, read when a CPU session begins (0 here) */
int bd_lim_default(int which)
{
    static const int d[CS_LIM_N] = { BD_LIM_DEFAULT_PPT, BD_LIM_DEFAULT_TDC, BD_LIM_DEFAULT_EDC, 0 };
    return which >= 0 && which < CS_LIM_N ? d[which] : 0;
}

int bd_lim_floor(int which)
{
    static const int f[CS_LIM_N] = { BD_LIM_FLOOR_PPT, BD_LIM_FLOOR_TDC, BD_LIM_FLOOR_EDC, BD_LIM_FLOOR_TCTL };
    return which >= 0 && which < CS_LIM_N ? f[which] : 0;
}

const char *bd_lim_key(int which) { return which >= 0 && which < CS_LIM_N ? lim_keys[which] : NULL; }
const char *bd_lim_name(int which) { return which >= 0 && which < CS_LIM_N ? lim_names[which] : NULL; }

void bd_cpu_conf_unsplit(char *buf, size_t got)
{
    size_t i;
    for (i = 0; i < got; i++) if (!buf[i]) buf[i] = '\n';
}

int bd_parse_cpu_conf_lim(const char *buf, bd_cpu_lim *l, const char *file, char *why, size_t n)
{
    const char *p = buf;
    int i;
    for (i = 0; i < CS_LIM_N; i++) { l->lim_max[i] = bd_lim_default(i); l->lim_set[i] = 0; }
    while (*p) {
        const char *ln = p, *e, *v;
        size_t ll = strcspn(p, "\n"), kl;
        char val[64];
        long x;
        unsigned arg;
        p += ll + (p[ll] ? 1 : 0);
        while (ll && (*ln == ' ' || *ln == '\t')) { ln++; ll--; }
        if (!ll || *ln == '#' || (*ln == '\r' && ll == 1)) continue;
        e = ln + strcspn(ln, " \t=\n");
        kl = (size_t)(e - ln);
        for (i = 0; i < CS_LIM_N; i++)
            if (kl == strlen(lim_keys[i]) && !strncmp(ln, lim_keys[i], kl)) break;
        if (i == CS_LIM_N) continue;   /* A's keys (and A's parser has refused every unknown one) */
        v = e + strspn(e, " \t");
        if (v >= ln + ll || *v != '=') { snprintf(why, n, "%s in %s must be \"name = value\"", lim_keys[i], file); return -1; }
        v++;
        if ((size_t)(ln + ll - v) >= sizeof val) { snprintf(why, n, "%s in %s is not a number", lim_keys[i], file); return -1; }
        memcpy(val, v, (size_t)(ln + ll - v));
        val[ln + ll - v] = 0;
        {   /* digits only: no sign, no leading 0 (blanks around the number are as A's parser takes them) */
            const char *d = val + strspn(val, " \t");
            if (l->lim_set[i] || *d < '1' || *d > '9' || !cpu_whole(val, &x)) {
                snprintf(why, n, "%s in %s must appear once and be a whole number (digits only, no sign, no leading 0)", lim_keys[i], file);
                return -1;
            }
        }
        if (x < 10 || x > (i == CS_LIM_TCTL ? BD_LIM_TCTL_PARSE_MAX : BD_LIM_PARSE_MAX) || cs_lim_arg(BD_LIM_CODENAME, i, (int)x, &arg)) {
            snprintf(why, n, "%s in %s must be a whole number from 10 to %d (%s)", lim_keys[i], file, i == CS_LIM_TCTL ? BD_LIM_TCTL_PARSE_MAX : BD_LIM_PARSE_MAX, lim_units[i]);
            return -1;
        }
        if (x < bd_lim_floor(i)) {
            snprintf(why, n, "%s in %s is %ld %s: below the lowest SRS writes (lowest %d %s)", lim_keys[i], file, x, lim_units[i], bd_lim_floor(i), lim_units[i]);
            return -1;
        }
        l->lim_max[i] = (int)x;
        l->lim_set[i] = 1;
    }
    *why = 0;
    return 0;
}
