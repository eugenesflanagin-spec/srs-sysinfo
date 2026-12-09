/* mce_watch.c - machine-check reports from the kernel log, tied to CPUs (see mce_watch.h).
 * A report is a block of lines ("mce: [Hardware Error]: Machine check events logged", "Corrected error ...",
 * "CPU:3 (19:61:2) MC3_STATUS[...]", "<unit> Ext. Error Code: 1", ...). A block is complete at the next block's start
 * or, when read live, after 1 s of quiet.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "mce_watch.h"

#include "explain.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MW_QUEUE 128
#define MW_QUIET_US 1000000LL
#define MW_MEMFAIL 32            /* hwpoison lines kept per poll; more are counted */

/* the block being read, and where finished events go.
 * Block start = the decoder's own class line (Corrected / Uncorrected / Deferred), which the kernel prints just before the
 * CPU line in the same work item. The "Machine check events logged" header comes from mce_log() at the time of the error,
 * long before the decode lines (a burst gives several headers first, and a header can land inside an earlier block), so it
 * is only a hint: "one more error was logged". A hint that no block ever matches (the error was never decoded) becomes an
 * event with cpu -1 at flush time, so "errors were logged but could not be tied to a core" is not read as 0 errors. */
typedef struct {
    int open;            /* a block has started */
    int has_cpu;         /* its CPU line was seen */
    int seen_class;      /* a class line was seen (it says corrected or not) */
    int hints;           /* headers not yet matched by a block */
    mce_event cur;
    mce_event *out;
    int n, max;
} mw_parser;

/* Only these AMD SMCA units belong to one core. Everything else (L3 Cache, Unified Memory Controller, Coherent Station,
   "Power, Interrupts, etc.", PSP, SMU, NBIO, PCIe, GMI, Die to Die, "Bank N is reserved", unknown units, no unit at all)
   is shared: not tied to a core, so it must never be counted against the CPU that happened to poll the bank.
   Names are the kernel's smca_long_names (drivers/edac/mce_amd.c). */
static int mw_core_unit(const char *what)
{
    static const char *const core[] = { "Load Store Unit", "Instruction Fetch Unit", "L2 Cache", "Decode Unit",
                                        "Execution Unit", "Floating Point Unit" };
    size_t i;
    for (i = 0; i < sizeof core / sizeof *core; i++)
        if (!strcmp(what, core[i])) return 1;
    return 0;
}

static void mw_begin(mw_parser *p, long long t_us)
{
    memset(&p->cur, 0, sizeof p->cur);
    p->cur.cpu = -1;
    p->cur.bank = -1;
    p->cur.corrected = 0;   /* nothing says it was corrected: not assumed */
    p->cur.t_us = t_us;
    p->open = 1;
    p->has_cpu = 0;
    p->seen_class = 0;
    if (p->hints > 0) p->hints--;
}

static void mw_emit(mw_parser *p, const mce_event *e)
{
    if (p->n < p->max) p->out[p->n++] = *e;
}

static void mw_finish(mw_parser *p)
{
    if (p->open) {
        mce_event e = p->cur;
        e.shared = !p->has_cpu || !mw_core_unit(e.what);
        mw_emit(p, &e);
    }
    p->open = 0;
    p->has_cpu = 0;
    p->seen_class = 0;
}

/* everything still waiting is complete: the open block, and each header no block matched (cpu -1, shared) */
static void mw_flush(mw_parser *p)
{
    mw_finish(p);
    while (p->hints > 0) {
        mce_event e;
        memset(&e, 0, sizeof e);
        e.cpu = -1;
        e.bank = -1;
        e.shared = 1;
        mw_emit(p, &e);
        p->hints--;
    }
}

/* 1 = a line of a machine-check report (the quiet timer counts only these) */
static int mw_line(mw_parser *p, const char *m, long long t_us)
{
    const char *s;
    while (*m == ' ' || *m == '\t') m++;
    if (!*m || *m == '#') return 0;
    if (!strstr(m, "[Hardware Error]")) return 0;
    if (strstr(m, "Machine check events logged")) {
        p->hints++;   /* a hint only: never ends or starts a block */
        return 1;
    }
    if (strstr(m, "Corrected error") || strstr(m, "Uncorrected") || strstr(m, "Deferred error")) {
        mw_finish(p);
        mw_begin(p, t_us);
        p->cur.corrected = strstr(m, "Corrected error") != NULL;
        p->seen_class = 1;
        return 1;
    }
    if ((s = strstr(m, "CPU:")) && isdigit((unsigned char)s[4]) && strstr(s, "_STATUS[")) {   /* the decoded form */
        const char *b = strstr(s, " MC");
        if (p->has_cpu) {   /* a second CPU line in one block: a block of its own */
            int corr = p->cur.corrected, cls = p->seen_class;
            mw_finish(p);
            mw_begin(p, t_us);
            p->cur.corrected = corr;
            p->seen_class = cls;
        } else if (!p->open) {
            mw_begin(p, t_us);
        }
        p->cur.cpu = atoi(s + 4);
        p->cur.bank = b && isdigit((unsigned char)b[3]) ? atoi(b + 3) : -1;
        p->has_cpu = 1;
        if (!p->seen_class) {   /* no class line: the status flags say */
            if (strstr(s, "|UE|")) p->cur.corrected = 0;
            else if (strstr(s, "|CE|")) p->cur.corrected = 1;
        }
        return 1;
    }
    if ((s = strstr(m, "CPU ")) && isdigit((unsigned char)s[4]) && (s = strstr(s, ": Machine Check"))) {
        /* the kernel's undecoded form (Intel, or AMD without edac_mce_amd):
           "[Hardware Error]: CPU %d: Machine Check%s: %Lx Bank %d: %016Lx". It has no class line and no unit name, so the
           unit is unknown (shared) and "corrected" comes from the status word: bit 61 (UC) set = not corrected; an
           unreadable status = not corrected (an unknown error is never counted as harmless) */
        const char *c = strstr(m, "CPU ");
        const char *bk = strstr(s, " Bank ");
        const char *last;
        int uc = 1;
        if (p->open) mw_finish(p);
        mw_begin(p, t_us);
        p->cur.cpu = atoi(c + 4);
        p->cur.bank = bk && isdigit((unsigned char)bk[6]) ? atoi(bk + 6) : -1;
        p->has_cpu = 1;
        if (bk && (last = strchr(bk + 6, ':'))) {
            unsigned long long st;
            char *end;
            st = strtoull(last + 1, &end, 16);
            if (end != last + 1) uc = !strstr(s, "Exception") ? (int)((st >> 61) & 1) : 1;
        }
        p->cur.corrected = !uc;
        return 1;
    }
    if (!p->open) return 1;
    if ((s = strstr(m, " Ext. Error Code")) && p->has_cpu && !p->cur.what[0]) {
        const char *a = strstr(m, "]: ");
        a = a ? a + 3 : m;
        snprintf(p->cur.what, sizeof p->cur.what, "%.*s", (int)(s - a), a);
    }
    return 1;
}

/* one line of the log: a /dev/kmsg record or plain text; 1 = a machine-check line */
static int mw_feed(mw_parser *p, const char *line)
{
    char msg[512];
    long long t = 0;
    int prio;
    if (ex_kmsg_line(line, msg, sizeof msg, &prio, &t)) return mw_line(p, msg, t);
    return mw_line(p, line, 0);
}

int mce_class(const mce_event *e)
{
    if (!e) return MCE_C_UNTIED;
    if (!e->shared) return MCE_C_CORE;
    if (!strcmp(e->what, "Unified Memory Controller")) return MCE_C_MEM;
    if (e->cpu < 0 || !e->what[0]) return MCE_C_UNTIED;
    return MCE_C_FABRIC;
}

/* The one pinned pattern (a superset of data/explain/cpu.txt's mem-hardware-memory-failure match): the prefix form
 *     ^Memory failure: 0x[0-9a-f]+:<space>
 * at the start of a message; 1 and the pfn. mce_watch.c does not load the explain data. */
static int mw_memfail_line(const char *m, unsigned long long *pfn)
{
    static const char pre[] = "Memory failure: 0x";
    const char *q;
    char *end;
    if (strncmp(m, pre, sizeof pre - 1)) return 0;
    q = m + sizeof pre - 1;
    for (end = (char *)q; (*end >= '0' && *end <= '9') || (*end >= 'a' && *end <= 'f'); end++) {}
    if (end == q || end[0] != ':' || end[1] != ' ') return 0;
    *pfn = strtoull(q, NULL, 16);
    return 1;
}

int mce_parse_text(const char *text, mce_event *ev, int max)
{
    mw_parser p;
    const char *q = text;
    memset(&p, 0, sizeof p);
    if (!text || !ev || max <= 0) return 0;
    p.out = ev;
    p.max = max;
    while (*q) {
        const char *nl = strchr(q, '\n');
        size_t l = nl ? (size_t)(nl - q) : strlen(q);
        char line[640];
        snprintf(line, sizeof line, "%.*s", (int)(l < sizeof line - 1 ? l : sizeof line - 1), q);
        mw_feed(&p, line);
        q += l + (nl ? 1 : 0);
    }
    mw_flush(&p);
    return p.n;
}

struct mce_watch {
    int fd;
    int records;            /* /dev/kmsg: one record per read() */
    mw_parser p;
    mce_event q[MW_QUEUE];  /* finished, not yet polled */
    int nq;
    char buf[1024];         /* the partial line (test file) */
    size_t bl;
    int skip;               /* the current over-long line is being dropped */
    long long last_us;      /* monotonic time of the last machine-check line (other log lines do not count) */
    int lost;               /* times the kernel log overran (EPIPE: lines were lost before SRS read them) */
    struct { unsigned long long pfn; long long t_us; } mf[MW_MEMFAIL];   /* "Memory failure" lines of the last poll */
    int nmf, mf_lost, mf_read;  /* mf_read: how many of them mce_memfail has handed out since the poll */
    int fake_overrun;       /* test hook SRS_TEST_CYCLER_KMSG_OVERRUN=1: the first read counts as an overrun */
};

static long long mw_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

mce_watch *mce_open(char *why, size_t n)
{
    const char *t = getenv("SRS_TEST_CYCLER_KMSG");
    const char *ts = getenv("SRS_TESTING");
    mce_watch *w;
    if (why && n) why[0] = 0;
    if (!ts || strcmp(ts, "1")) t = NULL;   /* the made-up log only in a test, as every other seam */
    w = calloc(1, sizeof *w);
    if (!w) {
        if (why) snprintf(why, n, "errors not checked: out of memory");
        return NULL;
    }
    if (t && *t) {   /* tests: a text file, read from its start and followed */
        const char *o = getenv("SRS_TEST_CYCLER_KMSG_OVERRUN");
        w->fd = open(t, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        w->fake_overrun = o && !strcmp(o, "1");   /* a regular file never overruns: as /dev/kmsg's EPIPE */
    } else {
        w->fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        w->records = 1;
        if (w->fd >= 0 && lseek(w->fd, 0, SEEK_END) < 0) {   /* only what the kernel writes from now on */
            int e = errno;
            if (why) snprintf(why, n, "errors not checked: the kernel log cannot be read (cannot go to its end: %s)", strerror(e));
            close(w->fd);
            free(w);
            return NULL;
        }
    }
    if (w->fd < 0) {
        int e = errno;
        if (why) {
            if (e == EPERM || e == EACCES)
                snprintf(why, n, "errors not checked: the kernel log cannot be read by this user (dmesg_restrict)");
            else
                snprintf(why, n, "errors not checked: the kernel log cannot be read (%s)", strerror(e));
        }
        free(w);
        return NULL;
    }
    w->p.out = w->q;
    w->p.max = MW_QUEUE;
    return w;
}

static int mw_drain(mce_watch *w, mce_event *ev, int max);

static void mw_take(mce_watch *w, const char *line)
{
    {   /* hwpoison lines are not machine-check lines: kept on the side, then fed on (mw_line drops them) */
        char msg[512];
        long long t = 0;
        int prio;
        unsigned long long pfn;
        const char *m = ex_kmsg_line(line, msg, sizeof msg, &prio, &t) ? msg : line;
        if (m == line) t = 0;
        if (mw_memfail_line(m, &pfn)) {
            if (w->nmf < MW_MEMFAIL) { w->mf[w->nmf].pfn = pfn; w->mf[w->nmf].t_us = t; w->nmf++; }
            else w->mf_lost++;
        }
    }
    if (mw_feed(&w->p, line)) w->last_us = mw_now();
    w->nq = w->p.n;
}

int mce_poll(mce_watch *w, mce_event *ev, int max)
{
    if (!w || !ev || max <= 0) return 0;
    if (w->fake_overrun) { w->fake_overrun = 0; w->lost++; }
    w->mf_lost += w->nmf - w->mf_read;   /* lines of the last poll nobody read: counted as lost, never dropped silently */
    w->nmf = w->mf_read = 0;
    for (;;) {
        char raw[8300];
        ssize_t r = read(w->fd, raw, sizeof raw - 1);
        if (r < 0) {
            if (errno == EPIPE) { w->lost++; continue; }   /* /dev/kmsg overrun: lines were lost; the next record is the oldest left */
            if (errno == EINTR) continue;
            break;   /* EAGAIN: nothing more now */
        }
        if (r == 0) break;
        raw[r] = 0;
        if (w->records) {
            char *nl = strchr(raw, '\n');
            if (nl) *nl = 0;   /* one record; its " KEY=value" continuation lines follow after \n and carry no report */
            mw_take(w, raw);
        } else {
            ssize_t i;
            for (i = 0; i < r; i++) {
                if (raw[i] == '\n') {
                    if (!w->skip) {
                        w->buf[w->bl] = 0;
                        mw_take(w, w->buf);
                    }
                    w->bl = 0;
                    w->skip = 0;
                } else if (w->bl + 1 < sizeof w->buf) {
                    w->buf[w->bl++] = raw[i];
                } else {
                    w->skip = 1;
                }
            }
        }
        if (w->p.n >= MW_QUEUE - 1) break;
    }
    if ((w->p.open || w->p.hints) && mw_now() - w->last_us >= MW_QUIET_US) {   /* 1 s without a report line ends it */
        mw_flush(&w->p);
        w->nq = w->p.n;
    }
    return mw_drain(w, ev, max);
}

int mce_flush(mce_watch *w, mce_event *ev, int max)
{
    if (!w || !ev || max <= 0) return 0;
    mw_flush(&w->p);
    w->nq = w->p.n;
    return mw_drain(w, ev, max);
}

static int mw_drain(mce_watch *w, mce_event *ev, int max)
{
    int n;
    n = w->nq < max ? w->nq : max;
    memcpy(ev, w->q, (size_t)n * sizeof *ev);
    memmove(w->q, w->q + n, (size_t)(w->nq - n) * sizeof *ev);
    w->nq -= n;
    w->p.n = w->nq;
    return n;
}

int mce_lost(const mce_watch *w) { return w ? w->lost : 0; }

int mce_memfail(mce_watch *w, unsigned long long *pfn, long long *t_us, int max)
{
    int i, n;
    if (!w || !pfn || max <= 0) return 0;
    n = w->nmf < max ? w->nmf : max;
    for (i = 0; i < n; i++) {
        pfn[i] = w->mf[i].pfn;
        if (t_us) t_us[i] = w->mf[i].t_us;
    }
    if (n > w->mf_read) w->mf_read = n;
    return n;
}

int mce_memfail_lost(const mce_watch *w) { return w ? w->mf_lost : 0; }

void mce_close(mce_watch *w)
{
    if (!w) return;
    if (w->fd >= 0) close(w->fd);
    free(w);
}
