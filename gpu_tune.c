/* gpu_tune.c - GPU Tuning (SRS Burner), the window's and command line's side, which never writes (see gpu_tune.h): the card's settings from /sys (through
 * burner_card.c), SRS's GPU service srs-burnerd through its socket (two read requests, nothing else), LACT's state and
 * saved values, and the text / JSON of "sysreport-search gpu-tune status" and the GPU Tuning tab.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "gpu_tune.h"
#include "bench.h"
#include "burner_card.h"
#include "burner_plan.h"
#include "srs.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define BD_SOCKET "/run/srs-burnerd.sock"
#define BD_WAIT_MS 800               /* the longest SRS waits for one answer of the service */
#define BD_REPLY_MAX (256 * 1024)

/* ------------------------------------------------------------------ files */
static const char *t_root(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    return r && r[0] == '/' && strlen(r) < 200 ? r : "";
}

static char *t_path(char *out, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static char *t_path(char *out, size_t n, const char *fmt, ...)
{
    va_list ap;
    size_t l;
    snprintf(out, n, "%s", t_root());
    l = strlen(out);
    va_start(ap, fmt);
    vsnprintf(out + l, n > l ? n - l : 0, fmt, ap);
    va_end(ap);
    return out;
}

/* a small file, whole (malloc), NUL-terminated; NULL = missing or unreadable (*err = errno) */
static char *t_slurp(const char *path, size_t max, size_t *len, int *err)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY);
    char *b;
    size_t n = 0;
    ssize_t r;
    if (err) *err = 0;
    if (fd < 0) { if (err) *err = errno; return NULL; }
    if (!(b = malloc(max + 1))) { close(fd); return NULL; }
    while (n < max && (r = read(fd, b + n, max - n)) > 0) n += (size_t)r;
    close(fd);
    b[n] = 0;
    if (len) *len = n;
    return b;
}

/* a decimal number, read the same way in every locale (GTK sets the user's, where strtod may want a comma).
   Returns the end of the number, or s when there is none */
static const char *t_num(const char *s, double *out)
{
    const char *p = s;
    double v = 0, scale = 0.1;
    int neg = 0, digits = 0;
    if (*p == '-') { neg = 1; p++; } else if (*p == '+') p++;
    for (; isdigit((unsigned char)*p); p++, digits++) v = v * 10 + (*p - '0');
    if (*p == '.') for (p++; isdigit((unsigned char)*p); p++, digits++, scale /= 10) v += (*p - '0') * scale;
    if (!digits) return s;
    if (*p == 'e' || *p == 'E') {   /* an exponent: rare in these answers, read it anyway */
        const char *q = p + 1;
        int en = 0, ex = 0;
        if (*q == '-') { en = 1; q++; } else if (*q == '+') q++;
        if (isdigit((unsigned char)*q)) {
            for (; isdigit((unsigned char)*q) && ex < 400; q++) ex = ex * 10 + (*q - '0');
            while (ex-- > 0) v = en ? v / 10 : v * 10;
            p = q;
        }
    }
    *out = neg ? -v : v;
    return p;
}

/* ------------------------------------------------------------------ a small JSON reader (the service's answers) */
static const char *js_ws(const char *p) { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++; return p; }

static const char *js_skip_str(const char *p)
{
    if (*p != '"') return NULL;
    for (p++; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++;
    return *p == '"' ? p + 1 : NULL;
}

/* the end of one value; NULL = broken JSON */
static const char *js_skip(const char *p, int depth)
{
    p = js_ws(p);
    if (depth > 40) return NULL;
    if (*p == '"') return js_skip_str(p);
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        int obj = *p == '{';
        p = js_ws(p + 1);
        if (*p == close) return p + 1;
        for (;;) {
            if (obj) {
                if (!(p = js_skip_str(js_ws(p)))) return NULL;
                p = js_ws(p);
                if (*p != ':') return NULL;
                p++;
            }
            if (!(p = js_skip(p, depth + 1))) return NULL;
            p = js_ws(p);
            if (*p == ',') { p++; continue; }
            return *p == close ? p + 1 : NULL;
        }
    }
    if (!*p) return NULL;
    while (*p && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p)) p++;   /* number, true, false, null */
    return p;
}

/* the value of a key of the object at v; NULL = not an object or no such key */
static const char *js_key(const char *v, const char *key)
{
    size_t kl = strlen(key);
    if (!v) return NULL;
    v = js_ws(v);
    if (*v != '{') return NULL;
    v = js_ws(v + 1);
    while (*v == '"') {
        const char *ke = js_skip_str(v), *val;
        int hit;
        if (!ke) return NULL;
        hit = (size_t)(ke - v - 2) == kl && !strncmp(v + 1, key, kl);
        val = js_ws(ke);
        if (*val != ':') return NULL;
        val = js_ws(val + 1);
        if (hit) return val;
        if (!(v = js_skip(val, 0))) return NULL;
        v = js_ws(v);
        if (*v == ',') v = js_ws(v + 1);
    }
    return NULL;
}

static const char *js_at(const char *v, int i)   /* element i of the array at v */
{
    if (!v) return NULL;
    v = js_ws(v);
    if (*v != '[') return NULL;
    v = js_ws(v + 1);
    while (*v && *v != ']') {
        if (i-- == 0) return v;
        if (!(v = js_skip(v, 0))) return NULL;
        v = js_ws(v);
        if (*v == ',') v = js_ws(v + 1);
    }
    return NULL;
}

static int js_num(const char *v, int *out)   /* a number, rounded; GTN_NONE for null or anything else */
{
    const char *e;
    double d = 0;
    *out = GTN_NONE;
    if (!v) return 0;
    v = js_ws(v);
    if (*v != '-' && !isdigit((unsigned char)*v)) return 0;
    e = t_num(v, &d);
    if (e == v || d > 1e9 || d < -1e9) return 0;
    *out = (int)(d < 0 ? d - 0.5 : d + 0.5);
    return 1;
}

static int js_text(const char *v, char *out, size_t n)   /* a string value, simple escapes undone */
{
    size_t o = 0;
    out[0] = 0;
    if (!v) return 0;
    v = js_ws(v);
    if (*v != '"') return 0;
    for (v++; *v && *v != '"' && o + 1 < n; v++) {
        if (*v == '\\' && v[1]) {
            v++;
            if (*v == 'n' || *v == 't' || *v == 'r') out[o++] = ' ';
            else if (*v == 'u') { out[o++] = '?'; if (strlen(v) >= 5) v += 4; }
            else out[o++] = *v;
        } else if ((unsigned char)*v >= 0x20) out[o++] = *v;
    }
    out[o] = 0;
    return 1;
}

static int js_true(const char *v) { return v && !strncmp(js_ws(v), "true", 4); }

/* is word one of the strings of the array at v */
static int js_has(const char *v, const char *word)
{
    int i;
    const char *e;
    char s[64];
    for (i = 0; (e = js_at(v, i)); i++) if (js_text(e, s, sizeof s) && !strcmp(s, word)) return 1;
    return 0;
}

/* ------------------------------------------------------------------ srs-burnerd's socket: two read requests, no more */
enum { BDQ_STATUS, BDQ_CAPABILITIES };

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Ask the service one of its two read questions. The request text is built HERE and only here: this function cannot
   send anything else, and nothing else in SRS's window or command line opens the socket.
   0 = an answer line is in *reply (malloc); -1 no socket; -2 nobody answers the connection; -3 no answer in time */
static int bd_ask(const char *sock, int question, int wake, char **reply)
{
    struct sockaddr_un a;
    struct stat st;
    struct pollfd pf;
    char req[80], *buf;
    size_t len = 0, want;
    long long end;
    int fd, n;
    *reply = NULL;
    if (question == BDQ_STATUS) snprintf(req, sizeof req, "{\"method\":\"status\"}\n");
    else if (question == BDQ_CAPABILITIES) snprintf(req, sizeof req, "{\"method\":\"gpu_capabilities\"%s}\n", wake ? ",\"wake\":true" : "");
    else return -3;
    if (strlen(sock) >= sizeof a.sun_path) return -1;
    if (stat(sock, &st) || !S_ISSOCK(st.st_mode)) return -1;
    if ((fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0)) < 0) return -2;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%s", sock);
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) { close(fd); return -2; }
    end = now_ms() + BD_WAIT_MS;
    want = strlen(req);
    pf.fd = fd;
    while (len < want) {   /* MSG_NOSIGNAL: a service that answers "not allowed" and hangs up must not kill SRS */
        ssize_t w = send(fd, req + len, want - len, MSG_NOSIGNAL);
        if (w > 0) { len += (size_t)w; continue; }
        if (w < 0 && errno == EPIPE) break;   /* it may have answered before hanging up: read what is there */
        if (w < 0 && errno != EAGAIN && errno != EINTR) { close(fd); return -3; }
        pf.events = POLLOUT;
        if ((n = (int)(end - now_ms())) <= 0 || poll(&pf, 1, n) <= 0) { close(fd); return -3; }
    }
    if (!(buf = malloc(BD_REPLY_MAX + 1))) { close(fd); return -3; }
    len = 0;
    for (;;) {
        ssize_t r = recv(fd, buf + len, BD_REPLY_MAX - len, 0);
        if (r > 0) {
            len += (size_t)r;
            if (memchr(buf, '\n', len) || len >= BD_REPLY_MAX) break;
            continue;
        }
        if (r == 0) break;
        if (errno != EAGAIN && errno != EINTR) break;
        pf.events = POLLIN;
        if ((n = (int)(end - now_ms())) <= 0 || poll(&pf, 1, n) <= 0) break;
    }
    close(fd);
    buf[len] = 0;
    if (!memchr(buf, '\n', len)) { free(buf); return -3; }   /* no whole line: too slow, too long or cut off */
    buf[strcspn(buf, "\n")] = 0;
    *reply = buf;
    return 0;
}

/* the abilities that changing settings will need, which this version's service does not have yet (design 2.10) */
static const struct { const char *cap, *words; } svc_needs[] = {
    { "amd-tuning-v1", "changing AMD settings" },
    { "amd-lact-gate-v1", "the LACT check inside the service" },
    { "amd-sclk-ceiling-v1", "a clock ceiling" },
    { "gpu-reset-events-v1", "the reset watch" },
    { "tuning-session-v1", "tuning sessions with automatic return" },
};

/* where the packages put the service's program (make install-system: SYSPREFIX/lib/srs) */
static void svc_find_program(gtune_svc *s)
{
    static const char *const where[] = { "/usr/lib/srs/srs-burnerd", "/usr/local/lib/srs/srs-burnerd" };
    char p[300];
    size_t k;
    for (k = 0; k < sizeof where / sizeof where[0]; k++)
        if (!access(t_path(p, sizeof p, "%s", where[k]), X_OK)) { s->installed = 1; snprintf(s->program, sizeof s->program, "%s", where[k]); return; }
    snprintf(s->program, sizeof s->program, "%s", where[0]);   /* named in the set-up command all the same */
}

static void svc_read(gtune_status *st, int wake)
{
    static long long quiet_until;   /* after an answer that did not come: leave the service alone for a while */
    gtune_svc *sv = &st->svc;
    /* another socket only for SRS's tests (SRS_TESTING=1), like srs-burnerd's own test switches */
    const char *testing = getenv("SRS_TESTING"), *env = testing && !strcmp(testing, "1") ? getenv("SRS_BURNERD_SOCKET") : NULL;
    const char *res, *caps, *gpus, *e;
    char *line = NULL, err[300], svc_name[32];
    size_t k;
    int rc, i;
    svc_find_program(sv);
    sv->proto_major = sv->proto_minor = GTN_NONE;
    /* a test must name its own socket; the real one is never used from a test. A test is: a made-up /sys, the
       private session bus of the GUI tests (tests/private-bus.sh), or the all-items column dump */
    if (!(env && *env) && (t_root()[0] || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP"))) {
        sv->state = GSD_UNCHECKED;
        snprintf(sv->msg, sizeof sv->msg, "test mode: no socket named (SRS_TESTING=1 with SRS_BURNERD_SOCKET), the real service is not asked");
        return;
    }
    snprintf(sv->socket, sizeof sv->socket, "%s", env && *env ? env : BD_SOCKET);
    if (quiet_until && now_ms() < quiet_until) {
        sv->state = GSD_BAD;
        snprintf(sv->msg, sizeof sv->msg, "SRS's GPU service did not answer a moment ago; SRS asks again in half a minute");
        return;
    }
    rc = bd_ask(sv->socket, BDQ_STATUS, 0, &line);
    if (rc == -1) { sv->state = GSD_ABSENT; return; }
    if (rc == -2) { sv->state = GSD_DOWN; return; }
    if (rc) {
        sv->state = GSD_BAD;
        quiet_until = now_ms() + 30000;
        snprintf(sv->msg, sizeof sv->msg, "SRS's GPU service did not answer within %.1f s", BD_WAIT_MS / 1000.0);
        return;
    }
    if (!js_true(js_key(line, "ok"))) {
        js_text(js_key(line, "error"), err, sizeof err);
        js_text(js_key(line, "code"), sv->code, sizeof sv->code);
        sv->state = !strcmp(sv->code, "not-allowed") || !strcmp(sv->code, "not-set-up") || !strcmp(sv->code, "bad-settings") ? GSD_DENIED : GSD_BAD;
        snprintf(sv->msg, sizeof sv->msg, "%s", err[0] ? err : "an answer SRS does not understand");
        free(line);
        return;
    }
    res = js_key(line, "result");
    js_text(js_key(res, "service"), svc_name, sizeof svc_name);
    js_text(js_key(res, "version"), sv->version, sizeof sv->version);
    js_text(js_key(res, "build"), sv->build, sizeof sv->build);
    js_text(js_key(res, "mode"), sv->mode, sizeof sv->mode);
    {
        const char *wl = js_key(res, "writes_locked");
        js_text(js_key(wl, "code"), sv->locked_code, sizeof sv->locked_code);
        js_text(js_key(wl, "why"), sv->locked, sizeof sv->locked);
    }
    js_num(js_key(res, "protocol_major"), &sv->proto_major);
    js_num(js_key(res, "protocol_minor"), &sv->proto_minor);
    sv->test_build = js_true(js_key(res, "test_build"));
    caps = js_key(res, "capabilities");
    for (k = 0; k < sizeof svc_needs / sizeof svc_needs[0]; k++)
        if (!js_has(caps, svc_needs[k].cap)) {
            size_t l = strlen(sv->missing);
            snprintf(sv->missing + l, sizeof sv->missing - l, "%s%s", l ? "," : "", svc_needs[k].cap);
        }
    /* res and caps point into line: it is freed only after the last look at them (2.6.0: it was freed one line too
       early, which crashed on a PC with the service running and no AMD card) */
    if (!res || strcmp(svc_name, "srs-burnerd") || sv->proto_major != 1 || !js_has(caps, "gpu-capabilities-v1")) {
        sv->state = GSD_OLD;
        if (strcmp(svc_name, "srs-burnerd")) snprintf(sv->msg, sizeof sv->msg, "the program on the socket is not srs-burnerd");
        else if (sv->proto_major == GTN_NONE) snprintf(sv->msg, sizeof sv->msg, "the service's answer names no protocol version");
        else snprintf(sv->msg, sizeof sv->msg, "the service speaks protocol %d.%d; this SRS knows protocol 1", sv->proto_major, sv->proto_minor == GTN_NONE ? 0 : sv->proto_minor);
        free(line);
        return;
    }
    free(line);
    sv->state = GSD_RUNNING;
    /* the service's view of each card, matched to SRS's cards by PCI address. The service itself leaves a sleeping
       card alone unless asked to wake it (--wake), so one question covers every card */
    if (bd_ask(sv->socket, BDQ_CAPABILITIES, wake, &line)) { quiet_until = now_ms() + 30000; return; }
    if (!js_true(js_key(line, "ok"))) { free(line); return; }
    res = js_key(line, "result");
    js_num(js_key(res, "gpu_count"), &sv->gpu_count);
    gpus = js_key(res, "gpus");
    for (i = 0; (e = js_at(gpus, i)) && i < 64; i++) {
        char pci[40];
        const char *lim = js_key(e, "limits");
        int g;
        js_text(js_key(e, "pci"), pci, sizeof pci);
        for (g = 0; g < st->ngpu; g++) {
            gtune_gpu *u = &st->gpu[g];
            if (u->svc || !u->pci[0] || strcasecmp(pci, u->pci)) continue;
            u->svc = 1;
            js_num(js_key(lim, "voltage_floor_mv"), &u->svc_floor_mv);
            js_num(js_key(lim, "suggested_floor_mv"), &u->svc_suggest_floor_mv);
            js_num(js_key(lim, "sclk_ceiling_mhz"), &u->svc_ceiling_mhz);
            js_num(js_key(lim, "sclk_suggested_cap_mhz"), &u->svc_suggest_cap_mhz);
            js_text(js_key(lim, "voltage_floor_source"), u->svc_floor_source, sizeof u->svc_floor_source);
            js_text(js_key(lim, "sclk_ceiling_source"), u->svc_ceiling_source, sizeof u->svc_ceiling_source);
            js_text(js_key(e, "limits_error"), u->svc_limits_error, sizeof u->svc_limits_error);
            u->svc_allow_lact = js_true(js_key(lim, "allow_lact_override"));
            break;
        }
    }
    free(line);
}

/* ------------------------------------------------------------------ the card (sysfs, through burner_card.c) */
/* the card's name: libdrm's amdgpu.ids ("7550,\tC0,\tAMD Radeon RX 9070 XT"), else pci.ids, else the IDs */
static void card_name(gtune_gpu *g)
{
    static const char *const vn[] = { "AMD", "NVIDIA", "Intel", "Graphics card" };
    char p[400], *t;
    int k = g->vendor_id == 0x1002 ? 0 : g->vendor_id == 0x10de ? 1 : g->vendor_id == 0x8086 ? 2 : 3;
    snprintf(g->name, sizeof g->name, "%s %s(%04x:%04x)", vn[k], k == 3 ? "" : "graphics card ", g->vendor_id, g->device_id);
    if (g->vendor_id == 0x1002 && (t = t_slurp(t_path(p, sizeof p, "/usr/share/libdrm/amdgpu.ids"), 512 * 1024, NULL, NULL))) {
        char *l = t;
        while (l && *l) {
            char *nl = strchr(l, '\n'), *a, *c;
            if (nl) *nl = 0;
            if (strtoul(l, &a, 16) == g->device_id && a == l + 4 && *a == ',') {
                a++;
                while (*a == ' ' || *a == '\t') a++;
                if (strtoul(a, &c, 16) == g->revision && *c == ',') {
                    c++;
                    while (*c == ' ' || *c == '\t') c++;
                    if (*c) { snprintf(g->name, sizeof g->name, "%s", c); free(t); return; }
                }
            }
            l = nl ? nl + 1 : NULL;
        }
        free(t);
    }
    if (!t_root()[0]) {   /* pci.ids, the same list the rest of SRS uses (not in tests: the names there are made up) */
        static srs_db db;
        static int loaded;
        srs_result r;
        char id[16], err[80];
        if (!loaded) loaded = srs_db_load(&db, BUS_PCI) ? -1 : 1;
        snprintf(id, sizeof id, "%04x:%04x", g->vendor_id, g->device_id);
        if (loaded == 1 && !srs_resolve(&db, id, MODE_TREE, &r, err, sizeof err) && r.matched >= 0 && r.resolved[0]) snprintf(g->name, sizeof g->name, "%.127s", r.resolved);
    }
}

static void cards_read(gtune_status *st, int wake)
{
    bc_card c[GTN_MAXGPU];
    int n = bc_cards(t_root(), c, GTN_MAXGPU, wake), i;
    for (i = 0; i < n; i++) {
        gtune_gpu *g = &st->gpu[st->ngpu++];
        memset(g, 0, sizeof *g);
        memcpy(g->card, c[i].card, sizeof g->card);
        memcpy(g->pci, c[i].pci, sizeof g->pci);
        memcpy(g->driver, c[i].driver, sizeof g->driver);
        g->vendor_id = c[i].vendor_id; g->device_id = c[i].device_id; g->sub_vendor = c[i].sub_vendor;
        g->sub_device = c[i].sub_device; g->revision = c[i].revision;
        g->vendor = c[i].vendor;
        g->asleep = c[i].asleep;
        g->od = c[i].od;
        g->vo_mv = c[i].vo_mv; g->sclk_off_mhz = c[i].sclk_off_mhz; g->mclk_max_mhz = c[i].mclk_max_mhz; g->sclk_max_mhz = c[i].sclk_max_mhz;
        memcpy(g->r_vo, c[i].r_vo, sizeof g->r_vo);
        memcpy(g->r_sclk, c[i].r_sclk, sizeof g->r_sclk);
        memcpy(g->r_mclk, c[i].r_mclk, sizeof g->r_mclk);
        memcpy(g->r_sclk_abs, c[i].r_sclk_abs, sizeof g->r_sclk_abs);
        g->cap_w = c[i].cap_w; g->cap_min_w = c[i].cap_min_w; g->cap_max_w = c[i].cap_max_w; g->cap_default_w = c[i].cap_default_w;
        g->edge_c = c[i].edge_c; g->junction_c = c[i].junction_c; g->power_w = c[i].power_w;
        g->clock_mhz = c[i].clock_mhz; g->vddgfx_mv = c[i].vddgfx_mv; g->fan_rpm = c[i].fan_rpm;
        g->svc_floor_mv = g->svc_suggest_floor_mv = g->svc_ceiling_mhz = g->svc_suggest_cap_mhz = GTN_NONE;
        g->lact_vo = g->lact_sclk = g->lact_mclk_max = g->lact_cap_w = GTN_NONE;
        g->lact_matches = -1;
        card_name(g);
    }
}

/* ------------------------------------------------------------------ LACT: is it running, and what has it saved */
static void unquote(char *s)
{
    size_t n;
    while (*s == ' ') memmove(s, s + 1, strlen(s));
    n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\r')) s[--n] = 0;
    if (n >= 2 && ((s[0] == '\'' && s[n - 1] == '\'') || (s[0] == '"' && s[n - 1] == '"'))) { memmove(s, s + 1, n - 2); s[n - 2] = 0; }
}

/* LACT's settings file is YAML written by a program: nested maps by indentation, "key: value" lines. This reads only
   that shape (no lists, no flow style); anything else simply yields no values. LACT keeps settings in the top-level
   "gpus:" map and in "profiles.<name>.gpus"; "current_profile" names the one in force. A selected profile with no entry
   for this card means the base values are NOT in force, so nothing is shown for it. The card's key ends with its PCI
   address ("1002:7550-1EAE:8811-0000:03:00.0"). */
static void lact_parse(gtune_status *st, const char *text)
{
    gtune_lact *L = &st->lact;
    int pass;
    for (pass = 0; pass < 2; pass++) {
        char key[8][96], line[400];
        int ind[8], depth = 0;
        const char *p = text;
        while (*p) {
            size_t n = strcspn(p, "\n");
            char *c, *val, k[96];
            int in = 0, g;
            snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), p);
            p += n + (p[n] == '\n');
            while (line[in] == ' ') in++;
            if (!line[in] || line[in] == '#' || line[in] == '-') continue;
            if (line[in] == '\'' || line[in] == '"') {   /* a quoted key may hold a colon */
                char *q = strchr(line + in + 1, line[in]);
                c = q ? strchr(q, ':') : NULL;
            } else {
                c = line + in;   /* the key ends at ": " or at a colon that ends the line (the card's key has colons inside) */
                while ((c = strchr(c, ':')) && c[1] && c[1] != ' ') c++;
            }
            if (!c) continue;
            *c = 0;
            val = c + 1;
            snprintf(k, sizeof k, "%.95s", line + in);
            unquote(k);
            unquote(val);
            while (depth && ind[depth - 1] >= in) depth--;
            if (depth >= 8) continue;
            ind[depth] = in;
            snprintf(key[depth], sizeof key[0], "%s", k);
            depth++;
            if (!pass) {
                if (depth == 1 && !strcmp(k, "current_profile") && *val && strcmp(val, "null") && strcmp(val, "~")) { L->has_profile = 1; snprintf(L->profile, sizeof L->profile, "%s", val); }
                if (depth == 1 && !strcmp(k, "auto_switch_profiles") && !strcmp(val, "true")) L->auto_switch = 1;
                continue;
            }
            if (!*val) continue;
            {   /* gpus.<card>.<setting...>  or  profiles.<active>.gpus.<card>.<setting...> */
                int base = L->has_profile ? 2 : 0;
                const char *name;
                if (L->has_profile && (depth < 5 || strcmp(key[0], "profiles") || strcmp(key[1], L->profile))) continue;
                if (depth < base + 3 || strcmp(key[base], "gpus")) continue;
                for (g = 0; g < st->ngpu; g++) {
                    gtune_gpu *u = &st->gpu[g];
                    size_t kl = strlen(key[base + 1]), pl = strlen(u->pci);
                    int *dst = NULL;
                    if (!pl || kl < pl || strcasecmp(key[base + 1] + kl - pl, u->pci)) continue;
                    name = key[base + 2];
                    if (depth == base + 3) dst = !strcmp(name, "voltage_offset") ? &u->lact_vo : !strcmp(name, "max_memory_clock") ? &u->lact_mclk_max : !strcmp(name, "power_cap") ? &u->lact_cap_w : NULL;
                    else if (depth == base + 4 && !strcmp(name, "gpu_clock_offsets") && !strcmp(key[base + 3], "0")) dst = &u->lact_sclk;
                    if (dst) {
                        double d = 0;
                        if (t_num(val, &d) != val) { *dst = (int)(d < 0 ? d - 0.5 : d + 0.5); u->lact_have = 1; }
                    }
                }
            }
        }
    }
}

static void lact_read(gtune_status *st)
{
    gtune_lact *L = &st->lact;
    char *t;
    size_t len = 0;
    int g;
    L->running = bc_lact_running(t_root());
    t_path(L->config, sizeof L->config, "/etc/lact/config.yaml");
    if ((t = t_slurp(L->config, 1024 * 1024, &len, NULL))) {
        L->config_read = 1;
        sha256_hex(t, len, L->sha256);
        lact_parse(st, t);
        free(t);
    }
    snprintf(L->config, sizeof L->config, "/etc/lact/config.yaml");   /* shown without the test folder */
    for (g = 0; g < st->ngpu; g++) {
        gtune_gpu *u = &st->gpu[g];
        int same = 1, any = 0;
        if (!u->lact_have || u->od != 1) continue;
#define CMP(l, c) if ((l) != GTN_NONE && (c) != GTN_NONE) { any = 1; if ((l) != (c)) same = 0; }
        CMP(u->lact_vo, u->vo_mv) CMP(u->lact_sclk, u->sclk_off_mhz) CMP(u->lact_mclk_max, u->mclk_max_mhz) CMP(u->lact_cap_w, u->cap_w)
#undef CMP
        if (any) u->lact_matches = same;
    }
}

/* ------------------------------------------------------------------ everything */
void gtune_read(gtune_status *st, int wake)
{
    memset(st, 0, sizeof *st);
    /* SRS's own GUI tests (their private bus, the all-items column dump) show this page too. Unless such a test brings
       a made-up /sys, nothing real is read: not the card, not SRS's GPU service, not LACT's settings file */
    if (!t_root()[0] && (getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP"))) {
        st->testmode = 1;
        st->svc.state = GSD_UNCHECKED;
        st->svc.proto_major = st->svc.proto_minor = GTN_NONE;
        snprintf(st->svc.msg, sizeof st->svc.msg, "test mode: the real graphics card, SRS's GPU service and LACT are not read");
        return;
    }
    cards_read(st, wake);
    svc_read(st, wake);
    lact_read(st);
}

static int has_controls(const gtune_gpu *g) { return g->od == 1; }

int gtune_pick(const gtune_status *st)
{
    int i;
    for (i = 0; i < st->ngpu; i++) if (has_controls(&st->gpu[i])) return i;
    return st->ngpu ? 0 : -1;
}

int gtune_find_pci(const gtune_status *st, const char *pci)
{
    int i;
    for (i = 0; i < st->ngpu; i++) if (!strcasecmp(st->gpu[i].pci, pci)) return i;
    return -1;
}

/* is ability k missing for this card? The abilities named amd-... are about AMD cards only */
static int missing_for(const gtune_svc *sv, const gtune_gpu *g, size_t k)
{
    if (sv->state != GSD_RUNNING || !strstr(sv->missing, svc_needs[k].cap)) return 0;
    return strncmp(svc_needs[k].cap, "amd-", 4) || !g || !strcmp(g->vendor, "amd");
}

/* the missing abilities, in words ("" = none) */
static void missing_words(const gtune_svc *sv, const gtune_gpu *g, char *out, size_t n)
{
    size_t k, o = 0;
    out[0] = 0;
    for (k = 0; k < sizeof svc_needs / sizeof svc_needs[0]; k++)
        if (missing_for(sv, g, k) && o < n) o += (size_t)snprintf(out + o, n - o, "%s%s", o ? ", " : "", svc_needs[k].words);
}

int gtune_can_write(const gtune_status *st, int idx, char *why, size_t n)
{
    const gtune_svc *sv = &st->svc;
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    char m[240];
    why[0] = 0;
    if (!g) snprintf(why, n, "no graphics card found");
    else if (g->asleep) snprintf(why, n, "the card is asleep (powered down by the kernel)");
    else if (sv->state == GSD_ABSENT && !sv->installed) snprintf(why, n, "SRS's GPU service (srs-burnerd) is not installed");
    else if (sv->state == GSD_ABSENT || sv->state == GSD_DOWN) snprintf(why, n, "SRS's GPU service (srs-burnerd) is not set up or not running");
    else if (sv->state == GSD_DENIED) snprintf(why, n, "SRS's GPU service does not serve this user: %s", sv->msg);
    else if (sv->state == GSD_OLD) snprintf(why, n, "SRS's GPU service is a version this SRS cannot use: %s", sv->msg);
    else if (sv->state != GSD_RUNNING) snprintf(why, n, "%s", sv->msg[0] ? sv->msg : "SRS's GPU service could not be asked");
    else if (!g->svc) snprintf(why, n, "SRS's GPU service has no controls for this card");
    else if (missing_for(sv, g, 0)) {   /* a service without the write path (SRS 3.0 phase 2) */
        missing_words(sv, g, m, sizeof m);
        snprintf(why, n, "this version of SRS's GPU service only reads (not yet: %s)", m);
    } else if (strcmp(sv->mode, "tuning")) snprintf(why, n, "SRS's GPU service has changes locked: %s", sv->locked[0] ? sv->locked : "it gave no reason");
    else snprintf(why, n, "SRS's GPU service can change this card, but this window and command line get their controls in the next "
                          "SRS 3.0 build (sysreport-search burner plan shows what the service would write)");
    return 0;   /* phase 3 of SRS 3.0: nothing here changes a card, whatever a service says it can do */
}

/* the service's mode in words */
static const char *mode_words(const gtune_svc *sv)
{
    if (!strcmp(sv->mode, "tuning")) return "changes allowed, inside its limits";
    if (!strcmp(sv->mode, "read-only")) {
        if (strstr(sv->missing, "amd-tuning-v1")) return "read-only";
        if (!strcmp(sv->locked_code, "no-agreement")) return "changes locked: the agreement is not accepted";
        if (!strcmp(sv->locked_code, "bad-limits")) return "changes locked: its limits file cannot be used";
        return "changes locked";
    }
    return sv->mode[0] ? sv->mode : "mode not given";
}

/* ------------------------------------------------------------------ text (the tab and "gpu-tune status") */
static void val(char *b, size_t n, int v, const char *unit, int sign)
{
    if (v == GTN_NONE) snprintf(b, n, "not available");
    else snprintf(b, n, sign && v ? "%+d %s" : "%d %s", v, unit);
}

static void range(char *b, size_t n, const int r[2], const char *unit, int sign)
{
    if (r[0] == GTN_NONE || r[1] == GTN_NONE) snprintf(b, n, "not available");
    else {   /* signs on offsets, none on a plain 0 */
        char lo[24], hi[24];
        snprintf(lo, sizeof lo, sign && r[0] ? "%+d" : "%d", r[0]);
        snprintf(hi, sizeof hi, sign && r[1] ? "%+d" : "%d", r[1]);
        snprintf(b, n, "%s .. %s %s", lo, hi, unit);
    }
}

/* one line each: SRS's GPU service, LACT */
static void render_programs(srs_out *o, const gtune_status *st)
{
    const gtune_svc *sv = &st->svc;
    const gtune_lact *L = &st->lact;
    char b[400];
    switch (sv->state) {
    case GSD_RUNNING: snprintf(b, sizeof b, "srs-burnerd %s running (%s%s)", sv->version[0] ? sv->version : "(version not given)",
                               mode_words(sv), sv->test_build ? ", TEST BUILD" : ""); break;
    case GSD_ABSENT: snprintf(b, sizeof b, "%s", sv->installed ? "installed, not set up (or not running)" : "not installed"); break;
    case GSD_DOWN: snprintf(b, sizeof b, "set up, but it does not answer (not running)"); break;
    case GSD_DENIED: snprintf(b, sizeof b, "%s", !strcmp(sv->code, "not-set-up") ? "running, but not set up for any user" :
                                             !strcmp(sv->code, "bad-settings") ? "running, but its settings file is not safe, so it lets nobody in" :
                                             "running, but it does not serve this user"); break;
    case GSD_OLD: snprintf(b, sizeof b, "%s running, but a version this SRS cannot use", sv->version[0] ? sv->version : "a service is"); break;
    case GSD_UNCHECKED: snprintf(b, sizeof b, "not asked (test mode)"); break;
    default: snprintf(b, sizeof b, "it gave no usable answer"); break;
    }
    so_kv(o, "GPU Service", sv->state == GSD_RUNNING ? C_GREEN : sv->state == GSD_ABSENT && !sv->installed ? C_GRAY : C_ORANGE, b);
    if (L->running && L->has_profile) snprintf(b, sizeof b, "running, active profile \"%s\"%s", L->profile, L->auto_switch ? " (LACT switches profiles by itself)" : "");
    else if (L->running) snprintf(b, sizeof b, "running%s", L->config_read ? ", no profile selected (its base settings apply)" : "");
    else snprintf(b, sizeof b, "%s", L->config_read ? "not running (settings file found)" : "not running");
    so_kv(o, "LACT", L->running ? C_ORANGE : C_GRAY, b);
}

static void render_card(srs_out *o, const gtune_status *st, int idx)
{
    static const int tabs[] = { 250 };
    const gtune_gpu *g = &st->gpu[idx];
    const gtune_svc *sv = &st->svc;
    const gtune_lact *L = &st->lact;
    char b[700], a[80], c[240];
    so_tabs(o, tabs, 1);
    so_head(o, g->name);
    so_kvf(o, "Card", C_VALUE, "%s, PCI %s, driver %s", g->card, g->pci[0] ? g->pci : "-", g->driver[0] ? g->driver : "none");
    render_programs(o, st);
    if (g->svc && g->od == 1)
        so_kvf(o, "Settings Back End", C_VALUE, "SRS's GPU service (srs-burnerd), AMD OverDrive%s", !strcmp(sv->mode, "tuning") ? "" :
               strstr(sv->missing, "amd-tuning-v1") ? ", read-only" : ", changes locked");
    so_par(o);

    if (g->asleep) {
        so_note(o, "This card is asleep (powered down by the kernel to save energy). SRS did not wake it, so its settings are not "
                   "shown. Start a program on it, or use: sysreport-search gpu-tune status --wake");
        so_par(o);
        return;
    }

    so_b(o, C_VALUE, "Now On The Card"); so_par(o);
    if (g->od == 1) {
        val(b, sizeof b, g->vo_mv, "mV", 1);
        so_kv(o, "  Voltage Offset", C_VALUE, b);
        if (g->sclk_off_mhz != GTN_NONE || g->sclk_max_mhz == GTN_NONE) { val(b, sizeof b, g->sclk_off_mhz, "MHz", 1); so_kv(o, "  Core Clock Offset", C_VALUE, b); }
        if (g->sclk_max_mhz != GTN_NONE) { val(b, sizeof b, g->sclk_max_mhz, "MHz", 0); so_kv(o, "  Core Clock (Highest)", C_VALUE, b); }
        val(b, sizeof b, g->mclk_max_mhz, "MHz", 0);
        so_kv(o, "  Memory Clock (Highest)", C_VALUE, b);
    }
    if (g->cap_w != GTN_NONE) {
        val(b, sizeof b, g->cap_w, "W", 0);
        so_kv(o, "  Power Limit", C_VALUE, b);
    }
    if (g->od != 1) {
        if (g->od == 2) so_note(o, "  This card uses the older OverDrive table (clock and voltage points). SRS does not support it yet.");
        else if (g->od == -1) so_note(o, "  The card's OverDrive table is there but cannot be read by this user.");
        else if (!strcmp(g->vendor, "amd"))
            so_note(o, "  This card has no OverDrive controls SRS can use here. On AMD cards OverDrive is switched on with the kernel "
                       "option amdgpu.ppfeaturemask; without it the driver shows no tuning table.");
        else if (!strcmp(g->vendor, "nvidia"))
            so_note(o, "  NVIDIA cards have no settings SRS can read by itself. NVIDIA support in SRS's GPU service is planned for a "
                       "later version.");
        else so_note(o, "  Tuning this kind of card is not supported yet. The page stays read-only.");
    }
    if (L->running && g->lact_have) {
        if (g->lact_matches == 1) snprintf(b, sizeof b, "LACT%s%s%s (the card is at LACT's saved values)", L->has_profile ? " profile \"" : "", L->has_profile ? L->profile : "", L->has_profile ? "\"" : "");
        else if (g->lact_matches == 0) snprintf(b, sizeof b, "not LACT's saved values right now (see LACT's Saved Values below)");
        else b[0] = 0;
        if (b[0]) so_kv(o, "  Set By", g->lact_matches == 1 ? C_VALUE : C_ORANGE, b);
    }
    so_par(o);

    if (g->edge_c >= 0 || g->junction_c >= 0 || g->power_w >= 0 || g->clock_mhz >= 0) {
        so_b(o, C_VALUE, "Readings Right Now"); so_par(o);
        if (g->junction_c >= 0 || g->edge_c >= 0) {
            if (g->edge_c >= 0) snprintf(a, sizeof a, "%.0f C edge", g->edge_c); else a[0] = 0;
            if (g->junction_c >= 0) snprintf(c, sizeof c, "%s%.0f C hotspot", a[0] ? ", " : "", g->junction_c); else c[0] = 0;
            so_kvf(o, "  Temperature", C_VALUE, "%s%s", a, c);
        }
        if (g->power_w >= 0) so_kvf(o, "  Power Draw", C_VALUE, "%.0f W", g->power_w);
        if (g->clock_mhz >= 0) so_kvf(o, "  Core Clock", C_VALUE, "%.0f MHz", g->clock_mhz);
        if (g->vddgfx_mv >= 0) so_kvf(o, "  Core Voltage", C_VALUE, "%.0f mV", g->vddgfx_mv);
        if (g->fan_rpm >= 0) so_kvf(o, "  Fan", C_VALUE, "%.0f RPM", g->fan_rpm);
        so_par(o);
    }

    if (g->od == 1) {
        so_b(o, C_VALUE, "Limits"); so_par(o);
        if (g->svc_floor_mv != GTN_NONE) {
            so_kvf(o, "  Lowest Allowed Voltage Offset", C_VALUE, "%+d mV (the GPU service's floor%s)", g->svc_floor_mv,
                   !strcmp(g->svc_floor_source, "default") ? ", its default" : "");
            if (g->svc_suggest_floor_mv != GTN_NONE)
                so_kvf(o, "  Deepest Suggested Voltage Offset", C_VALUE, "%+d mV (searches suggest nothing deeper)", g->svc_suggest_floor_mv);
            if (g->sclk_off_mhz != GTN_NONE && g->svc_ceiling_mhz != GTN_NONE)
                so_kvf(o, "  Highest Allowed Core Clock Offset", C_VALUE, "%+d MHz (the GPU service's ceiling%s)", g->svc_ceiling_mhz,
                       !strcmp(g->svc_ceiling_source, "default") ? ", its default" : "");
            if (g->sclk_off_mhz != GTN_NONE && g->svc_suggest_cap_mhz != GTN_NONE)
                so_kvf(o, "  Suggested Core Clock Offset Cap", C_VALUE, "%+d MHz (going past it will ask first)", g->svc_suggest_cap_mhz);
        } else so_kv(o, "  Lowest Allowed Voltage Offset", C_GRAY, "kept by SRS's GPU service (not known without it)");
        if (g->r_vo[0] != GTN_NONE) { range(b, sizeof b, g->r_vo, "mV", 1); so_kv(o, "  Driver Range, Voltage Offset", C_VALUE, b); }
        if (g->r_sclk[0] != GTN_NONE) { range(b, sizeof b, g->r_sclk, "MHz", 1); so_kv(o, "  Driver Range, Core Clock Offset", C_VALUE, b); }
        if (g->r_sclk_abs[0] != GTN_NONE) { range(b, sizeof b, g->r_sclk_abs, "MHz", 0); so_kv(o, "  Driver Range, Core Clock", C_VALUE, b); }
        if (g->r_mclk[0] != GTN_NONE) { range(b, sizeof b, g->r_mclk, "MHz", 0); so_kv(o, "  Driver Range, Memory Clock", C_VALUE, b); }
        if (g->cap_min_w != GTN_NONE && g->cap_max_w != GTN_NONE) {
            if (g->cap_default_w != GTN_NONE) so_kvf(o, "  Driver Range, Power Limit", C_VALUE, "%d .. %d W (factory setting %d W)", g->cap_min_w, g->cap_max_w, g->cap_default_w);
            else so_kvf(o, "  Driver Range, Power Limit", C_VALUE, "%d .. %d W", g->cap_min_w, g->cap_max_w);
        }
        so_note(o, "  The driver range is what the card's driver accepts, not what is safe. SRS's GPU service keeps its own, tighter limits.");
        so_par(o);
    }

    if (g->lact_have) {
        snprintf(b, sizeof b, "LACT's Saved Values (%s%s%s)", L->has_profile ? "profile \"" : "base settings", L->has_profile ? L->profile : "", L->has_profile ? "\"" : "");
        so_b(o, C_VALUE, b); so_par(o);
        if (g->lact_vo != GTN_NONE) { val(b, sizeof b, g->lact_vo, "mV", 1); so_kv(o, "  Voltage Offset", g->vo_mv != GTN_NONE && g->vo_mv != g->lact_vo ? C_ORANGE : C_VALUE, b); }
        if (g->lact_sclk != GTN_NONE) { val(b, sizeof b, g->lact_sclk, "MHz", 1); so_kv(o, "  Core Clock Offset", g->sclk_off_mhz != GTN_NONE && g->sclk_off_mhz != g->lact_sclk ? C_ORANGE : C_VALUE, b); }
        if (g->lact_mclk_max != GTN_NONE) { val(b, sizeof b, g->lact_mclk_max, "MHz", 0); so_kv(o, "  Memory Clock (Highest)", g->mclk_max_mhz != GTN_NONE && g->mclk_max_mhz != g->lact_mclk_max ? C_ORANGE : C_VALUE, b); }
        if (g->lact_cap_w != GTN_NONE) { val(b, sizeof b, g->lact_cap_w, "W", 0); so_kv(o, "  Power Limit", g->cap_w != GTN_NONE && g->cap_w != g->lact_cap_w ? C_ORANGE : C_VALUE, b); }
        if (g->lact_matches == 0) so_t(o, C_ORANGE, "  The card is not at these values right now: something else changed it after LACT applied them."), so_par(o);
        so_note(o, "  Read from LACT's settings file; SRS never changes that file and never contacts LACT's service.");
        so_par(o);
    }
    if (L->running) {
        so_t(o, C_ORANGE, "LACT is running and owns this card's settings. SRS will not change LACT's saved settings.");
        so_par(o);
        so_par(o);
    }

    so_b(o, C_VALUE, "Changing Settings"); so_par(o);
    so_note(o, "This page only shows. SRS's window and command line never write to a graphics card. Only SRS's own GPU service "
               "(srs-burnerd) does, inside its limits; this page gets its controls in the next SRS 3.0 build. "
               "\"sysreport-search burner plan\" already shows what the service would write, and changes nothing.");
    if (sv->state == GSD_ABSENT && !sv->installed) {
        so_t(o, C_DEF, "SRS's GPU service (srs-burnerd) is not on this system. It comes with SRS's distribution packages (Arch, "
                       "Debian / Ubuntu, Fedora / openSUSE) and with make install-system; the AppImage does not have it yet. "
                       "Reading works without it.");
        so_par(o);
    } else if (sv->state == GSD_ABSENT) {
        so_t(o, C_DEF, "SRS's GPU service is installed but not set up. Installing SRS never switches it on. Setting it up needs "
                       "the administrator password once; it lets this user ask the service:");
        so_par(o);
        snprintf(b, sizeof b, "  pkexec %s --setup", sv->program);
        so_m(o, C_VALUE, b); so_par(o);
        so_note(o, "Changes stay locked until the GPU tuning agreement is accepted (it is shown first): add --accept-agreement=1 to that "
                   "command. Reading works without the service.");
    } else if (sv->state == GSD_DOWN) {
        so_t(o, C_ORANGE, "The GPU service's socket is there, but nobody answers. To start it again:");
        so_par(o);
        so_m(o, C_VALUE, "  sudo systemctl restart srs-burnerd.socket"); so_par(o);
    } else if (sv->state == GSD_DENIED) {
        snprintf(b, sizeof b, "SRS's GPU service answered: \"%s\".", sv->msg);
        so_t(o, C_ORANGE, b); so_par(o);
        so_t(o, C_DEF, "The service serves only the users it was set up for. To let this user in, run as this user "
                       "(administrator password):");
        so_par(o);
        snprintf(b, sizeof b, "  pkexec %s --setup", sv->program);
        so_m(o, C_VALUE, b); so_par(o);
    } else if (sv->state == GSD_OLD) {
        snprintf(b, sizeof b, "This GPU service cannot be used by this SRS: %s. The window and the service come in the same SRS "
                              "package; after an update restart the service: sudo systemctl restart srs-burnerd.service", sv->msg);
        so_t(o, C_ORANGE, b); so_par(o);
    } else if (sv->state == GSD_BAD) {
        so_t(o, C_ORANGE, sv->msg[0] ? sv->msg : "SRS's GPU service gave no usable answer."); so_par(o);
    } else if (sv->state == GSD_RUNNING) {
        if (sv->version[0] && strcmp(sv->version, SRS_VERSION)) {
            snprintf(b, sizeof b, "The GPU service is from SRS %s; this window is SRS %s. After an update restart the service: "
                                  "sudo systemctl restart srs-burnerd.service", sv->version, SRS_VERSION);
            so_t(o, C_ORANGE, b); so_par(o);
        }
        if (!g->svc) so_note(o, "SRS's GPU service has no controls for this card.");
        if (strcmp(sv->mode, "tuning") && sv->locked[0]) { so_t(o, C_ORANGE, sv->locked); so_par(o); }
        so_note(o, "Controls for trying a setting, going back, searching for a safe undervolt or overclock and saving profiles come "
                   "in the next SRS 3.0 builds, through this service.");
    }
    so_par(o);
}

void gtune_render(srs_out *o, const gtune_status *st, int idx)
{
    int i;
    so_siv_header(o, "GPU Tuning (read-only: shows what the card is set to; nothing here changes it)");
    if (!st->ngpu) {
        static const int tabs[] = { 250 };
        so_tabs(o, tabs, 1);
        if (st->testmode) so_note(o, "Test mode: the real graphics card, SRS's GPU service and LACT are not read.");
        else so_note(o, "No graphics card found (nothing under /sys/class/drm with a PCI device).");
        so_par(o);
        render_programs(o, st);
        return;
    }
    for (i = 0; i < st->ngpu; i++) if (idx < 0 || idx == i) render_card(o, st, i);
    if (idx >= 0 && st->ngpu > 1) {
        char b[160];
        snprintf(b, sizeof b, "%d more graphics card%s: --all shows every card, --pci ADDR one of them.", st->ngpu - 1, st->ngpu == 2 ? "" : "s");
        so_note(o, b);
    }
    so_board_footer(o);
}

void gtune_section(srs_out *o)
{
    gtune_status *st = calloc(1, sizeof *st);
    if (!st) return;
    gtune_read(st, 0);
    gtune_render(o, st, -1);
    free(st);
}

/* ------------------------------------------------------------------ JSON ("gpu-tune status --json") */
static void j_str(FILE *f, const char *s) { srs_json_str(f, s); }   /* always valid JSON, see core.c */
static void j_int(FILE *f, const char *k, int v) { if (v == GTN_NONE) fprintf(f, "\"%s\":null", k); else fprintf(f, "\"%s\":%d", k, v); }
static void j_pair(FILE *f, const char *k, int a, int b) { if (a == GTN_NONE || b == GTN_NONE) fprintf(f, "\"%s\":null", k); else fprintf(f, "\"%s\":[%d,%d]", k, a, b); }
static void j_dbl(FILE *f, const char *k, double v) { if (v < 0) fprintf(f, "\"%s\":null", k); else fprintf(f, "\"%s\":%.0f", k, v); }
static void j_kstr(FILE *f, const char *k, const char *s) { fprintf(f, "\"%s\":", k); if (s && *s) j_str(f, s); else fputs("null", f); }

static void json_card(FILE *f, const gtune_status *st, int idx)
{
    static const char *const dstate[] = { "not-running", "not-answering", "not-allowed", "no-answer", "unusable-version", "running", "not-checked" };
    const gtune_gpu *g = &st->gpu[idx];
    const gtune_svc *sv = &st->svc;
    const gtune_lact *L = &st->lact;
    char why[400];
    size_t k;
    int can = gtune_can_write(st, idx, why, sizeof why), first = 1, od = g->od == 1;
    fputs("{\"gpu\":{", f);
    j_kstr(f, "name", g->name); fputc(',', f);
    j_kstr(f, "pci", g->pci); fputc(',', f);
    j_kstr(f, "driver", g->driver); fputc(',', f);
    j_kstr(f, "card", g->card);
    fprintf(f, ",\"vendor\":\"%s\",\"asleep\":%s,\"overdrive\":\"%s\",\"backend\":%s", g->vendor, g->asleep ? "true" : "false",
            g->od == 1 ? "offsets" : g->od == 2 ? "older-table" : g->od == -1 ? "not-readable" : "none",   /* offsets: a voltage offset */
            g->svc && od ? "\"srs-burnerd-amd\"" : "null");
    fputs("},\"now\":{", f);
    j_int(f, "voltage_offset_mv", g->vo_mv); fputc(',', f);
    j_int(f, "sclk_offset_mhz", g->sclk_off_mhz); fputc(',', f);
    j_int(f, "sclk_max_mhz", g->sclk_max_mhz); fputc(',', f);
    j_int(f, "mclk_max_mhz", g->mclk_max_mhz); fputc(',', f);
    j_int(f, "power_cap_w", g->cap_w);
    fputs("},\"live\":{", f);
    j_dbl(f, "edge_c", g->edge_c); fputc(',', f);
    j_dbl(f, "junction_c", g->junction_c); fputc(',', f);
    j_dbl(f, "power_w", g->power_w); fputc(',', f);
    j_dbl(f, "clock_mhz", g->clock_mhz); fputc(',', f);
    j_dbl(f, "vddgfx_mv", g->vddgfx_mv); fputc(',', f);
    j_dbl(f, "fan_rpm", g->fan_rpm);
    fputs("},\"ranges\":{", f);
    j_pair(f, "voltage_offset_mv", g->r_vo[0], g->r_vo[1]); fputc(',', f);
    j_pair(f, "sclk_offset_mhz", g->r_sclk[0], g->r_sclk[1]); fputc(',', f);
    j_pair(f, "sclk_mhz", g->r_sclk_abs[0], g->r_sclk_abs[1]); fputc(',', f);
    j_pair(f, "mclk_mhz", g->r_mclk[0], g->r_mclk[1]); fputc(',', f);
    j_pair(f, "power_cap_w", g->cap_min_w, g->cap_max_w); fputc(',', f);
    j_int(f, "power_cap_default_w", g->cap_default_w);
    /* the limits come from SRS's GPU service; without it they are null (never a guess) */
    fputs("},\"limits\":{", f);
    j_int(f, "voltage_floor_mv", g->svc_floor_mv); fputc(',', f);
    j_kstr(f, "voltage_floor_source", g->svc_floor_mv != GTN_NONE ? g->svc_floor_source : ""); fputc(',', f);
    j_int(f, "suggest_floor_mv", g->svc_suggest_floor_mv); fputc(',', f);
    j_int(f, "sclk_ceiling_mhz", g->svc_ceiling_mhz); fputc(',', f);
    j_kstr(f, "sclk_ceiling_source", g->svc_ceiling_mhz != GTN_NONE ? g->svc_ceiling_source : ""); fputc(',', f);
    j_int(f, "sclk_suggested_cap_mhz", g->svc_suggest_cap_mhz);
    fprintf(f, "},\"service\":{\"installed\":%s,", sv->installed ? "true" : "false");
    j_kstr(f, "program", sv->program);
    fprintf(f, ",\"state\":\"%s\",", dstate[sv->state >= 0 && sv->state <= GSD_UNCHECKED ? sv->state : GSD_BAD]);
    j_kstr(f, "version", sv->version); fputc(',', f);
    j_kstr(f, "build", sv->build); fputc(',', f);
    j_kstr(f, "mode", sv->mode); fputc(',', f);
    if (sv->proto_major == GTN_NONE) fputs("\"protocol\":null,", f);
    else fprintf(f, "\"protocol\":\"%d.%d\",", sv->proto_major, sv->proto_minor == GTN_NONE ? 0 : sv->proto_minor);
    j_kstr(f, "message", sv->msg); fputc(',', f);
    j_kstr(f, "code", sv->code);
    fprintf(f, ",\"test_build\":%s,\"serves_this_card\":%s,\"missing_capabilities\":[", sv->test_build ? "true" : "false", g->svc ? "true" : "false");
    for (k = 0; k < sizeof svc_needs / sizeof svc_needs[0]; k++)
        if (missing_for(sv, g, k)) { fprintf(f, "%s\"%s\"", first ? "" : ",", svc_needs[k].cap); first = 0; }
    fprintf(f, "]},\"lact\":{\"running\":%s,", L->running ? "true" : "false");
    j_kstr(f, "active_profile", L->has_profile ? L->profile : ""); fputc(',', f);
    if (g->lact_have) {
        fputs("\"active_values\":{", f);
        j_int(f, "voltage_offset_mv", g->lact_vo); fputc(',', f);
        j_int(f, "sclk_offset_mhz", g->lact_sclk); fputc(',', f);
        j_int(f, "mclk_max_mhz", g->lact_mclk_max); fputc(',', f);
        j_int(f, "power_cap_w", g->lact_cap_w);
        fputs("},", f);
    } else fputs("\"active_values\":null,", f);
    fprintf(f, "\"matches_card\":%s,", g->lact_matches == 1 ? "true" : g->lact_matches == 0 ? "false" : "null");
    j_kstr(f, "config_sha256", L->config_read ? L->sha256 : "");
    fprintf(f, "},\"can_write\":%s,\"why_not\":", can ? "true" : "false");
    j_str(f, why);
    fputc('}', f);
}

void gtune_json(FILE *f, const gtune_status *st, int idx)
{
    int i, first = 1;
    if (idx >= 0) { json_card(f, st, idx); fputc('\n', f); return; }
    fputc('[', f);
    for (i = 0; i < st->ngpu; i++) { if (!first) fputc(',', f); first = 0; json_card(f, st, i); }
    fputs("]\n", f);
}

/* ------------------------------------------------------------------ "burner plan": what the service would write */
static void plan_val(char *b, size_t n, int v, const char *unit, int sign) { val(b, n, v, unit, sign); }

int gtune_plan(FILE *f, int json, const char *pci, const bp_want *w, int wake)
{
    gtune_status *st = calloc(1, sizeof *st);
    bc_card cards[BC_MAXGPU], *g = NULL;
    bp_limits L;
    bp_plan p;
    const char *code = NULL, *lim_from = "the defaults (the service was not asked and has no limits file)";
    char msg[1200], why[300], path[300], lpath[300], *txt, b1[40], b2[40];
    int n, i, idx, lact, rc, locked = 0;
    const gtune_gpu *u;
    if (!st) return 2;
    gtune_read(st, wake);
    idx = pci && pci[0] ? gtune_find_pci(st, pci) : gtune_pick(st);
    if (idx < 0) {
        fprintf(stderr, "burner plan: %s\n", pci && pci[0] ? "no graphics card at that PCI address (see gpu-tune status --all)" : "no graphics card found");
        free(st);
        return 2;
    }
    u = &st->gpu[idx];
    n = bc_cards(t_root(), cards, BC_MAXGPU, wake);
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, u->pci)) g = &cards[i];
    if (!g) { fprintf(stderr, "burner plan: the card at PCI %s could not be read again\n", u->pci); free(st); return 2; }
    {   /* the service's own sleep test for a write: only "active" counts as awake (also unreadable = asleep) */
        bc_dirs d;
        if (bc_open_dirs(t_root(), g, &d)) g->asleep = 1;
        else { if (bc_dirs_asleep(&d)) g->asleep = 1; bc_close_dirs(&d); }
    }
    /* the limits: the service's own (the truth while it runs), else its file, else the defaults */
    bp_limits_default(&L);
    if (st->svc.state == GSD_RUNNING && u->svc && u->svc_floor_mv != GTN_NONE && u->svc_ceiling_mhz != GTN_NONE) {
        L.floor_mv = u->svc_floor_mv;
        L.ceiling_mhz = u->svc_ceiling_mhz;
        if (u->svc_suggest_cap_mhz != GTN_NONE) L.suggested_cap_mhz = u->svc_suggest_cap_mhz;
        if (u->svc_suggest_floor_mv != GTN_NONE) L.suggested_floor_mv = u->svc_suggest_floor_mv;
        snprintf(L.floor_source, sizeof L.floor_source, "%s", u->svc_floor_source[0] ? u->svc_floor_source : "default");
        snprintf(L.ceiling_source, sizeof L.ceiling_source, "%s", u->svc_ceiling_source[0] ? u->svc_ceiling_source : "default");
        L.allow_lact_override = u->svc_allow_lact;
        lim_from = "SRS's GPU service";
    } else if (st->svc.state == GSD_RUNNING && u->svc && u->svc_limits_error[0]) {
        locked = 1;
        snprintf(why, sizeof why, "%s", u->svc_limits_error);
        lim_from = "none: the service's limits file cannot be used";
    } else if ((txt = t_slurp(t_path(lpath, sizeof lpath, "/etc/srs-burner/limits.conf"), 8192, NULL, NULL))) {
        if (bp_limits_parse(txt, &L, why, sizeof why)) { locked = 1; lim_from = "none: /etc/srs-burner/limits.conf cannot be used"; }
        else lim_from = "/etc/srs-burner/limits.conf (the service was not asked)";
        free(txt);
    }
    lact = bc_lact_running(t_root());
    rc = bp_make(g, &L, w, lact, &p, &code, msg, sizeof msg);
    {   /* the service's other refusal that does not depend on the values: another GPU service (burnerd_write.c) */
        struct stat sb;
        char tp[300];
        if (!rc && !stat(t_path(tp, sizeof tp, "/run/tux-burnerd.sock"), &sb)) {
            rc = -1;
            code = "other-service";
            snprintf(msg, sizeof msg, "Tux Burner's service (tux-burnerd) is running too; the service refuses every change while it runs. "
                                      "Stop it first: sudo systemctl disable --now tux-burnerd.service");
        } else if (!rc && bc_corectrl_running(t_root())) {
            rc = -1;
            code = "other-service";
            snprintf(msg, sizeof msg, "CoreCtrl's helper is running; the service refuses every change while it runs. Quit CoreCtrl first");
        }
    }
    if (!rc && locked) { rc = -1; code = "bad-limits"; snprintf(msg, sizeof msg, "the service refuses every change: %s", why); }
    if (!rc && st->svc.state == GSD_RUNNING && strcmp(st->svc.mode, "tuning")) {
        rc = -1;
        code = st->svc.locked_code[0] ? st->svc.locked_code : "locked";
        snprintf(msg, sizeof msg, "the checks pass, but the service refuses every change now: %s", st->svc.locked[0] ? st->svc.locked : "changes are locked");
    }
    if (json) {
        fputs("{\"nothing_written\":true,", f);
        j_kstr(f, "card", g->card); fputc(',', f);
        j_kstr(f, "pci", g->pci); fputc(',', f);
        fprintf(f, "\"lact_running\":%s,\"service\":", lact ? "true" : "false");
        j_str(f, st->svc.state == GSD_RUNNING ? (strcmp(st->svc.mode, "tuning") ? "running, changes locked" : "running, changes allowed") : "not asked or not running");
        fputs(",\"limits\":{", f);
        fprintf(f, "\"voltage_floor_mv\":%d,\"sclk_ceiling_mhz\":%d,\"sclk_suggested_cap_mhz\":%d,\"suggested_floor_mv\":%d,", L.floor_mv, L.ceiling_mhz, L.suggested_cap_mhz, L.suggested_floor_mv);
        j_kstr(f, "from", lim_from);
        fputs("},\"refused\":", f);
        if (rc) { fputs("{", f); j_kstr(f, "code", code); fputc(',', f); j_kstr(f, "error", msg); fputs("}", f); }
        else fputs("null", f);
        fputs(",\"writes\":[", f);
        for (i = 0; !rc && i < p.n; i++) {
            if (p.w[i].file == BPF_OD) snprintf(path, sizeof path, "/sys/class/drm/%s/device/pp_od_clk_voltage", g->card);
            else snprintf(path, sizeof path, "/sys/class/drm/%s/device/hwmon/%s/power1_cap", g->card, g->hwmon);
            fprintf(f, "%s{", i ? "," : "");
            j_kstr(f, "file", path); fputc(',', f);
            j_kstr(f, "text", p.w[i].text);
            fputs("}", f);
        }
        fputs("],\"also_committed\":{", f);
        for (i = 0; !rc && i < p.nc; i++) { fprintf(f, "%s", i ? "," : ""); j_int(f, p.carry[i].key, p.carry[i].value); }
        fputs("},", f);
        j_kstr(f, "note", rc ? "" : p.note);
        fputs("}\n", f);
    } else {
        srs_out o;
        so_text_init(&o, f);
        so_siv_header(&o, "SRS Burner plan - NOTHING IS WRITTEN (this only shows what SRS's GPU service would do)");
        so_kvf(&o, "Card", C_VALUE, "%s, %s, PCI %s", u->name, g->card, g->pci);
        so_kv(&o, "GPU Service", C_VALUE, st->svc.state == GSD_RUNNING ? (strcmp(st->svc.mode, "tuning") ? "running, changes locked" : "running, changes allowed")
                                                                       : "not asked or not running (the plan uses the same checks the service uses)");
        so_kv(&o, "LACT", lact ? C_ORANGE : C_VALUE, lact ? "running: the service refuses a change unless --override-lact (a test only)" : "not running");
        so_kvf(&o, "Limits", C_VALUE, "voltage floor %d mV (%s), core clock ceiling %+d MHz (%s), suggested cap %+d MHz; from %s",
               L.floor_mv, L.floor_source, L.ceiling_mhz, L.ceiling_source, L.suggested_cap_mhz, lim_from);
        if (g->cap_max_w != BC_NONE)
            so_kvf(&o, "Power Ceiling", C_VALUE, "never above the card's own maximum, %d W%s", g->cap_max_w,
                   g->cap_default_w != BC_NONE ? "" : " (the factory limit is not reported)");
        if (w->reset) so_kv(&o, "Asked", C_VALUE, "back to factory settings");
        if (w->has_mclk) { plan_val(b1, sizeof b1, w->mclk_max_mhz, "MHz", 0); plan_val(b2, sizeof b2, g->mclk_max_mhz, "MHz", 0); so_kvf(&o, "Memory Clock", C_VALUE, "%s (now %s)", b1, b2); }
        if (w->has_sclk) { plan_val(b1, sizeof b1, w->sclk_off_mhz, "MHz", 1); plan_val(b2, sizeof b2, g->sclk_off_mhz, "MHz", 1); so_kvf(&o, "Core Clock Offset", C_VALUE, "%s (now %s)", b1, b2); }
        if (w->has_vo) { plan_val(b1, sizeof b1, w->vo_mv, "mV", 1); plan_val(b2, sizeof b2, g->vo_mv, "mV", 1); so_kvf(&o, "Voltage Offset", C_VALUE, "%s (now %s)", b1, b2); }
        if (w->has_power) { plan_val(b1, sizeof b1, w->power_w, "W", 0); plan_val(b2, sizeof b2, g->cap_w, "W", 0); so_kvf(&o, "Power Limit", C_VALUE, "%s (now %s, factory %d W)", b1, b2, g->cap_default_w); }
        so_par(&o);
        if (rc) {
            so_t(&o, C_ORANGE, "The service would REFUSE this:");
            so_par(&o);
            so_t(&o, C_DEF, msg);
            so_par(&o);
        } else if (!p.n) {
            so_t(&o, C_DEF, p.note[0] ? p.note : "nothing to write");
            so_par(&o);
        } else {
            so_t(&o, C_DEF, "The service would write, in this order (the kernel's own commands):");
            so_par(&o);
            for (i = 0; i < p.n; i++) {
                if (p.w[i].file == BPF_OD) snprintf(path, sizeof path, "/sys/class/drm/%s/device/pp_od_clk_voltage", g->card);
                else snprintf(path, sizeof path, "/sys/class/drm/%s/device/hwmon/%s/power1_cap", g->card, g->hwmon);
                snprintf(msg, sizeof msg, "  echo '%s' > %s", p.w[i].text, path);
                so_m(&o, C_VALUE, msg); so_par(&o);
            }
            so_t(&o, C_DEF, "Then it reads every value back. If a value does not read as written, it puts the earlier values back "
                            "(never one outside its limits) and says so. If the commit resets the power limit, it writes the earlier one back.");
            so_par(&o);
            if (p.nc) {   /* amdgpu's commit sends its whole staged table, not only these values */
                char ct[400];
                bp_carry_text(p.carry, p.nc, ct, sizeof ct);
                snprintf(msg, sizeof msg, "The commit also sends the driver's other values as its table shows them now (all inside SRS's limits; "
                                          "the service checks them again right before it commits): %s.", ct);
                so_t(&o, C_DEF, msg);
                so_par(&o);
            }
            if (p.note[0]) { so_note(&o, p.note); so_par(&o); }
        }
        if (w->has_power && g->cap_default_w != BC_NONE && w->power_w > g->cap_default_w) {
            so_t(&o, C_ORANGE, "Above the factory power limit: this can overheat or damage the graphics card, its power cables and connectors, "
                               "and the power supply. A PCIe 8-pin cable is rated for 150 W, the slot for 75 W. Warranty may not cover it. "
                               "This is your decision and your responsibility.");
            so_par(&o);
        }
        if (w->has_vo && w->vo_mv < 0)
            so_note(&o, "A lower voltage can make the card unstable: the screen can freeze, programs can crash, the PC can restart and results can be silently wrong."), so_par(&o);
        so_note(&o, "This command changes nothing. Applying a change from the window or the command line comes in the next SRS 3.0 build; "
                    "until then only the GPU service's own requests change a card (see man 8 srs-burnerd).");
    }
    free(st);
    return rc ? 1 : 0;
}
