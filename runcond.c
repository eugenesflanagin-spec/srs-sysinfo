/* runcond.c - SRS 4.3 stream G (design §14 G1): the run conditions of a benchmark. See runcond.h.
 *
 * Read-only. Every value comes from a world-readable file; no program is run (tuned's profile is its active_profile file, not
 * tuned-adm), nothing is written. Reuses cpu_pstate.c (cpw_ps_read: driver, mode, governor, boost, the per-core clocks) and
 * thp_info.c (thp_enabled_text, thp_mode_word). Both are leaf files, so runcond.c links from $(T43LIB) alone: no so_*,
 * plat_* or bench.c call here (C's bench hooks and D's bench_cmp.c reach it from tests that link only T43LIB).
 *
 * Rules (the line, the warning, the token and the difference all follow them):
 *   driver    the kernel's scaling_driver; amd-pstate's three drivers are shown as "amd-pstate <mode>" with the mode from
 *             amd_pstate/status ("amd-pstate active"), every other driver as the kernel names it ("intel_pstate").
 *   governor  shown in the line unless an EPP is in use and the governor is "performance" (that governor holds the EPP at
 *             performance, so the EPP part says it); "mixed" when two policies differ.
 *   EPP       the most common word over every CPU thread, and on how many of them; a thread without the file counts in
 *             the total only. Ties: the word of the lowest CPU.
 *   boost     cpufreq/boost; on intel_pstate (no such file) the opposite of intel_pstate/no_turbo.
 *   clocks    the lowest scaling_min_freq and the highest scaling_max_freq over the cores, and the CPU's own range
 *             (the lowest cpuinfo_min_freq, the highest cpuinfo_max_freq). 0 = not known. Every comparison of two clocks
 *             has a 1 % margin, so a driver's rounding (5053000 against 5053377 kHz) is never "capped" or a change.
 *   tuned     /etc/tuned/active_profile, as written, only while tuned runs (spec §14: "if tuned runs"): the file is not
 *             empty and /run/tuned/tuned.pid exists (existence only). A stopped tuned leaves the file behind: "".
 *   scheduler sched_ext's root/ops when state is "enabled", named as SRS's OS Latency names it: "lavd_1.1.4_x86_64_..." ->
 *             "scx_lavd" (cut at the first '_', "scx_" in front); "sched_ext" when ops cannot be read.
 *   THP       the [chosen] word of transparent_hugepage/enabled through thp_info.c. Under a test root THP is read only
 *             through thp_info.c's own hook (SRS_TEST_THP_DIR), never this PC's file.
 *   I/O       /sys/block/<dev>/queue/scheduler, the [chosen] word; <dev> is one /sys/block name (1 to 31 of
 *             A-Z a-z 0-9 . _ : ! -, not "." or ".."), anything else is not read.
 * Test root: SRS_TESTING=1 and an absolute SRS_TEST_SYSFS_ROOT under 200 characters that is not "/" itself, used as a
 * made-up "/" for /sys and /etc alike (cpu_topo.c's rule, so cpw_ps_read and ct_cores_at read the same tree). Under
 * SRS_TESTING=1 without such a root rc_read reads nothing at all (ok 0; 4.3 Task 23).
 *
 * Idea (no code) from archmode by the ArchMode Contributors (theofficalnoodles), MIT licence,
 * https://github.com/theofficalnoodles/ArchMode: recording run conditions with benchmark results.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "runcond.h"

#include <ctype.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cpu_pstate.h"
#include "thp_info.h"

#define RC_ARROW " \xe2\x86\x92 "            /* " → " (UTF-8) */
#define RC_KEEP_MS (6LL * 3600 * 1000)        /* rc_last: a copy from the last 6 hours of this process */
#define RC_MAX_MHZ 999999L                    /* rc_decode: at most 6 digits, so MHz * 1000 fits a 32-bit long */

/* ---- reading ---- */

/* what to put in front of /sys and /etc: "" = this PC (not a test), the made-up root of a test, NULL = read nothing
   (SRS_TESTING=1 without a usable root: a test never reads this PC, as bootcheck_collect.c's sys_root and busy.c's
   hook-off rule) */
static const char *rc_root(void)
{
    const char *t = getenv("SRS_TESTING"), *r = getenv("SRS_TEST_SYSFS_ROOT");
    char rp[PATH_MAX];
    if (!t || strcmp(t, "1")) return "";
    if (!r || r[0] != '/' || !r[1] || strlen(r) >= 200) return NULL;
    if (realpath(r, rp) && !strcmp(rp, "/")) return NULL;   /* "//", "/tmp/..": the real root, not a made-up one */
    return r;
}

/* the first line of root + path, blanks at both ends cut off; 0 = read (may be empty) */
static int rd_line(const char *root, char *out, size_t n, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static int rd_line(const char *root, char *out, size_t n, const char *fmt, ...)
{
    char rel[256], p[512], *s;
    va_list ap;
    FILE *f;
    size_t l;
    if (!n) return -1;
    out[0] = 0;
    va_start(ap, fmt);
    vsnprintf(rel, sizeof rel, fmt, ap);
    va_end(ap);
    snprintf(p, sizeof p, "%s%s", root, rel);
    if (!(f = fopen(p, "r"))) return -1;
    if (!fgets(out, (int)n, f)) out[0] = 0;
    fclose(f);
    for (s = out; *s && isspace((unsigned char)*s); s++) {}
    if (s != out) memmove(out, s, strlen(s) + 1);
    l = strlen(out);
    while (l && isspace((unsigned char)out[l - 1])) out[--l] = 0;
    return 0;
}

static void cpy(char *d, size_t n, const char *s) { snprintf(d, n, "%s", s ? s : ""); }

static long long mono_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return 0;
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* one /sys/block name: no '/', not "." or "..", bounded */
static int blockdev_ok(const char *d)
{
    size_t l, i;
    if (!d || !(l = strlen(d)) || l > 31 || !strcmp(d, ".") || !strcmp(d, "..")) return 0;
    for (i = 0; i < l; i++) {
        unsigned char ch = (unsigned char)d[i];
        if (!isalnum(ch) && !strchr("._:!-", ch)) return 0;
    }
    return 1;
}

/* the [chosen] word of a scheduler / THP list; a single word without brackets is that word */
static void chosen_word(const char *text, char *out, size_t n)
{
    thp_mode_word(text, out, n);
    if (!out[0] && text[0] && !strpbrk(text, " \t[]")) cpy(out, n, text);
}

/* EPP: the most common word over every thread, and on how many */
static void read_epp(const char *root, const cpw_ps_state *s, rc_info *c)
{
    char words[8][32];
    int count[8] = { 0 }, nw = 0, best = -1, i, j, k;
    for (i = 0; i < s->n; i++)
        for (j = 0; j < s->ncpu[i] && j < CT_MAX_SMT; j++) {
            char w[32];
            int cpu = s->cpu[i][j];
            c->ncpu++;
            if (rd_line(root, w, sizeof w, "/sys/devices/system/cpu/cpufreq/policy%d/energy_performance_preference", cpu) &&
                rd_line(root, w, sizeof w, "/sys/devices/system/cpu/cpu%d/cpufreq/energy_performance_preference", cpu)) continue;
            if (!w[0]) continue;
            for (k = 0; k < nw && strcmp(words[k], w); k++) {}
            if (k == nw) {
                if (nw == 8) continue;   /* more than 8 different words: the rest do not count */
                cpy(words[nw++], sizeof words[0], w);
            }
            count[k]++;
        }
    for (k = 0; k < nw; k++) if (best < 0 || count[k] > count[best]) best = k;
    if (best >= 0) { cpy(c->epp, sizeof c->epp, words[best]); c->epp_cpus = count[best]; }
}

static void read_cpu(const char *root, rc_info *c)
{
    cpw_ps_state *s = calloc(1, sizeof *s);   /* large: on the heap */
    int i;
    char b[16];
    if (!s) return;
    if (cpw_ps_read(root, s) < 0) { free(s); return; }   /* filled even when not ok / usable (Intel, passive mode) */
    if (!strncmp(s->driver, "amd-pstate", 10) && s->mode[0]) snprintf(c->driver, sizeof c->driver, "amd-pstate %.12s", s->mode);
    else cpy(c->driver, sizeof c->driver, s->driver);
    cpy(c->governor, sizeof c->governor, s->governor);
    c->boost = s->boost;
    /* Intel (intel_pstate, active or passive - the kernel then names the driver intel_cpufreq): boost is the opposite of
       no_turbo where there is no cpufreq/boost file. The kernel shows no_turbo 1 when turbo is switched off AND on a CPU
       that has no turbo at all (no_turbo starts as turbo_disabled: "Turbo disabled by BIOS or unavailable on processor"),
       so the file's presence is remembered: rc_warning words "boost off" as a fact there */
    if (rd_line(root, b, sizeof b, "/sys/devices/system/cpu/intel_pstate/no_turbo") == 0 && (!strcmp(b, "0") || !strcmp(b, "1"))) {
        c->intel_turbo = 1;
        if (c->boost < 0) c->boost = b[0] == '0';
    }
    for (i = 0; i < s->n; i++) {
        if (s->smin_khz[i] > 0 && (!c->min_khz || s->smin_khz[i] < c->min_khz)) c->min_khz = s->smin_khz[i];
        if (s->max_khz[i] > c->max_khz) c->max_khz = s->max_khz[i];
        if (s->floor_khz[i] > 0 && (!c->hw_min_khz || s->floor_khz[i] < c->hw_min_khz)) c->hw_min_khz = s->floor_khz[i];
        if (s->top_khz[i] > c->hw_max_khz) c->hw_max_khz = s->top_khz[i];
    }
    read_epp(root, s, c);
    free(s);
}

/* tuned runs: its pid file is there (existence only; no process is looked at). A stopped tuned leaves active_profile behind */
static int tuned_runs(const char *root)
{
    char p[512];
    FILE *f;
    snprintf(p, sizeof p, "%s/run/tuned/tuned.pid", root);
    if (!(f = fopen(p, "r"))) return 0;
    fclose(f);
    return 1;
}

static void read_sched(const char *root, rc_info *c)
{
    char st[32], ops[128];
    if (rd_line(root, st, sizeof st, "/sys/kernel/sched_ext/state") || strcmp(st, "enabled")) return;
    if (rd_line(root, ops, sizeof ops, "/sys/kernel/sched_ext/root/ops") || !ops[0]) { cpy(c->sched, sizeof c->sched, "sched_ext"); return; }
    ops[strcspn(ops, "_")] = 0;   /* "lavd_1.1.4_x86_64_..." -> "lavd" (bench_os.c's rule) */
    if (!ops[0]) { cpy(c->sched, sizeof c->sched, "sched_ext"); return; }
    snprintf(c->sched, sizeof c->sched, "scx_%.40s", ops);
}

static void read_thp(const char *root, rc_info *c)
{
    char t[256];
    const char *ts = getenv("SRS_TESTING"), *d = getenv("SRS_TEST_THP_DIR");
    int hook = ts && !strcmp(ts, "1") && d && d[0] == '/';
    if (root[0] && !hook) return;   /* a test root without the THP hook: never this PC's file */
    if (thp_enabled_text(t, sizeof t)) thp_mode_word(t, c->thp, sizeof c->thp);
}

int rc_read(rc_info *c, const char *blockdev)
{
    const char *root = rc_root();
    char b[256];
    if (!c) return -1;
    memset(c, 0, sizeof *c);
    c->boost = -1;
    if (!root) return -1;   /* a test without a made-up tree: nothing read (ok 0) */
    read_cpu(root, c);
    if (rd_line(root, b, sizeof b, "/etc/tuned/active_profile") == 0 && b[0] && tuned_runs(root)) cpy(c->tuned, sizeof c->tuned, b);
    read_sched(root, c);
    read_thp(root, c);
    if (blockdev && blockdev_ok(blockdev) && rd_line(root, b, sizeof b, "/sys/block/%s/queue/scheduler", blockdev) == 0)
        chosen_word(b, c->iosched, sizeof c->iosched);
    c->t_ms = mono_ms();
    c->ok = c->driver[0] || c->governor[0] || c->epp[0] || c->boost >= 0 || c->min_khz || c->max_khz || c->hw_min_khz ||
            c->hw_max_khz || c->tuned[0] || c->sched[0] || c->thp[0] || c->iosched[0];
    return c->ok ? 0 : -1;
}

/* ---- the process-wide copy ---- */

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static rc_info g_rc;
static int g_have;

void rc_capture(const char *blockdev)
{
    rc_info t;
    int r = rc_read(&t, blockdev);
    pthread_mutex_lock(&g_mu);
    g_rc = t;
    g_have = r == 0;
    pthread_mutex_unlock(&g_mu);
}

int rc_last(rc_info *c)
{
    int ok;
    long long now = mono_ms();
    pthread_mutex_lock(&g_mu);
    ok = g_have && now >= g_rc.t_ms && now - g_rc.t_ms <= RC_KEEP_MS;
    if (c) {
        if (ok) *c = g_rc;
        else { memset(c, 0, sizeof *c); c->boost = -1; }
    }
    pthread_mutex_unlock(&g_mu);
    return ok;
}

/* ---- the line and the warning ---- */

static long mhz(long khz) { return (long)(((long long)khz + 500) / 1000); }
/* a below b by more than the 1 % margin */
static int below(long a, long b) { return (long long)a * 100 < (long long)b * 99; }
/* a and b differ by more than 1 % of the larger */
static int differ(long a, long b)
{
    long long d = (long long)a - b, m = a > b ? a : b;
    if (d < 0) d = -d;
    return d * 100 > m;
}

typedef struct { char *s; size_t n, len; int full; } rc_buf;
/* add sep + one part, or nothing when it does not fit whole (a cut "→" would not be UTF-8) */
static void add_part(rc_buf *b, const char *sep, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void add_part(rc_buf *b, const char *sep, const char *fmt, ...)
{
    char part[300];
    va_list ap;
    size_t sl, pl;
    va_start(ap, fmt);
    vsnprintf(part, sizeof part, fmt, ap);
    va_end(ap);
    if (b->full) return;
    sl = b->len ? strlen(sep) : 0;
    pl = strlen(part);
    if (b->len + sl + pl + 1 > b->n) { b->full = 1; return; }
    if (sl) memcpy(b->s + b->len, sep, sl);
    memcpy(b->s + b->len + sl, part, pl + 1);
    b->len += sl + pl;
}

void rc_line(const rc_info *c, char *out, size_t n)
{
    char t[600];
    rc_buf b = { t, sizeof t, 0, 0 };
    if (!n) return;
    out[0] = 0;
    if (!c) return;
    t[0] = 0;
    if (c->driver[0]) add_part(&b, ", ", "%s", c->driver);
    if (c->governor[0] && !(c->epp[0] && !strcmp(c->governor, "performance"))) add_part(&b, ", ", "governor %s", c->governor);
    if (c->epp[0]) {
        if (c->ncpu > 0 && c->epp_cpus > 0) add_part(&b, ", ", "EPP %s on %d of %d CPUs", c->epp, c->epp_cpus, c->ncpu);
        else add_part(&b, ", ", "EPP %s", c->epp);
    }
    if (c->boost == 1 || c->boost == 0) add_part(&b, ", ", "boost %s", c->boost ? "on" : "off");
    if (c->min_khz > 0 && c->max_khz > 0) add_part(&b, ", ", "CPU clock range %ld-%ld MHz", mhz(c->min_khz), mhz(c->max_khz));
    if (c->tuned[0]) add_part(&b, ", ", "tuned %s", c->tuned);
    if (c->sched[0]) add_part(&b, ", ", "scheduler %s", c->sched);
    if (c->thp[0]) add_part(&b, ", ", "THP %s", c->thp);
    if (c->iosched[0]) add_part(&b, ", ", "I/O scheduler %s", c->iosched);
    if (b.len) snprintf(out, n, "Run conditions: %s", t);
}

/* One line, or none: only a condition that can LOWER a result (spec §14 G1; top ruling). When several apply, the first of:
 * boost off (Intel: "Turbo was off ... or this CPU has none"), governor powersave (only where no EPP is in use: with an EPP, powersave is the stock governor and the EPP
 * decides), the highest clock capped below the CPU's top (scaling_max more than 1 % below cpuinfo_max, so a driver's
 * rounding - 5053000 against 5053377 kHz - is never "capped"). The lowest clock raised to the highest is never a warning:
 * pinned at full speed it does not lower a result, and pinned low the cap sentence covers it. It stays in the line, the
 * token and rc_diff. */
int rc_warning(const rc_info *c, char *out, size_t n)
{
    if (n) out[0] = 0;
    if (!c) return 0;
    if (c->boost == 0 && c->intel_turbo) {   /* off, or a CPU without turbo: a fact, not "lower than this CPU can do" */
        snprintf(out, n, "Turbo was off during this run (switched off, or this CPU has none) - results may be lower than with turbo.");
        return 1;
    }
    if (c->boost == 0) { snprintf(out, n, "Boost was off during this run - results are lower than this CPU can do."); return 1; }
    if (!strcmp(c->governor, "powersave") && !c->epp[0]) {
        snprintf(out, n, "The CPU governor was powersave during this run - results are lower than this CPU can do.");
        return 1;
    }
    if (c->max_khz > 0 && c->hw_max_khz > 0 && below(c->max_khz, c->hw_max_khz)) {
        snprintf(out, n, "The highest CPU clock was capped at %ld of %ld MHz during this run - results are lower than this CPU can do.",
                 mhz(c->max_khz), mhz(c->hw_max_khz));
        return 1;
    }
    return 0;
}

/* ---- the token ---- */

/* one value: "" -> "-" (not known); a value that is "-" itself -> "_"; each whitespace character -> '+'; ';', '=', other
 * control characters and bytes outside printable ASCII -> '_'. rc_decode turns '+' back into a space (a '+' that was in the
 * value comes back as a space: the only loss) */
static void enc_val(rc_buf *b, const char *key, const char *v)
{
    char t[64];
    size_t i, k = 0;
    if (!v || !v[0]) cpy(t, sizeof t, "-");
    else if (!strcmp(v, "-")) cpy(t, sizeof t, "_");
    else {
        for (i = 0; v[i] && k + 1 < sizeof t; i++) {
            unsigned char ch = (unsigned char)v[i];
            t[k++] = isspace(ch) ? '+' : (ch < 0x21 || ch > 0x7e || ch == ';' || ch == '=') ? '_' : (char)ch;
        }
        t[k] = 0;
    }
    add_part(b, ";", "%s=%s", key, t);
}
static void enc_mhz(rc_buf *b, const char *key, long khz)
{
    if (khz > 0) add_part(b, ";", "%s=%ld", key, mhz(khz));
    else add_part(b, ";", "%s=-", key);
}

void rc_encode(const rc_info *c, char *out, size_t n)
{
    char t[600];
    rc_buf b = { t, sizeof t, 0, 0 };
    if (!n) return;
    if (!c || !c->ok) { snprintf(out, n, "-"); return; }   /* nothing known (rc_last gave none): "-", which rc_decode refuses */
    t[0] = 0;
    enc_val(&b, "gov", c->governor);
    enc_val(&b, "epp", c->epp);
    enc_val(&b, "boost", c->boost == 1 ? "1" : c->boost == 0 ? "0" : "");
    enc_mhz(&b, "min", c->min_khz);
    enc_mhz(&b, "max", c->max_khz);
    enc_mhz(&b, "hwmax", c->hw_max_khz);
    enc_val(&b, "tuned", c->tuned);
    enc_val(&b, "sched", c->sched);
    enc_val(&b, "thp", c->thp);
    enc_val(&b, "io", c->iosched);
    if (c->intel_turbo) add_part(&b, ";", "intel=1");   /* only there: every other PC's token stays as it was */
    /* the whole token or "-": a cut token could still decode, with a wrong value ("...;max=5" = 5 MHz) */
    snprintf(out, n, "%s", (!b.full && b.len + 1 <= n) ? t : n >= 2 ? "-" : "");
}

static int dec_str(const char *v, size_t vl, char *d, size_t n)
{
    size_t i, k = 0;
    if (vl == 1 && v[0] == '-') { d[0] = 0; return 0; }
    for (i = 0; i < vl && k + 1 < n; i++) d[k++] = v[i] == '+' ? ' ' : v[i];
    d[k] = 0;
    return 0;
}
static int dec_mhz(const char *v, size_t vl, long *khz)
{
    long x = 0;
    size_t i;
    if (vl == 1 && v[0] == '-') { *khz = 0; return 0; }
    if (vl > 6) return -1;
    for (i = 0; i < vl; i++) {
        if (v[i] < '0' || v[i] > '9') return -1;
        x = x * 10 + (v[i] - '0');
    }
    if (x > RC_MAX_MHZ) return -1;
    *khz = x * 1000;
    return 0;
}

/* key=value parts joined by ';'. Every part must be a lower-case key, '=', and a value of printable ASCII without ';', '='
 * or blanks; gov, boost, min and max must be there; keys this SRS does not know are skipped (a later SRS may add some) */
int rc_decode(const char *s, rc_info *c)
{
    rc_info t;
    int seen = 0;
    const char *p;
    if (!s || !c || !s[0] || !strcmp(s, "-")) return -1;
    memset(&t, 0, sizeof t);
    t.boost = -1;
    for (p = s;;) {
        const char *e = strchr(p, ';'), *eq, *v;
        size_t pl = e ? (size_t)(e - p) : strlen(p), kl, vl, i;
        char key[16];
        eq = memchr(p, '=', pl);
        if (!eq) return -1;
        kl = (size_t)(eq - p);
        v = eq + 1;
        vl = pl - kl - 1;
        if (!kl || kl >= sizeof key || !vl) return -1;
        for (i = 0; i < kl; i++) if (p[i] < 'a' || p[i] > 'z') return -1;
        for (i = 0; i < vl; i++) if (v[i] < 0x21 || v[i] > 0x7e || v[i] == '=') return -1;
        memcpy(key, p, kl);
        key[kl] = 0;
        if (!strcmp(key, "gov")) { dec_str(v, vl, t.governor, sizeof t.governor); seen |= 1; }
        else if (!strcmp(key, "epp")) dec_str(v, vl, t.epp, sizeof t.epp);
        else if (!strcmp(key, "boost")) {
            if (vl != 1 || !strchr("01-", v[0])) return -1;
            t.boost = v[0] == '-' ? -1 : v[0] - '0';
            seen |= 2;
        }
        else if (!strcmp(key, "min")) { if (dec_mhz(v, vl, &t.min_khz)) return -1; seen |= 4; }
        else if (!strcmp(key, "max")) { if (dec_mhz(v, vl, &t.max_khz)) return -1; seen |= 8; }
        else if (!strcmp(key, "hwmax")) { if (dec_mhz(v, vl, &t.hw_max_khz)) return -1; }
        else if (!strcmp(key, "tuned")) dec_str(v, vl, t.tuned, sizeof t.tuned);
        else if (!strcmp(key, "sched")) dec_str(v, vl, t.sched, sizeof t.sched);
        else if (!strcmp(key, "thp")) dec_str(v, vl, t.thp, sizeof t.thp);
        else if (!strcmp(key, "io")) dec_str(v, vl, t.iosched, sizeof t.iosched);
        else if (!strcmp(key, "intel")) t.intel_turbo = vl == 1 && v[0] == '1';
        if (!e) break;
        p = e + 1;
    }
    if (seen != 15) return -1;
    t.ok = 1;
    *c = t;
    return 0;
}

/* ---- then / now ---- */

/* the fixed order: tuned profile (the cause of the rest, when it changed), governor, EPP, boost, lowest clock, highest clock,
 * scheduler, THP, I/O scheduler. A value not known on either side is no difference ("" / -1 / 0), except the tuned profile
 * and the sched_ext scheduler, where "" is "none" (tuned or sched_ext not running). Clocks use the 1 % margin. The highest
 * clock is not named when only boost moved it (each side's highest within 1 % of that side's own top). The CPU's top itself
 * is not compared: boost moves it. */
int rc_diff(const rc_info *a, const rc_info *b, char *out, size_t n)
{
    char dummy[1];
    rc_buf x = { n ? out : dummy, n ? n : sizeof dummy, 0, 0 };   /* whole parts only (add_part): never cut inside the arrow */
    int k = 0;
    x.s[0] = 0;
    if (!a || !b) return 0;
#define RC_NONE(s) ((s)[0] ? (s) : "none")
    if (strcmp(a->tuned, b->tuned)) { add_part(&x, "; ", "tuned profile %s" RC_ARROW "%s", RC_NONE(a->tuned), RC_NONE(b->tuned)); k++; }
    if (a->governor[0] && b->governor[0] && strcmp(a->governor, b->governor)) { add_part(&x, "; ", "governor %s" RC_ARROW "%s", a->governor, b->governor); k++; }
    if (a->epp[0] && b->epp[0] && strcmp(a->epp, b->epp)) { add_part(&x, "; ", "EPP %s" RC_ARROW "%s", a->epp, b->epp); k++; }
    if (a->boost >= 0 && b->boost >= 0 && a->boost != b->boost) {
        add_part(&x, "; ", "boost %s" RC_ARROW "%s", a->boost ? "on" : "off", b->boost ? "on" : "off");
        k++;
    }
    if (a->min_khz > 0 && b->min_khz > 0 && differ(a->min_khz, b->min_khz)) {
        add_part(&x, "; ", "lowest CPU clock %ld" RC_ARROW "%ld MHz", mhz(a->min_khz), mhz(b->min_khz));
        k++;
    }
    if (a->max_khz > 0 && b->max_khz > 0 && differ(a->max_khz, b->max_khz)) {
        int by_boost = a->boost >= 0 && b->boost >= 0 && a->boost != b->boost && a->hw_max_khz > 0 && b->hw_max_khz > 0 &&
                       !below(a->max_khz, a->hw_max_khz) && !below(b->max_khz, b->hw_max_khz);
        if (!by_boost) { add_part(&x, "; ", "highest CPU clock %ld" RC_ARROW "%ld MHz", mhz(a->max_khz), mhz(b->max_khz)); k++; }
    }
    if (strcmp(a->sched, b->sched)) { add_part(&x, "; ", "scheduler %s" RC_ARROW "%s", RC_NONE(a->sched), RC_NONE(b->sched)); k++; }
    if (a->thp[0] && b->thp[0] && strcmp(a->thp, b->thp)) { add_part(&x, "; ", "THP %s" RC_ARROW "%s", a->thp, b->thp); k++; }
    if (a->iosched[0] && b->iosched[0] && strcmp(a->iosched, b->iosched)) {
        add_part(&x, "; ", "I/O scheduler %s" RC_ARROW "%s", a->iosched, b->iosched);
        k++;
    }
#undef RC_NONE
    return k;
}
