/* mce_monitor.c - the machine-check monitor (SRS 4.0 "see everything", chain C, task 5). See mce_monitor.h.
 *
 * Reads /dev/kmsg as the user (read only), keeps only the machine-check lines (at most MCM_KEEP_LINES), and rebuilds the
 * counts from the whole kept text through mce_parse_text() - never by adding events up one at a time.
 * The plain-English unit and kind words are the ones in the 3.1 explain data (data/explain/cpu.txt: mce-amd-corrected,
 * mce-amd-detail, mce-uncorrected), shortened for one line.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "mce_monitor.h"

#include "explain.h"
#include "sec.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MCM_QUIET_MS 1000
#define MCM_STALE_MS 5000   /* lines keep arriving under the quiet time: rebuild at least this often anyway */
#define MCM_LINE_MAX 1000   /* a kept line is cut here (the parser reads 512 bytes of a message) */

/* ---------- the pure part ---------- */

static int mcm_kind(const mce_event *e)
{
    if (e->corrected) return MCM_CORRECTED;
    /* nothing tied the report to a core, a bank or a unit: a header no block matched. It may have been corrected or not,
       and it is never counted as harmless */
    if (e->cpu < 0 && e->bank < 0 && !e->what[0]) return MCM_UNDECODED;
    return MCM_UNCORR_OR_DEFERRED;   /* until B's kind member exists (R3) a deferred error is counted with the uncorrected ones */
}

int mcm_events(const char *text, mcm_event *ev, int max)
{
    mce_event *t;
    int n, i;
    if (!text || !ev || max <= 0) return 0;
    t = malloc((size_t)max * sizeof *t);
    if (!t) return 0;
    n = mce_parse_text(text, t, max);
    for (i = 0; i < n; i++) {
        ev[i].ev = t[i];
        ev[i].kind = mcm_kind(&t[i]);
        ev[i].core = -1;
    }
    free(t);
    return n;
}

static void n_add(mcm_n *n, int kind)
{
    switch (kind) {
    case MCM_CORRECTED: n->corrected++; break;
    case MCM_UNCORR_OR_DEFERRED: n->uncorr_or_deferred++; break;
    case MCM_UNCORRECTED: n->uncorrected++; break;
    case MCM_DEFERRED: n->deferred++; break;
    default: n->undecoded++; break;
    }
}

/* an ascending order that puts "CPU not in the topology" (negative keys) after the cores */
static long ckey(int core) { return core >= 0 ? core : 100000L + (-1 - core); }

void mcm_count(mcm_counts *k, const ct_core *c, int n, const mcm_event *e, int nev)
{
    int i;
    memset(&k->total, 0, sizeof k->total);
    memset(&k->shared, 0, sizeof k->shared);
    k->ncore = 0;
    k->nbank = 0;
    k->nlast = 0;
    memset(k->per_core, 0, sizeof k->per_core);
    memset(k->per_bank, 0, sizeof k->per_bank);
    for (i = 0; i < nev; i++) {
        const mce_event *x = &e[i].ev;
        n_add(&k->total, e[i].kind);
        if (x->shared) n_add(&k->shared, e[i].kind);
        else if (x->cpu >= 0) {
            int idx = c && n > 0 ? ct_core_of_cpu(c, n, x->cpu) : -1, key = idx >= 0 ? c[idx].index : -1 - x->cpu, j, at;
            for (j = 0; j < k->ncore && k->core[j] != key; j++) {}
            if (j == k->ncore) {
                if (k->ncore >= CT_MAX_CORES) continue;
                for (at = 0; at < k->ncore && ckey(k->core[at]) < ckey(key); at++) {}
                memmove(&k->core[at + 1], &k->core[at], (size_t)(k->ncore - at) * sizeof k->core[0]);
                memmove(&k->per_core[at + 1], &k->per_core[at], (size_t)(k->ncore - at) * sizeof k->per_core[0]);
                k->core[at] = key;
                memset(&k->per_core[at], 0, sizeof k->per_core[0]);
                k->ncore++;
                j = at;
            }
            n_add(&k->per_core[j], e[i].kind);
        }
        if (x->bank >= 0) {
            int j, at;
            for (j = 0; j < k->nbank && k->bank[j] != x->bank; j++) {}
            if (j == k->nbank) {
                if (k->nbank >= MCM_BANKS) continue;
                for (at = 0; at < k->nbank && k->bank[at] < x->bank; at++) {}
                memmove(&k->bank[at + 1], &k->bank[at], (size_t)(k->nbank - at) * sizeof k->bank[0]);
                memmove(&k->what[at + 1], &k->what[at], (size_t)(k->nbank - at) * sizeof k->what[0]);
                memmove(&k->per_bank[at + 1], &k->per_bank[at], (size_t)(k->nbank - at) * sizeof k->per_bank[0]);
                k->bank[at] = x->bank;
                snprintf(k->what[at], sizeof k->what[at], "%s", x->what);
                memset(&k->per_bank[at], 0, sizeof k->per_bank[0]);
                k->nbank++;
                j = at;
            }
            if (!k->what[j][0] && x->what[0]) snprintf(k->what[j], sizeof k->what[j], "%s", x->what);
            n_add(&k->per_bank[j], e[i].kind);
        }
    }
    for (i = nev - 1; i >= 0 && k->nlast < MCM_LAST; i--) {   /* newest first */
        mcm_event *l = &k->last[k->nlast++];
        int idx;
        *l = e[i];
        idx = !l->ev.shared && l->ev.cpu >= 0 && c && n > 0 ? ct_core_of_cpu(c, n, l->ev.cpu) : -1;
        l->core = idx >= 0 ? c[idx].index : -1;
    }
}

/* the unit in words (the 3.1 explain data: bank = one error-report slot per unit; unit names are the kernel's) */
static const char *unit_plain(const char *what)
{
    static const struct { const char *u, *p; } t[] = {
        { "Load Store Unit", "the part of a core that loads data from memory and stores it back" },
        { "Instruction Fetch Unit", "the part of a core that fetches the next instructions" },
        { "L2 Cache", "the core's own second-level cache" },
        { "Decode Unit", "the part of a core that decodes instructions" },
        { "Execution Unit", "the part of a core that does the integer work" },
        { "Floating Point Unit", "the part of a core that does floating-point maths" },
        { "L3 Cache", "the cache shared by a group of cores" },
        { "Unified Memory Controller", "the part of the CPU that talks to the RAM" },
        { "Coherent Station", "the part that keeps the caches and memory in agreement" },
        { "Power, Interrupts, etc.", "the CPU's power and interrupt logic" },
    };
    size_t i;
    if (!what || !*what) return "the kernel did not name the unit";
    for (i = 0; i < sizeof t / sizeof *t; i++)
        if (!strcmp(what, t[i].u)) return t[i].p;
    return "a unit SRS has no plain name for yet";
}

static const char *kind_word(int kind)
{
    switch (kind) {
    case MCM_CORRECTED: return "corrected error";
    case MCM_UNCORR_OR_DEFERRED: return "uncorrected or deferred error";
    case MCM_UNCORRECTED: return "uncorrected error";
    case MCM_DEFERRED: return "deferred error";
    default: return "error";
    }
}

static const char *kind_plain(int kind)
{
    switch (kind) {
    case MCM_CORRECTED: return "the hardware fixed it";
    case MCM_UNCORR_OR_DEFERRED: return "the hardware could not fix it, or marked the data bad: more serious than a corrected one";
    case MCM_UNCORRECTED: return "the hardware could not fix it: serious";
    case MCM_DEFERRED: return "bad data was found and marked, to be dealt with when something uses it";
    default: return "";
    }
}

void mcm_line(const mcm_event *e, char *b, size_t n)
{
    const mce_event *x = &e->ev;
    char who[80], where[160];
    if (e->kind == MCM_UNDECODED) {
        snprintf(b, n, "Not tied to a core: a machine check was logged but the kernel log does not decode it (no core, bank or unit named); "
                       "it may have been corrected or not");
        return;
    }
    if (x->shared) {
        if (x->cpu >= 0) snprintf(who, sizeof who, "Not one core's (reported by CPU %d)", x->cpu);
        else snprintf(who, sizeof who, "Not one core's");
    } else if (e->core >= 0) snprintf(who, sizeof who, "Core %d", e->core);
    else if (x->cpu >= 0) snprintf(who, sizeof who, "CPU %d", x->cpu);
    else snprintf(who, sizeof who, "Not tied to a core");
    if (x->what[0] && x->bank >= 0) snprintf(where, sizeof where, " in the %s (bank %d)", x->what, x->bank);
    else if (x->what[0]) snprintf(where, sizeof where, " in the %s", x->what);
    else if (x->bank >= 0) snprintf(where, sizeof where, " in bank %d (the unit was not named)", x->bank);
    else where[0] = 0;
    snprintf(b, n, "%s: %s%s - %s; %s", who, kind_word(e->kind), where, unit_plain(x->what), kind_plain(e->kind));
}

/* ---------- reading the kernel log ---------- */

struct mcm {
    int fd, records, fake_overrun, fake_eio;
    ct_core c[CT_MAX_CORES];
    int n;
    char *text;                 /* the kept lines, one per line */
    size_t len, cap;
    int nlines;
    char part[MCM_LINE_MAX + 100];   /* the partial line of a plain file */
    size_t pl;
    int skip;
    long long last_ms, quiet_ms, stale_ms, dirty_since, overrun_at;
    int dirty, first_seen, prev_n, lost;
    mcm_counts cur;
};

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

/* the SMCA unit names the kernel prints (drivers/edac/mce_amd.c) besides "[Hardware Error]" and "mce:" */
static int mcm_wanted(const char *msg)
{
    static const char *const unit[] = { "Load Store Unit", "Instruction Fetch Unit", "L2 Cache", "Decode Unit", "Execution Unit",
                                        "Floating Point Unit", "L3 Cache", "Unified Memory Controller", "Coherent Station" };
    size_t i;
    if (strstr(msg, "mce:") || strstr(msg, "[Hardware Error]")) return 1;
    for (i = 0; i < sizeof unit / sizeof *unit; i++)
        if (strstr(msg, unit[i])) return 1;
    return 0;
}

static void drop_front(mcm *m, int drop)
{
    char *p = m->text;
    int i;
    for (i = 0; i < drop && p < m->text + m->len; i++) {
        char *nl = memchr(p, '\n', (size_t)(m->text + m->len - p));
        p = nl ? nl + 1 : m->text + m->len;
    }
    m->len -= (size_t)(p - m->text);
    memmove(m->text, p, m->len);
    m->text[m->len] = 0;
    m->nlines -= i;
}

static void keep_line(mcm *m, const char *line)
{
    size_t l = strlen(line);
    if (m->len + l + 2 > m->cap) {
        size_t nc = m->cap ? m->cap * 2 : 65536;
        char *x;
        while (nc < m->len + l + 2) nc *= 2;
        x = realloc(m->text, nc);
        if (!x) return;
        m->text = x;
        m->cap = nc;
    }
    memcpy(m->text + m->len, line, l);
    m->len += l;
    m->text[m->len++] = '\n';
    m->text[m->len] = 0;
    m->nlines++;
    if (m->nlines >= 2 * MCM_KEEP_LINES) {   /* bound the memory: the oldest half goes, and the counts say so */
        drop_front(m, m->nlines - MCM_KEEP_LINES);
        m->cur.trimmed = 1;
    }
}

static void take_line(mcm *m, const char *line)
{
    char msg[512];
    int prio;
    long long t;
    long long seq;
    int rec = ex_kmsg_line(line, msg, sizeof msg, &prio, &t);
    if (rec && !m->first_seen) {   /* the oldest record still in the ring: a sequence number above 0 means it has wrapped */
        m->first_seen = 1;
        if (sscanf(line, "%*d,%lld", &seq) == 1 && seq > 0) m->cur.wrapped = 1;
    }
    if (!mcm_wanted(rec ? msg : line)) return;
    keep_line(m, line);
    m->last_ms = now_ms();
    if (!m->dirty) m->dirty_since = m->last_ms;
    m->dirty = 1;
}

static void read_log(mcm *m)
{
    if (m->fake_overrun) { m->fake_overrun = 0; m->lost++; }
    if (m->overrun_at && now_ms() >= m->overrun_at) { m->overrun_at = 0; m->lost++; }   /* test hook: an overrun in mid-run */
    for (;;) {
        char raw[8300];
        ssize_t r = read(m->fd, raw, sizeof raw - 1);
        if (m->fake_eio) { m->fake_eio = 0; r = -1; errno = EIO; }   /* test hook: a read error that is not "end of log" */
        if (r < 0) {
            if (errno == EPIPE) { m->lost++; continue; }   /* the log overran: lines were lost, the next record is the oldest left */
            if (errno == EINTR) continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK) {   /* any other error: the log was NOT read to its end, never "end of log" */
                m->lost++;
                snprintf(m->cur.why, sizeof m->cur.why, "the kernel log could not be read to the end (%s)", strerror(errno));
            }
            break;   /* EAGAIN: nothing more now */
        }
        if (r == 0) break;
        raw[r] = 0;
        if (m->records) {   /* /dev/kmsg: one record per read; its " KEY=value" continuation lines follow after \n */
            char *nl = strchr(raw, '\n');
            if (nl) *nl = 0;
            if ((size_t)(nl ? nl - raw : r) > MCM_LINE_MAX) raw[MCM_LINE_MAX] = 0;
            take_line(m, raw);
        } else {
            ssize_t i;
            for (i = 0; i < r; i++) {
                if (raw[i] == '\n') {
                    if (!m->skip) { m->part[m->pl] = 0; take_line(m, m->part); }
                    m->pl = 0;
                    m->skip = 0;
                } else if (m->pl < MCM_LINE_MAX) {
                    m->part[m->pl++] = raw[i];
                } else {
                    m->skip = 1;
                }
            }
        }
    }
}

static int rebuild(mcm *m)
{
    mcm_event *ev;
    int cap, n = 0;
    if (m->nlines > MCM_KEEP_LINES) {
        drop_front(m, m->nlines - MCM_KEEP_LINES);
        m->cur.trimmed = 1;
    }
    cap = m->nlines + 2;
    ev = malloc((size_t)cap * sizeof *ev);
    if (!ev) {
        m->cur.checked = 0;
        snprintf(m->cur.why, sizeof m->cur.why, "out of memory while counting");
        return 0;
    }
    n = mcm_events(m->text ? m->text : "", ev, cap);
    mcm_count(&m->cur, m->c, m->n, ev, n);   /* from scratch: the whole kept text, never added to the last counts */
    free(ev);
    return n;
}

mcm *mcm_open(const ct_core *c, int n, mcm_counts *out)
{
    const char *hook = NULL, *e;
    mcm *m;
    int t = testing(), nn = n > CT_MAX_CORES ? CT_MAX_CORES : n;
    mcm_counts none;
    if (!out) out = &none;
    memset(out, 0, sizeof *out);
    if (t) {
        hook = getenv("SRS_TEST_CPUSEE_KMSG");
        e = getenv("SRS_TEST_CPUSEE_KMSG_EPERM");
        if (e && !strcmp(e, "1")) {
            snprintf(out->why, sizeof out->why, "the kernel log cannot be read by this user (dmesg_restrict)");
            return NULL;
        }
        if (!hook || !*hook) {
            snprintf(out->why, sizeof out->why, "test mode: the real kernel log is never read");
            return NULL;
        }
    }
    m = calloc(1, sizeof *m);
    if (!m) {
        snprintf(out->why, sizeof out->why, "out of memory");
        return NULL;
    }
    if (c && nn > 0) { memcpy(m->c, c, (size_t)nn * sizeof *c); m->n = nn; }
    m->quiet_ms = MCM_QUIET_MS;
    m->stale_ms = MCM_STALE_MS;
    if (t) {
        const char *q = getenv("SRS_TEST_CPUSEE_QUIET_MS"), *o = getenv("SRS_TEST_CPUSEE_KMSG_OVERRUN");
        if (q && *q) m->quiet_ms = atoll(q);
        const char *st = getenv("SRS_TEST_CPUSEE_STALE_MS"), *ei = getenv("SRS_TEST_CPUSEE_KMSG_EIO");
        if (st && *st) m->stale_ms = atoll(st);
        m->fake_eio = ei && !strcmp(ei, "1");
        m->fake_overrun = o && !strcmp(o, "1");   /* a regular file never overruns: as /dev/kmsg's EPIPE */
        {
            const char *om = getenv("SRS_TEST_CPUSEE_KMSG_OVERRUN_MS");
            if (om && *om && atoll(om) > 0) m->overrun_at = now_ms() + atoll(om);
        }
        m->fd = open(hook, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    } else {
        m->fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);   /* a new reader starts at the oldest record */
        m->records = 1;
    }
    if (m->fd < 0) {
        int er = errno;
        if (er == EPERM || er == EACCES) snprintf(out->why, sizeof out->why, "the kernel log cannot be read by this user (dmesg_restrict)");
        else snprintf(out->why, sizeof out->why, "the kernel log cannot be read (%s)", strerror(er));
        free(m);
        return NULL;
    }
    m->cur.checked = 1;
    read_log(m);
    m->prev_n = rebuild(m);   /* at open: everything since the oldest record */
    m->dirty = 0;
    m->cur.lost = m->lost;
    *out = m->cur;
    return m;
}

int mcm_poll(mcm *m, mcm_counts *out) { return mcm_poll_at(m, 0, out, NULL, NULL); }

int mcm_poll_at(mcm *m, int now, mcm_counts *out, double *first_s, double *last_s)
{
    int more = 0;
    if (!m) return 0;
    read_log(m);
    /* rebuild from the whole kept text when the log has been quiet, or - in a storm that never goes quiet - when the counts are
       stale_ms old, or when the caller asks for it now; never event by event */
    if (m->dirty && (now || now_ms() - m->last_ms >= m->quiet_ms || now_ms() - m->dirty_since >= m->stale_ms)) {
        int n = rebuild(m);
        more = n - m->prev_n;
        m->prev_n = n;
        m->dirty = 0;
        if (more > 0 && first_s) *first_s = (double)m->dirty_since / 1000.0;
        if (more > 0 && last_s) *last_s = (double)m->last_ms / 1000.0;
    }
    m->cur.lost = m->lost;
    if (out) *out = m->cur;
    return more > 0 ? more : 0;
}

void mcm_close(mcm *m)
{
    if (!m) return;
    if (m->fd >= 0) close(m->fd);
    free(m->text);
    free(m);
}

/* ---------- the page ---------- */

static void n_text(const mcm_n *n, char *b, size_t sz)
{
    size_t o = 0;
    b[0] = 0;
#define PART(v, w) do { if ((v) > 0) o += (size_t)snprintf(b + o, o < sz ? sz - o : 0, "%s%d %s", o ? ", " : "", (v), (w)); } while (0)
    PART(n->corrected, "corrected");
    PART(n->uncorr_or_deferred, "uncorrected or deferred");
    PART(n->uncorrected, "uncorrected");
    PART(n->deferred, "deferred");
    PART(n->undecoded, "logged but not decoded");
#undef PART
    if (!o) snprintf(b, sz, "none");
}

static int n_color(const mcm_n *n)
{
    if (n->uncorr_or_deferred || n->uncorrected || n->deferred || n->undecoded) return C_RED;
    return n->corrected ? C_ORANGE : C_GREEN;
}

void mcm_render(srs_out *o, const mcm_counts *k)
{
    char b[400], label[120];
    int i, total = k->total.corrected + k->total.uncorr_or_deferred + k->total.uncorrected + k->total.deferred + k->total.undecoded;
    int partial = k->lost || k->wrapped || k->trimmed;
    if (!k->checked) {   /* never "none" or "0 errors": nobody looked */
        snprintf(b, sizeof b, "Not checked: %s", k->why[0] ? k->why : "the kernel log was not read");
        so_kv(o, "Machine checks", C_ORANGE, b);
        if (strstr(k->why, "by this user"))
            so_note(o, "The kernel keeps its log private (kernel.dmesg_restrict is 1). Run sysreport-search as root, or set kernel.dmesg_restrict to 0, "
                       "to read it. Until then SRS cannot say whether there were machine-check errors.");
        return;
    }
    if (k->wrapped) so_kv(o, "Counted", C_ORANGE, "since the oldest kernel line still kept (the kernel log has wrapped: earlier lines are gone)");
    else if (k->trimmed) so_kv(o, "Counted", C_ORANGE, "counts from the newest lines only (more than 20000 machine-check lines were logged, so the oldest are not counted)");
    else so_kv(o, "Counted", C_VALUE, "since boot");
    if (k->wrapped && k->trimmed) so_kv(o, "Note", C_ORANGE, "counts from the newest lines only (more than 20000 machine-check lines were logged)");
    if (k->lost) so_kv(o, "Warning", C_ORANGE, "some kernel lines were lost: errors may have been missed");
    if (k->why[0]) so_kv(o, "Warning", C_ORANGE, k->why);
    if (!total) {
        if (partial) so_kv(o, "Machine checks", C_ORANGE, "none found in the lines that were read (see above: lines that are gone are not counted)");
        else so_kv(o, "Machine checks", C_GREEN, "no machine-check errors in the kernel log since boot");
        return;
    }
    if (!k->total.corrected && partial) snprintf(b, sizeof b, "0  (in the lines that were read; see the warning above)");
    else snprintf(b, sizeof b, "%d  (the hardware fixed it)", k->total.corrected);
    so_kv(o, "Corrected errors", k->total.corrected ? C_ORANGE : (partial ? C_VALUE : C_GREEN), b);
    if (k->total.uncorr_or_deferred || (!k->total.uncorrected && !k->total.deferred)) {
        if (!k->total.uncorr_or_deferred && partial) snprintf(b, sizeof b, "0  (in the lines that were read; see the warning above)");
        else snprintf(b, sizeof b, "%d", k->total.uncorr_or_deferred);
        so_kv(o, "Uncorrected or deferred", k->total.uncorr_or_deferred ? C_RED : (partial ? C_VALUE : C_GREEN), b);
    }
    if (k->total.uncorrected) { snprintf(b, sizeof b, "%d", k->total.uncorrected); so_kv(o, "Uncorrected errors", C_RED, b); }
    if (k->total.deferred) { snprintf(b, sizeof b, "%d", k->total.deferred); so_kv(o, "Deferred errors", C_RED, b); }
    if (k->total.undecoded) {
        snprintf(b, sizeof b, "%d  (logged, but the kernel log does not say which core or unit; may be corrected or not)", k->total.undecoded);
        so_kv(o, "Logged but not decoded", C_RED, b);
    }
    if (!k->total.uncorrected && !k->total.deferred)
        so_note(o, "(deferred errors are counted with uncorrected ones in this version)");
    if (k->ncore) {
        so_par(o);
        so_b(o, C_LABEL, "Per core");
        so_par(o);
        for (i = 0; i < k->ncore; i++) {
            if (k->core[i] >= 0) snprintf(label, sizeof label, "Core %d", k->core[i]);
            else snprintf(label, sizeof label, "CPU %d (not in the core list)", -1 - k->core[i]);
            n_text(&k->per_core[i], b, sizeof b);
            so_kv(o, label, n_color(&k->per_core[i]), b);
        }
    }
    if (k->shared.corrected || k->shared.uncorr_or_deferred || k->shared.uncorrected || k->shared.deferred || k->shared.undecoded) {
        so_par(o);
        n_text(&k->shared, b, sizeof b);
        so_kv(o, "Not one core's", n_color(&k->shared), b);
        so_note(o, "(the shared L3 cache, the memory controller and other shared units, and reports the kernel log could not tie to a core)");
    }
    if (k->nbank) {
        so_par(o);
        so_b(o, C_LABEL, "Per bank (unit)");
        so_par(o);
        for (i = 0; i < k->nbank; i++) {
            char c[300];
            if (k->what[i][0]) snprintf(label, sizeof label, "Bank %d (%s)", k->bank[i], k->what[i]);
            else snprintf(label, sizeof label, "Bank %d", k->bank[i]);
            n_text(&k->per_bank[i], c, sizeof c);
            snprintf(b, sizeof b, "%s - %s", c, unit_plain(k->what[i]));
            so_kv(o, label, n_color(&k->per_bank[i]), b);
        }
    }
    if (k->nlast) {
        so_par(o);
        so_b(o, C_LABEL, "Newest reports (newest first)");
        so_par(o);
        for (i = 0; i < k->nlast; i++) {
            mcm_line(&k->last[i], b, sizeof b);
            so_lines(o, C_BLACK, b);
        }
    }
}
