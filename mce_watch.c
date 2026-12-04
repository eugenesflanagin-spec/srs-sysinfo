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

/* the block being read, and where finished events go */
typedef struct {
    int open;            /* a block has started */
    int has_cpu;         /* its CPU:/MC_STATUS line was seen */
    int seen_class;      /* a "Corrected"/"Uncorrected" line was seen */
    mce_event cur;
    mce_event *out;
    int n, max;
} mw_parser;

static void mw_begin(mw_parser *p, long long t_us)
{
    memset(&p->cur, 0, sizeof p->cur);
    p->cur.cpu = -1;
    p->cur.bank = -1;
    p->cur.corrected = 1;
    p->cur.t_us = t_us;
    p->open = 1;
    p->has_cpu = 0;
    p->seen_class = 0;
}

static void mw_finish(mw_parser *p)
{
    if (p->open && p->has_cpu && p->n < p->max) p->out[p->n++] = p->cur;
    p->open = 0;
    p->has_cpu = 0;
    p->seen_class = 0;
}

static int mw_shared(const char *what)
{
    return strstr(what, "L3 Cache") || strstr(what, "Unified Memory Controller") || strstr(what, "Data Fabric") ||
           strstr(what, "Coherent Slave");
}

/* one message (no kernel prefix) */
static void mw_line(mw_parser *p, const char *m, long long t_us)
{
    const char *s;
    while (*m == ' ' || *m == '\t') m++;
    if (!*m || *m == '#') return;
    if (strstr(m, "Machine check events logged")) {
        mw_finish(p);
        mw_begin(p, t_us);
        return;
    }
    if (!strstr(m, "[Hardware Error]")) return;
    if (strstr(m, "Corrected error") || strstr(m, "Uncorrected") || strstr(m, "Deferred error")) {
        /* a header without the "events logged" line before it (older kernels), or one after a finished CPU line */
        if (!p->open || p->has_cpu) {
            mw_finish(p);
            mw_begin(p, t_us);
        }
        p->cur.corrected = strstr(m, "Corrected error") != NULL;
        p->seen_class = 1;
        return;
    }
    if (!p->open) return;
    if ((s = strstr(m, "CPU:")) && isdigit((unsigned char)s[4]) && strstr(s, "_STATUS[")) {
        const char *b = strstr(s, " MC");
        int cpu = atoi(s + 4);
        int bank = b && isdigit((unsigned char)b[3]) ? atoi(b + 3) : -1;
        if (p->has_cpu) {   /* a second CPU line in one block: it is a block of its own */
            mce_event keep = p->cur;
            int cls = p->seen_class;
            mw_finish(p);
            mw_begin(p, t_us);
            p->cur.corrected = keep.corrected;
            p->seen_class = cls;
        }
        p->cur.cpu = cpu;
        p->cur.bank = bank;
        p->has_cpu = 1;
        if (!p->seen_class) {   /* no header line: the status flags say */
            if (strstr(s, "|UE|")) p->cur.corrected = 0;
            else if (strstr(s, "|CE|")) p->cur.corrected = 1;
        }
        return;
    }
    if ((s = strstr(m, " Ext. Error Code")) && p->has_cpu && !p->cur.what[0]) {
        const char *a = strstr(m, "]: ");
        a = a ? a + 3 : m;
        snprintf(p->cur.what, sizeof p->cur.what, "%.*s", (int)(s - a), a);
        p->cur.shared = mw_shared(p->cur.what);
    }
}

/* one line of the log: a /dev/kmsg record or plain text */
static void mw_feed(mw_parser *p, const char *line)
{
    char msg[512];
    long long t = 0;
    int prio;
    if (ex_kmsg_line(line, msg, sizeof msg, &prio, &t)) mw_line(p, msg, t);
    else mw_line(p, line, 0);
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
    mw_finish(&p);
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
    long long last_us;      /* monotonic time of the last line of the open block */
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
        w->fd = open(t, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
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

static void mw_take(mce_watch *w, const char *line)
{
    mw_feed(&w->p, line);
    w->nq = w->p.n;
    w->last_us = mw_now();
}

int mce_poll(mce_watch *w, mce_event *ev, int max)
{
    int n;
    if (!w || !ev || max <= 0) return 0;
    for (;;) {
        char raw[8300];
        ssize_t r = read(w->fd, raw, sizeof raw - 1);
        if (r < 0) {
            if (errno == EPIPE || errno == EINTR) continue;   /* /dev/kmsg overrun: the next record is the oldest left */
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
    if (w->p.open && w->p.has_cpu && mw_now() - w->last_us >= MW_QUIET_US) {   /* 1 s of quiet ends the block */
        mw_finish(&w->p);
        w->nq = w->p.n;
    }
    n = w->nq < max ? w->nq : max;
    memcpy(ev, w->q, (size_t)n * sizeof *ev);
    memmove(w->q, w->q + n, (size_t)(w->nq - n) * sizeof *ev);
    w->nq -= n;
    w->p.n = w->nq;
    return n;
}

void mce_close(mce_watch *w)
{
    if (!w) return;
    if (w->fd >= 0) close(w->fd);
    free(w);
}
