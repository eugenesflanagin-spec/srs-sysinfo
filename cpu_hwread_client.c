/* cpu_hwread_client.c - the client of srs-burnerd's CPU hardware reads (SRS 4.0 "see everything", chain C, task 9). See
 * cpu_hwread.h. SRS only: never linked into the service (it asks the service through gpu_tune.c's gtune_bd_send).
 *
 * The requests are fixed text: {"method":"cpu_pm_read"} and {"method":"umc_read","channel":N} with N a number - never an
 * address. The refusal map is gtune_cpu_co's (gpu_tune.c, 3.2), with the same words: test mode, a sandbox, no service, not
 * set up, an older service (replaced at its next start), the driver loaded after the service started (the service's own
 * sentence). In any test mode only a test socket is asked (SRS_TESTING=1 and SRS_BURNERD_SOCKET naming a socket that is not
 * the real one); otherwise nothing is asked at all (CHR_NOT_ASKED).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "cpu_hwread.h"
#include "gpu_tune.h"
#include "runenv.h"
#include "tjson.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHR_SOCKET "/run/srs-burnerd.sock"
#define CHR_WAIT_MS (800 * 4)       /* gpu_tune.c's BD_WAIT_MS * 4, as cpu_co_read: umc_read may wait 2 s for srs-root's lock */

const char *chr_state_word(int state)
{
    static const char *const w[] = { "ok", "not-asked", "no-service", "old-service", "not-here", "failed" };
    return state >= CHR_OK && state <= CHR_FAILED ? w[state] : "failed";
}

static void st_set(chr_status *st, int state, const char *code, const char *why)
{
    st->state = state;
    snprintf(st->code, sizeof st->code, "%s", code ? code : "");
    snprintf(st->why, sizeof st->why, "%s", why ? why : "");
}

/* one request to the service; 0 = an answer that says ok (*line, malloc'd: the caller frees it); -1 = st says why.
   what: the words for an older service ("the PM table", "the memory controller's registers") */
static int ask(const char *req, const char *what, int wait_ms, char **line, chr_status *st)
{
    const char *t = getenv("SRS_TESTING"), *env;
    int testing = t && !strcmp(t, "1"), rc;
    char code[48] = "", err[300] = "", m[300];
    /* any sign of a test: only a test socket - never the real service (gtune_cpu_co's markers) */
    int marker = (t && *t) || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP") || getenv("SRS_TEST_SYSFS_ROOT") ||
                 getenv("SRS_BURNERD_SOCKET");
    *line = NULL;
    memset(st, 0, sizeof *st);
    st->age_ms = -1;
    env = getenv("SRS_BURNERD_SOCKET");
    if (marker && !(testing && env && env[0] == '/' && strcmp(env, CHR_SOCKET))) {
        st_set(st, CHR_NOT_ASKED, NULL, testing ? "test mode: no test socket named, the real service is not asked"
                                                : "test mode: the real CPU is never read");
        return -1;
    }
    if (srs_runenv_get()->sandbox) {
        snprintf(m, sizeof m, "SRS runs inside the %s sandbox, so SRS's GPU service is not asked", srs_runenv_get()->sb_name);
        st_set(st, CHR_NOT_ASKED, NULL, m);
        return -1;
    }
    rc = gtune_bd_send(testing ? env : CHR_SOCKET, req, wait_ms, line);
    if (rc == -1 || rc == -2) { st_set(st, CHR_NO_SERVICE, NULL, "SRS's GPU service is not set up or not running"); return -1; }
    if (rc && wait_ms < CHR_WAIT_MS) {   /* the item's short wait: the service may still wait for srs-root's lock, or be starting */
        free(*line);
        *line = NULL;
        snprintf(m, sizeof m, "SRS's GPU service did not answer within %.1f s (srs-root may be reading the memory controller, or the "
                 "service is just starting); try again in a few seconds", wait_ms / 1000.0);
        st_set(st, CHR_FAILED, "timeout", m);
        return -1;
    }
    if (rc) { free(*line); *line = NULL; st_set(st, CHR_FAILED, NULL, "SRS's GPU service did not answer in time"); return -1; }
    if (tj_true(tj_key(*line, "ok"))) return 0;
    tj_text(tj_key(*line, "error"), err, sizeof err);
    tj_text(tj_key(*line, "code"), code, sizeof code);
    if (!strcmp(code, "not-allowed") || !strcmp(code, "not-set-up") || !strcmp(code, "bad-settings"))
        st_set(st, CHR_NO_SERVICE, code, err[0] ? err : "SRS's GPU service does not serve this user");
    else if (strstr(err, "unknown method")) {   /* an older service: it cannot make this read yet (it is replaced at its next start) */
        snprintf(m, sizeof m, "the SRS GPU service running is an older one that cannot read %s; it is replaced at its next start", what);
        st_set(st, CHR_OLD_SERVICE, code, m);
    } else if (!strcmp(code, "not-here") || !strcmp(code, "no-driver"))
        st_set(st, CHR_NOT_HERE, code, err[0] ? err : "not available on this PC");
    else st_set(st, CHR_FAILED, code, err[0] ? err : "SRS's GPU service refused");   /* busy, read-only, read-failed, ... */
    free(*line);
    *line = NULL;
    return -1;
}

static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

/* "0x..." (at most 8 hex digits) -> *v; 0 = read */
static int hex32(const char *s, unsigned *v)
{
    unsigned x = 0;
    int k = 0, h;
    if (s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return -1;
    for (s += 2; *s && k < 9; s++, k++) { if ((h = hexv(*s)) < 0) return -1; x = x << 4 | (unsigned)h; }
    if (!k || k > 8 || *s) return -1;
    *v = x;
    return 0;
}

int chr_pm_read(unsigned *ver, float *t, int max, int *n, chr_status *st)
{
    char *line = NULL, vs[16] = "";
    const char *res, *fl;
    int nn = -1, age = -1, i;
    *n = 0;
    *ver = 0;
    if (ask("{\"method\":\"cpu_pm_read\"}\n", "the PM table", CHR_WAIT_MS, &line, st)) return -1;
    res = tj_key(line, "result");
    fl = res ? tj_key(res, "floats") : NULL;
    if (!res || !tj_text(tj_key(res, "version"), vs, sizeof vs) || hex32(vs, ver) || tj_num(tj_key(res, "n"), &nn) == 0 || nn < 0 ||
        !fl || *fl != '"') {
        st_set(st, CHR_FAILED, NULL, "SRS's GPU service gave an answer SRS does not understand");
        free(line);
        return -1;
    }
    (void)tj_num(tj_key(res, "age_ms"), &age);
    fl++;   /* the hex text: 8 digits per float, its bytes in the table's order */
    for (i = 0; i < nn && i < max; i++) {
        unsigned char b[4];
        int k;
        for (k = 0; k < 4; k++) {
            int hi = hexv(fl[8 * i + 2 * k]), lo = hi < 0 ? -1 : hexv(fl[8 * i + 2 * k + 1]);
            if (hi < 0 || lo < 0) { st_set(st, CHR_FAILED, NULL, "SRS's GPU service gave a PM table SRS does not understand"); free(line); return -1; }
            b[k] = (unsigned char)(hi << 4 | lo);
        }
        memcpy(&t[i], b, 4);
    }
    *n = i;
    st->age_ms = age >= 0 ? age : 0;
    free(line);
    return 0;
}

int chr_umc_read(int channel, chr_umc *out, chr_status *st) { return chr_umc_read_within(channel, CHR_WAIT_MS, out, st); }

int chr_umc_read_within(int channel, int wait_ms, chr_umc *out, chr_status *st)
{
    char req[64], *line = NULL, w[16];
    const char *res, *regs;
    int nr, i, ch = -1, nch = 0, age = -1;
    const chr_umc_reg *R = chr_umc_named(&nr);
    memset(out, 0, sizeof *out);
    out->channel = channel;
    if (channel < 0 || channel >= CHR_UMC_MAXCH) {
        memset(st, 0, sizeof *st);
        st->age_ms = -1;
        st_set(st, CHR_FAILED, NULL, "no such memory channel");
        return -1;
    }
    snprintf(req, sizeof req, "{\"method\":\"umc_read\",\"channel\":%d}\n", channel);
    if (ask(req, "the memory controller's registers", wait_ms > 0 && wait_ms < CHR_WAIT_MS ? wait_ms : CHR_WAIT_MS, &line, st)) return -1;
    res = tj_key(line, "result");
    regs = res ? tj_key(res, "regs") : NULL;
    if (!regs || tj_num(tj_key(res, "channel"), &ch) == 0 || ch != channel) {
        st_set(st, CHR_FAILED, NULL, "SRS's GPU service gave an answer SRS does not understand");
        free(line);
        return -1;
    }
    (void)tj_num(tj_key(res, "channels"), &nch);
    (void)tj_num(tj_key(res, "age_ms"), &age);
    /* only named offsets are taken, in chr_umc_named() order; anything else the answer holds is left out */
    for (i = 0; i < nr && out->n < CHR_UMC_MAX; i++) {
        const char *e = tj_at(regs, i);
        unsigned off = 0, v = 0;
        if (!e) break;
        if (!tj_text(tj_key(e, "off"), w, sizeof w) || hex32(w, &off) || off != R[i].off) continue;
        out->off[out->n] = off;
        if (tj_true(tj_key(e, "unstable"))) out->ok[out->n] = 0;
        else if (tj_text(tj_key(e, "v"), w, sizeof w) && !hex32(w, &v)) { out->v[out->n] = v; out->ok[out->n] = 1; }
        else continue;
        out->n++;
    }
    out->nch = nch > 0 && nch <= CHR_UMC_MAXCH ? nch : 0;
    out->age_ms = age >= 0 ? age : 0;
    st->age_ms = out->age_ms;
    free(line);
    return 0;
}
