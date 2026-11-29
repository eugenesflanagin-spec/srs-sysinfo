/* SPDX-License-Identifier: GPL-3.0-or-later */
/* lact_api.c - "Apply through LACT": LACT's own daemon API over its socket (see lact_api.h). Requests are built here
 * from fixed words and values SRS checked; a string from LACT (an id, a profile name) is only ever passed back to LACT
 * JSON-escaped. Every answer is read with the bounded reader tjson.c; nothing that LACT says is trusted further than
 * "status" ok with the shape SRS expects.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "lact_api.h"
#include "gpu_tune.h"
#include "tjson.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define LA_MAX_REPLY (1024 * 1024)  /* one answer line: far more than a card's settings */
#define LA_WAIT_MS 5000             /* (third Fable check L7) for a whole read (four requests), a change or a confirmation */

int la_version_ok(const char *v) { return v && !strncmp(v, "0.10.", 5) && v[5] >= '0' && v[5] <= '9'; }

int la_socket(char *path, size_t n, char *why, size_t wn)
{
    const char *t = getenv("SRS_TESTING"), *s = getenv("SRS_TEST_LACTD_SOCKET"), *r = getenv("SRS_TEST_SYSFS_ROOT");
    /* (third Fable check L6) the test socket ONLY with SRS_TESTING=1 AND a made-up root; the real socket only when no
       test setting is there at all: any other mix (SRS_TESTING=yes, a made-up root alone - which the card readers take
       on their own -, a test socket alone) is refused, so a made-up card is never checked against the real LACT */
    if (t && !strcmp(t, "1") && gtune_test_root()[0]) {   /* a test never talks to the real LACT */
        char *rs, *rr;
        int real;
        if (!s || s[0] != '/') {
            snprintf(why, wn, "test mode: LACT's real socket is never used (no test socket named)");
            return -1;
        }
        rs = realpath(s, NULL);
        if (!rs) {   /* (not there: its folder's real path and its name, so "/proc/self/root/run/lactd.sock" is caught too) */
            const char *sl = strrchr(s, '/');
            char dir[4096], *rd;
            snprintf(dir, sizeof dir, "%.*s", (int)(sl - s), s);
            if ((rd = realpath(dir[0] ? dir : "/", NULL))) {
                if (asprintf(&rs, "%s/%s", strcmp(rd, "/") ? rd : "", sl + 1) < 0) rs = NULL;
                free(rd);
            }
        }
        rr = realpath(LA_SOCKET, NULL);
        real = !strcmp(s, LA_SOCKET) || (rs && !strcmp(rs, LA_SOCKET)) || (rs && rr && !strcmp(rs, rr));
        free(rs);
        free(rr);
        if (real) { snprintf(why, wn, "test mode: the test socket is LACT's real socket - not used"); return -1; }
        snprintf(path, n, "%s", s);
        return 0;
    }
    if (t || (r && r[0]) || s) {
        snprintf(why, wn, "test settings are set (SRS_TESTING, SRS_TEST_SYSFS_ROOT or SRS_TEST_LACTD_SOCKET), so LACT's real socket is not "
                          "used: a test needs SRS_TESTING=1, a made-up root and a test socket");
        return -1;
    }
    snprintf(path, n, "%s", LA_SOCKET);
    return 0;
}

int la_socket_owner_ok(const char *path, char *why, size_t wn)
{
    struct stat sb;
    if (lstat(path, &sb)) {
        snprintf(why, wn, "LACT's service does not answer (%s: %s)", path, strerror(errno));
        return 0;
    }
    if (!S_ISSOCK(sb.st_mode)) { snprintf(why, wn, "%s is not a socket, so it is not LACT's service: SRS does not talk to it", path); return 0; }
    if (sb.st_uid != 0) {
        snprintf(why, wn, "%s is not owned by root (its owner is user id %u), as LACT's own socket is: SRS does not talk to it", path, (unsigned)sb.st_uid);
        return 0;
    }
    return 1;
}

static long long ms_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* one request line, one answer line (malloc'd, without its newline), by the time end (ms_now). 0 = an answer; -1 = none
   (why) */
static int la_call(const char *req, char **ans, long long end, char *why, size_t wn)
{
    char path[108];
    struct sockaddr_un a;
    int fd;
    size_t len = 0, cap = 4096, rl = strlen(req), off = 0;
    char *b;
    *ans = NULL;
    if (la_socket(path, sizeof path, why, wn)) return -1;
    if (!strcmp(path, LA_SOCKET) && !la_socket_owner_ok(path, why, wn)) return -1;   /* (L6) the real one: root's, as LACT's */
    if ((fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)) < 0) { snprintf(why, wn, "no socket (%s)", strerror(errno)); return -1; }
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%s", path);
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) {
        int e = errno;
        close(fd);
        if (e == ENOENT || e == ECONNREFUSED) snprintf(why, wn, "LACT's service does not answer (%s: %s)", path, strerror(e));
        else if (e == EACCES || e == EPERM) snprintf(why, wn, "LACT's service does not let this user in (%s: %s) - LACT allows the users of its "
                                                     "admin_group (in LACT's own settings) only", path, strerror(e));
        else snprintf(why, wn, "LACT's service cannot be reached (%s: %s)", path, strerror(e));
        return -1;
    }
    while (off < rl + 1) {   /* the request and its newline */
        struct pollfd p = { fd, POLLOUT, 0 };
        ssize_t w;
        if (poll(&p, 1, (int)(end - ms_now() > 0 ? end - ms_now() : 0)) <= 0) { close(fd); snprintf(why, wn, "LACT's service did not take the request in time"); return -1; }
        w = off < rl ? send(fd, req + off, rl - off, MSG_NOSIGNAL) : send(fd, "\n", 1, MSG_NOSIGNAL);
        if (w <= 0) { close(fd); snprintf(why, wn, "LACT's service closed the connection (%s)", w < 0 ? strerror(errno) : "no answer"); return -1; }
        off += (size_t)w;
    }
    b = malloc(cap);
    if (!b) { close(fd); snprintf(why, wn, "out of memory"); return -1; }
    for (;;) {
        struct pollfd p = { fd, POLLIN, 0 };
        ssize_t r;
        char *nl;
        if (poll(&p, 1, (int)(end - ms_now() > 0 ? end - ms_now() : 0)) <= 0) { snprintf(why, wn, "LACT's service did not answer in time"); break; }
        if (len + 4096 + 1 > cap) {
            char *nb;
            if (cap >= LA_MAX_REPLY) { snprintf(why, wn, "LACT's answer is too long"); break; }
            if (!(nb = realloc(b, cap * 2))) { snprintf(why, wn, "out of memory"); break; }
            b = nb;
            cap *= 2;
        }
        r = recv(fd, b + len, cap - len - 1, 0);
        if (r <= 0) {   /* (third Fable check L4) LACT ends every answer with its newline: without it the answer is cut off */
            if (len) snprintf(why, wn, "LACT's answer was cut off (the connection closed before its end)");
            else snprintf(why, wn, "LACT's service closed the connection without an answer");
            break;
        }
        len += (size_t)r;
        b[len] = 0;
        if ((nl = memchr(b, '\n', len))) { *nl = 0; close(fd); *ans = b; return 0; }
    }
    close(fd);
    free(b);
    return -1;
}

/* the answer's data, when its status is "ok" (else NULL; why = LACT's own words when it gave some). LACT 0.10.1 answers
   {"status":"ok","data":...} or {"status":"error","data":{"description":"...","source":{...} or null}} (lact-schema
   response.rs: serde_error::Error); the answer must be ONE whole JSON object (third Fable check L4) */
static const char *la_data(const char *ans, char *why, size_t wn)
{
    char st[16] = "", msg[400] = "", inner[400] = "";
    const char *d, *e, *src;
    int depth;
    if (!ans || *tj_ws(ans) != '{' || !(e = tj_skip(ans, 0)) || *tj_ws(e) || !tj_text(tj_key(ans, "status"), st, sizeof st)) {
        snprintf(why, wn, "LACT's answer is not one SRS understands (another LACT version?)");
        return NULL;
    }
    d = tj_key(ans, "data");
    if (strcmp(st, "ok") || !d) {
        /* (third Fable check L3) an error object: its "description", and the innermost "source"'s description (the cause) */
        if (d && !tj_text(d, msg, sizeof msg) && !tj_text(tj_key(d, "description"), msg, sizeof msg)) snprintf(msg, sizeof msg, "%.300s", d);
        for (src = d ? tj_key(d, "source") : NULL, depth = 0; src && *tj_ws(src) == '{' && depth < 16; src = tj_key(src, "source"), depth++)
            if (!tj_text(tj_key(src, "description"), inner, sizeof inner)) break;
        if (inner[0] && strcmp(inner, msg)) snprintf(why, wn, "LACT refused: %s: %s", msg[0] ? msg : st, inner);
        else snprintf(why, wn, "LACT refused: %s", msg[0] ? msg : st);
        return NULL;
    }
    return d;
}

/* s as a JSON string (quotes, escapes; control characters dropped) */
static void js(char *b, size_t n, const char *s)
{
    size_t o = 0;
    if (n < 3) { if (n) b[0] = 0; return; }
    b[o++] = '"';
    for (; *s && o + 3 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20) continue;
        if (c == '"' || c == '\\') { if (o + 4 >= n) break; b[o++] = '\\'; }
        b[o++] = (char)c;
    }
    b[o++] = '"';
    b[o] = 0;
}

void la_card_id(unsigned vid, unsigned did, unsigned svid, unsigned sdid, const char *pci, char *b, size_t n)
{
    snprintf(b, n, "%04X:%04X-%04X:%04X-%s", vid & 0xffff, did & 0xffff, svid & 0xffff, sdid & 0xffff, pci ? pci : "");
}

void la_config_values(const char *cfg, int v[LA_N])
{
    int x;
    v[LA_VO] = tj_num(tj_key(cfg, "voltage_offset"), &x) ? x : LA_NONE;
    v[LA_SCLK] = tj_num(tj_key(tj_key(cfg, "gpu_clock_offsets"), "0"), &x) ? x : LA_NONE;
    v[LA_MCLK] = tj_num(tj_key(cfg, "max_memory_clock"), &x) ? x : LA_NONE;
    v[LA_POWER] = tj_num(tj_key(cfg, "power_cap"), &x) ? x : LA_NONE;
}

void la_free(la_card *c) { if (c) { free(c->config); c->config = NULL; } }

int la_read(const char *id, la_card *c, char *why, size_t n)
{
    char *ans = NULL, req[300], jid[200], t[96];
    const char *d, *e;
    int i, found = 0;
    long long end = ms_now() + LA_WAIT_MS;   /* (L7) one time limit for the whole read */
    memset(c, 0, sizeof *c);
    for (i = 0; i < LA_N; i++) c->v[i] = LA_NONE;
    if (la_call("{\"command\":\"system_info\"}", &ans, end, why, n)) return -1;
    if (!(d = la_data(ans, why, n)) || !tj_text(tj_key(d, "version"), c->version, sizeof c->version)) {
        if (d) snprintf(why, n, "LACT did not say its version");
        free(ans);
        return -1;
    }
    free(ans);
    if (!la_version_ok(c->version)) { snprintf(why, n, "this LACT version (%s) is not supported yet: SRS talks to LACT 0.10 only", c->version); return -1; }
    if (la_call("{\"command\":\"list_devices\"}", &ans, end, why, n)) return -1;
    if (!(d = la_data(ans, why, n))) { free(ans); return -1; }
    for (i = 0; (e = tj_at(d, i)); i++)
        if (tj_text(tj_key(e, "id"), t, sizeof t) && !strcasecmp(t, id)) {
            snprintf(c->id, sizeof c->id, "%s", t);
            if (!tj_text(tj_key(e, "name"), c->name, sizeof c->name)) c->name[0] = 0;
            found = 1;
            break;
        }
    free(ans);
    if (!found) { snprintf(why, n, "LACT does not list this card (%s)", id); return -1; }
    if (la_call("{\"command\":\"list_profiles\",\"args\":{\"include_state\":false}}", &ans, end, why, n)) return -1;
    if (!(d = la_data(ans, why, n))) { free(ans); return -1; }
    if (!tj_text(tj_key(d, "current_profile"), c->profile, sizeof c->profile)) c->profile[0] = 0;   /* null = LACT's main settings */
    c->auto_switch = tj_true(tj_key(d, "auto_switch"));
    free(ans);
    js(jid, sizeof jid, c->id);
    snprintf(req, sizeof req, "{\"command\":\"get_gpu_config\",\"args\":{\"id\":%s}}", jid);
    if (la_call(req, &ans, end, why, n)) return -1;
    if (!(d = la_data(ans, why, n))) { free(ans); return -1; }
    d = tj_ws(d);
    if (*d != '{' || !(e = tj_skip(d, 0))) { snprintf(why, n, "LACT has no settings for this card yet (set it up in LACT once)"); free(ans); return -1; }
    c->config = strndup(d, (size_t)(e - d));
    free(ans);
    if (!c->config) { snprintf(why, n, "out of memory"); return -1; }
    la_config_values(c->config, c->v);
    return 0;
}

/* doc (malloc) with key's value in the object at doc set to val: replaced in place, or added at its end */
static int put_key(char **doc, const char *key, const char *val)
{
    const char *v = tj_key(*doc, key), *end, *o = tj_ws(*doc);
    char *nd;
    size_t pre, post;
    if (*o != '{' || !(end = tj_skip(o, 0))) return -1;
    if (v) {
        const char *ve = tj_skip(v, 0);
        if (!ve) return -1;
        pre = (size_t)(v - *doc);
        post = strlen(ve);
        if (!(nd = malloc(pre + strlen(val) + post + 1))) return -1;
        memcpy(nd, *doc, pre);
        strcpy(nd + pre, val);
        strcpy(nd + pre + strlen(val), ve);
    } else {   /* before the object's closing brace */
        int empty = *tj_ws(o + 1) == '}';
        pre = (size_t)(end - 1 - *doc);
        if (!(nd = malloc(strlen(*doc) + strlen(key) + strlen(val) + 8))) return -1;
        memcpy(nd, *doc, pre);
        sprintf(nd + pre, "%s\"%s\":%s%s", empty ? "" : ",", key, val, end - 1);
    }
    free(*doc);
    *doc = nd;
    return 0;
}

int la_config_with(const char *config, const int v[LA_N], char **out)
{
    char *d = strdup(config ? config : ""), num[32];
    const char *o;
    *out = NULL;
    if (!d) return -1;
    o = tj_ws(d);
    if (*o != '{' || !tj_skip(o, 0)) { free(d); return -1; }
    if (v[LA_VO] != LA_NONE) { snprintf(num, sizeof num, "%d", v[LA_VO]); if (put_key(&d, "voltage_offset", num)) goto bad; }
    if (v[LA_SCLK] != LA_NONE) {   /* the map keeps its other P-states; "0" is the core clock offset */
        const char *m = tj_key(d, "gpu_clock_offsets");
        const char *me = m ? tj_skip(m, 0) : NULL;
        if (m && me && *tj_ws(m) == '{') {
            char *map = strndup(m, (size_t)(me - m));
            snprintf(num, sizeof num, "%d", v[LA_SCLK]);
            if (!map || put_key(&map, "0", num) || put_key(&d, "gpu_clock_offsets", map)) { free(map); goto bad; }
            free(map);
        } else {
            snprintf(num, sizeof num, "{\"0\":%d}", v[LA_SCLK]);
            if (put_key(&d, "gpu_clock_offsets", num)) goto bad;
        }
    }
    if (v[LA_MCLK] != LA_NONE) { snprintf(num, sizeof num, "%d", v[LA_MCLK]); if (put_key(&d, "max_memory_clock", num)) goto bad; }
    if (v[LA_POWER] != LA_NONE) { snprintf(num, sizeof num, "%d.0", v[LA_POWER]); if (put_key(&d, "power_cap", num)) goto bad; }
    *out = d;
    return 0;
bad:
    free(d);
    return -1;
}

int la_confirm(int keep, char *why, size_t n)
{
    char *ans = NULL, w[600];
    const char *d;
    int rc;
    /* (third Fable check H1) ConfirmPendingConfig(ConfirmCommand) is a newtype variant, and ConfirmCommand is
       #[serde(tag = "command")]: its args are an OBJECT, {"command":"confirm"} - LACT 0.10.1 refuses a bare word
       ("invalid type: string, expected internally tagged enum ConfirmCommand") */
    if (la_call(keep ? "{\"command\":\"confirm_pending_config\",\"args\":{\"command\":\"confirm\"}}"
                     : "{\"command\":\"confirm_pending_config\",\"args\":{\"command\":\"revert\"}}",
                &ans, ms_now() + LA_WAIT_MS, why, n)) return -1;
    d = la_data(ans, w, sizeof w);
    if (d) rc = 0;
    else if (strcasestr(w, "No pending config changes")) { rc = 1; snprintf(why, n, "%s", w); }   /* the timer ran out first */
    else { rc = -1; snprintf(why, n, "%s", w); }
    free(ans);
    return rc;
}

/* is this answer LACT's error answer ({"status":"error", ...}): LACT refused, so nothing of SRS's waits in LACT */
static int la_is_error(const char *ans)
{
    char st[16];
    const char *e;
    return ans && *tj_ws(ans) == '{' && (e = tj_skip(ans, 0)) && !*tj_ws(e) && tj_text(tj_key(ans, "status"), st, sizeof st) && !strcmp(st, "error");
}

int la_set(const char *id, const char *config, int *timer_s, char *why, size_t n)
{
    char jid[200], *req, *ans = NULL, w[300];
    const char *d;
    size_t rl;
    int t;
    *timer_s = -1;
    js(jid, sizeof jid, id);
    rl = strlen(config) + strlen(jid) + 80;
    if (!(req = malloc(rl))) { snprintf(why, n, "out of memory"); return -1; }
    snprintf(req, rl, "{\"command\":\"set_gpu_config\",\"args\":{\"id\":%s,\"config\":%s}}", jid, config);
    if (la_call(req, &ans, ms_now() + LA_WAIT_MS, why, n)) {
        /* (third Fable check L2) no answer: not known whether LACT took it. SRS sends no revert (a revert could cancel a
           change of another program that waits in LACT); LACT's own timer puts it back if it took it */
        free(req);
        return -2;
    }
    free(req);
    if (!(d = la_data(ans, why, n))) {
        int refused = la_is_error(ans);
        free(ans);
        if (!refused) return -2;   /* an answer SRS does not understand: as no answer (no revert) */
        /* LACT refused: nothing of SRS's waits in LACT - no revert (L2). LACT refuses a change while another one waits for
           ITS confirmation (handler.rs edit_gpu_config): that one is another program's, never SRS's */
        if (strstr(why, "There is an unconfirmed configuration change pending"))
            snprintf(why, n, "LACT has an unconfirmed change pending from another program; confirm or cancel it in LACT first");
        return -1;
    }
    if (tj_num(d, &t) && t >= 0 && t <= 3600) *timer_s = t;
    else if (*tj_ws(d) != 'n') {   /* LACT took it ("ok"), but its answer is neither a number of seconds nor null: revert */
        snprintf(why, n, "LACT's answer to the change is not one SRS understands (%.120s)", d);
        free(ans);
        la_confirm(0, w, sizeof w);
        return -3;
    }
    free(ans);
    return 0;
}
