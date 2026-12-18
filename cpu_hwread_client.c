/* cpu_hwread_client.c - the client of srs-burnerd's CPU hardware reads (SRS 4.0 "see everything", chain C, task 9). See
 * cpu_hwread.h. SRS only: never linked into the service (it asks the service through gpu_tune.c's gtune_bd_send).
 *
 * The requests are fixed text: {"method":"cpu_pm_read"}, {"method":"msr_read"[,"msr":"0x.."]} (task 10; only an MSR of the
 * allow-list), {"method":"umc_read","channel":N} with N a number and {"method":"ec_read"} (task 11) - never an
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

#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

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
        if (!strcmp(what, "MSRs"))   /* (task 10: an MSR read waits for no lock; only a starting or busy service is slow) */
            snprintf(m, sizeof m, "SRS's GPU service did not answer within %.1f s (it may be just starting); try again in a few seconds",
                     wait_ms / 1000.0);
        else if (!strcmp(what, "the EC"))   /* (task 11: 256 EC transactions can take a moment; the service keeps the reading) */
            snprintf(m, sizeof m, "SRS's GPU service did not answer within %.1f s (reading the EC's 256 registers can take a moment, or the "
                     "service is just starting); try again in a second", wait_ms / 1000.0);
        else if (!strcmp(what, "the NVMe power states"))   /* (4.2.2: the service answers within about 0.7 s whatever the drives do) */
            snprintf(m, sizeof m, "SRS's GPU service did not answer within %.1f s (it may be just starting); try again in a few seconds",
                     wait_ms / 1000.0);
        else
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

/* 4.2.2: the NVMe power states. Unlike the other reads the answer has no "result" wrapper: {"ok":true,"age_ms":N,"nvme":[{"ctrl":
   "nvme0","ok":true,"ps":3,"npss":4,"max_w":0.05,"nonop":false}, {"ctrl":"nvme1","ok":false,"why":"..."}]}; max_w and nonop may
   be null (never invented) */
static int nvme_ps_read_within(int wait_ms, chr_nvme_ps *rows, int max, int *n, long *age_ms, chr_status *st)
{
    char *line = NULL;
    const char *arr, *e;
    int i, k = 0, age = -1;
    *n = 0;
    if (age_ms) *age_ms = -1;
    if (wait_ms <= 0 || wait_ms > CHR_WAIT_MS) wait_ms = CHR_WAIT_MS;
    if (ask("{\"method\":\"nvme_ps_read\"}\n", "the NVMe power states", wait_ms, &line, st)) return -1;
    arr = tj_key(line, "nvme");
    if (!arr || *arr != '[') {
        st_set(st, CHR_FAILED, NULL, "SRS's GPU service gave an answer SRS does not understand");
        free(line);
        return -1;
    }
    (void)tj_num(tj_key(line, "age_ms"), &age);
    for (i = 0; k < max && (e = tj_at(arr, i)) != NULL; i++) {
        chr_nvme_ps *r = &rows[k];
        const char *mw, *no;
        double d = 0;
        memset(r, 0, sizeof *r);
        r->max_w = -1;
        r->nonop = -1;
        if (!tj_text(tj_key(e, "ctrl"), r->ctrl, sizeof r->ctrl) || strncmp(r->ctrl, "nvme", 4)) continue;
        r->ok = tj_true(tj_key(e, "ok"));
        if (!r->ok) tj_text(tj_key(e, "why"), r->why, sizeof r->why);   /* (final review M4: shown as "n/a (<why>)") */
        if (r->ok && (tj_num(tj_key(e, "ps"), &r->ps) == 0 || r->ps < 0 || r->ps > 31)) r->ok = 0;
        if (r->ok) {
            mw = tj_key(e, "max_w");
            if (mw && mw[0] != 'n' && tj_decimal(tj_ws(mw), &d) != tj_ws(mw) && d > 0) r->max_w = d;   /* null = none stated */
            no = tj_key(e, "nonop");
            if (tj_true(no)) r->nonop = 1;
            else if (no && !strncmp(tj_ws(no), "false", 5)) r->nonop = 0;   /* null stays -1 */
        }
        k++;
    }
    *n = k;
    st->age_ms = age >= 0 ? age : 0;
    if (age_ms) *age_ms = st->age_ms;
    free(line);
    return 0;
}

int chr_nvme_ps_read(chr_nvme_ps *rows, int max, int *n, long *age_ms, chr_status *st)
{
    return nvme_ps_read_within(CHR_WAIT_MS, rows, max, n, age_ms, st);
}

void chr_nvme_ps_fmt(int ps, double max_w, int nonop, char *out, size_t n)
{
    char w[24] = "";
    int o;
    if (max_w > 0) {
        double t1 = floor(max_w * 10 + 0.5) / 10, t2 = floor(max_w * 100 + 0.5) / 100;
        if (max_w >= 1.0 && fabs(max_w - t1) < 1e-6) snprintf(w, sizeof w, "%.1f", max_w);
        else if (fabs(max_w - t2) < 1e-6) snprintf(w, sizeof w, "%.2f", max_w);
        else snprintf(w, sizeof w, "%.4f", max_w);
    }
    o = snprintf(out, n, "PS%d", ps);
    if (w[0] && o >= 0 && (size_t)o < n) o += snprintf(out + o, n - (size_t)o, ", up to %s W", w);
    if (nonop == 1 && o >= 0 && (size_t)o < n) snprintf(out + o, n - (size_t)o, " (sleeping)");
}

void chr_nvme_na_fmt(const char *why, char *out, size_t n)
{
    int k = (int)strlen(why);
    if (k <= 60) { snprintf(out, n, "n/a (%s)", why); return; }
    for (k = 60; k > 0 && why[k - 1] == ' '; k--) { }
    snprintf(out, n, "n/a (%.*s\u2026)", k, why);
}

/* R1: one answer for the whole process, asked at most once per CHR_NVME_ITEM_MS (a report renders [stornvme] and [secnvme], each
   with several drives: one ask). No answer is kept for the same time, so a refused or missing service is not asked in a loop either */
static struct {
    pthread_mutex_t mu;
    int asked, ok, n;
    long long at;
    chr_nvme_ps rows[32];
} nvi = { .mu = PTHREAD_MUTEX_INITIALIZER };

static long long chr_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int chr_nvme_ps_item(const char *ctrl, int wait_ms, char *out, size_t n)
{
    int i, r = -1;
    long long now = chr_mono_ms();
    pthread_mutex_lock(&nvi.mu);
    if (!nvi.asked || now - nvi.at >= CHR_NVME_ITEM_MS) {
        chr_status st;
        int k = 0;
        nvi.ok = nvme_ps_read_within(wait_ms, nvi.rows, 32, &k, NULL, &st) == 0 && st.state == CHR_OK;
        nvi.n = nvi.ok ? k : 0;
        nvi.asked = 1;
        nvi.at = chr_mono_ms();
    }
    for (i = 0; i < nvi.n; i++) {
        const chr_nvme_ps *x = &nvi.rows[i];
        if (strcmp(x->ctrl, ctrl)) continue;
        if (x->ok) chr_nvme_ps_fmt(x->ps, x->max_w, x->nonop, out, n);
        else if (x->why[0]) chr_nvme_na_fmt(x->why, out, n);
        else break;
        r = 0;
        break;
    }
    pthread_mutex_unlock(&nvi.mu);
    return r;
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

/* ------------------------------------------------------------------ msr_read (task 10) */
/* "0x" + 1 .. 16 hex digits -> *v; 0 = read */
static int hex64(const char *s, unsigned long long *v)
{
    unsigned long long x = 0;
    int k = 0, h;
    if (s[0] != '0' || s[1] != 'x') return -1;
    for (s += 2; *s && k < 17; s++, k++) { if ((h = hexv(*s)) < 0) return -1; x = x << 4 | (unsigned)h; }
    if (!k || k > 16 || *s) return -1;
    *v = x;
    return 0;
}

/* one row of an answer ({"msr":..,"name":..,"cpus":[..]}) into r: 0 = taken; -1 = not understood. want: the MSR expected */
static int msr_take(const char *e, unsigned want, chr_msr *r)
{
    char w[24];
    unsigned m = 0;
    const char *cpus = e ? tj_key(e, "cpus") : NULL;
    int i;
    memset(r, 0, sizeof *r);
    if (!cpus || !tj_text(tj_key(e, "msr"), w, sizeof w) || hex32(w, &m) || m != want) return -1;
    r->msr = m;
    snprintf(r->name, sizeof r->name, "%s", chr_msr_name(m) ? chr_msr_name(m) : "");   /* SRS's own name, not the answer's */
    for (i = 0; i < CHR_MSR_CPUS; i++) {
        const char *c = tj_at(cpus, i);
        char vs[24];
        int cpu = -1;
        if (!c) break;
        if (!tj_num(tj_key(c, "cpu"), &cpu) || cpu < 0 || cpu >= CHR_MSR_CPUS) return -1;
        r->cpu[r->ncpu] = cpu;
        r->ok[r->ncpu] = tj_text(tj_key(c, "value"), vs, sizeof vs) && !hex64(vs, &r->v[r->ncpu]);
        r->ncpu++;
    }
    return 0;
}

/* one MSR (msr != 0) into *r, waiting at most wait_ms */
static int msr_one(unsigned msr, int wait_ms, chr_msr *r, chr_status *st)
{
    char req[80], *line = NULL;
    snprintf(req, sizeof req, "{\"method\":\"msr_read\",\"msr\":\"0x%08X\"}\n", msr);
    if (ask(req, "MSRs", wait_ms, &line, st)) return -1;
    if (msr_take(tj_key(line, "result"), msr, r)) {
        st_set(st, CHR_FAILED, NULL, "SRS's GPU service gave an answer SRS does not understand");
        free(line);
        return -1;
    }
    {   /* fix round 1: the service's one-read-a-second-per-user cache says how old the values are */
        int age = -1;
        st->age_ms = tj_num(tj_key(tj_key(line, "result"), "age_ms"), &age) && age >= 0 ? age : 0;
    }
    free(line);
    return 0;
}

int chr_msr_read(unsigned msr, chr_msr *out, int max, int *n, chr_status *st) { return chr_msr_read_within(msr, CHR_WAIT_MS, out, max, n, st); }

int chr_msr_read_within(unsigned msr, int wait_ms, chr_msr *out, int max, int *n, chr_status *st)
{
    char *line = NULL;
    const chr_msr_range *L;
    const char *res, *rows;
    int nl = 0, i, k, oldest;
    *n = 0;
    memset(st, 0, sizeof *st);
    st->age_ms = -1;
    if (max < 1) { st_set(st, CHR_FAILED, NULL, "no room for an answer"); return -1; }
    if (wait_ms <= 0 || wait_ms > CHR_WAIT_MS) wait_ms = CHR_WAIT_MS;
    if (msr) {   /* one MSR: refused here, without asking, when it is not on the list (the service refuses it too) */
        if (!chr_msr_allowed(msr)) { st_set(st, CHR_FAILED, "bad-request", "not an MSR SRS reads"); return -1; }
        if (msr_one(msr, wait_ms, &out[0], st)) return -1;
        *n = 1;
        return 0;
    }
    L = chr_msr_list(&nl);
    if (!ask("{\"method\":\"msr_read\"}\n", "MSRs", wait_ms, &line, st)) {   /* the named list in one answer */
        res = tj_key(line, "result");
        rows = res ? tj_key(res, "msrs") : NULL;
        for (i = k = 0; rows && i < nl && k < max; i++) {
            if (L[i].lo != L[i].hi) continue;
            if (msr_take(tj_at(rows, k), L[i].lo, &out[k])) { rows = NULL; break; }
            k++;
        }
        {
            int age = -1;
            st->age_ms = res && tj_num(tj_key(res, "age_ms"), &age) && age >= 0 ? age : 0;
        }
        free(line);
        if (!rows) { st_set(st, CHR_FAILED, NULL, "SRS's GPU service gave an answer SRS does not understand"); return -1; }
        *n = k;
        return 0;
    }
    if (strcmp(st->code, "too-long")) return -1;   /* no service, an older one, not set up here, ...: said once */
    /* too many CPUs for one answer: one request per named MSR, stopping at the first refusal */
    for (i = k = 0, oldest = 0; i < nl && k < max; i++) {
        if (L[i].lo != L[i].hi) continue;
        if (msr_one(L[i].lo, wait_ms, &out[k], st)) { *n = 0; return -1; }
        if (st->age_ms > oldest) oldest = st->age_ms;
        k++;
    }
    *n = k;
    st->age_ms = oldest;
    return 0;
}

/* ------------------------------------------------------------------ ec_read (task 11) */
int chr_ec_read(chr_ec *out, chr_status *st) { return chr_ec_read_within(CHR_WAIT_MS, out, st); }

int chr_ec_read_within(int wait_ms, chr_ec *out, chr_status *st)
{
    char *line = NULL;
    const char *res, *b;
    int i, age = -1;
    memset(out, 0, sizeof *out);
    out->write_support = -1;
    if (wait_ms <= 0 || wait_ms > CHR_WAIT_MS) wait_ms = CHR_WAIT_MS;
    if (ask("{\"method\":\"ec_read\"}\n", "the EC", wait_ms, &line, st)) return -1;
    res = tj_key(line, "result");
    b = res ? tj_key(res, "bytes") : NULL;
    if (!b || *b != '"') goto bad;
    for (i = 0; i < 256; i++) {   /* exactly 512 hex digits, then the closing quote */
        int hi = hexv(b[1 + 2 * i]), lo = hi < 0 ? -1 : hexv(b[2 + 2 * i]);
        if (hi < 0 || lo < 0) goto bad;
        out->b[i] = (unsigned char)(hi << 4 | lo);
    }
    if (b[513] != '"') goto bad;
    {
        const char *w = tj_key(res, "write_support");
        out->write_support = !w ? -1 : tj_true(w) ? 1 : !strncmp(w, "false", 5) ? 0 : -1;
    }
    out->age_ms = tj_num(tj_key(res, "age_ms"), &age) && age >= 0 ? age : 0;
    st->age_ms = out->age_ms;
    free(line);
    return 0;
bad:
    st_set(st, CHR_FAILED, NULL, "SRS's GPU service gave an answer SRS does not understand");
    free(line);
    memset(out, 0, sizeof *out);
    out->write_support = -1;
    return -1;
}

int chr_ec_loaded_by_srs(char *path, size_t n)
{
    const char *t = getenv("SRS_TESTING"), *r = getenv("SRS_TEST_SYSFS_ROOT"), *root = NULL;
    char p[PATH_MAX], m[PATH_MAX], rp[PATH_MAX], b[32];
    struct stat st, ms;
    int marker = (t && *t) || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP") || r || getenv("SRS_BURNERD_SOCKET"), fd, k;
    ssize_t got;
    unsigned long long ino = 0;
    p[0] = 0;
    if (t && !strcmp(t, "1") && r && r[0] == '/' && r[1] && strlen(r) < 200 && realpath(r, rp) && strcmp(rp, "/"))
        root = r;   /* a test: the made-up root's marker only */
    else if (!marker) root = "";
    if (root) snprintf(p, sizeof p, "%s%s", root, CHR_EC_MARKER);
    if (path && n) snprintf(path, n, "%s", p);
    if (!root || lstat(p, &st) || !S_ISREG(st.st_mode)) return 0;
    /* fix round 1 (review I1): the marker holds the inode number of /sys/module/ec_sys when srs-root loaded it; it counts only
       while it names the instance loaded now (a module removed and loaded again by someone else has a new number) */
    if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0) return 0;
    got = read(fd, b, sizeof b - 1);
    close(fd);
    if (got < 1) return 0;
    b[got] = 0;
    for (k = 0; b[k] >= '0' && b[k] <= '9' && k < 20; k++) ino = ino * 10 + (unsigned)(b[k] - '0');
    if (!k || (b[k] && b[k] != '\n')) return 0;
    snprintf(m, sizeof m, "%s/sys/module/ec_sys", root);
    return !stat(m, &ms) && S_ISDIR(ms.st_mode) && (unsigned long long)ms.st_ino == ino;
}
