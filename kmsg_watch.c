/* kmsg_watch.c - the kernel-log reader behind gpu-burn --watch-kernel (see kmsg_watch.h).
 *
 * The patterns are the driver messages of amdgpu (ring timeout, GPU reset, MODE1 / MODE2 reset, VRAM lost, device lost
 * from the bus, parser error), NVIDIA's "NVRM: Xid" lines and, best effort, i915 / xe. They are in ONE table below,
 * with tests (tests/gpu-burn-json-test.sh, tests/kmsg_fixtures). Kernel wording changes between versions: a driver error
 * line that is not in the table is kept and shown ("other"), never silently dropped.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "kmsg_watch.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

struct kw {
    int fd;
    int records;                 /* /dev/kmsg: one record per read; a text file: a stream of lines */
    double t0;
    char buf[8192];              /* a text file's unfinished last line */
    size_t len;
    int nev, nother;
    kw_event ev[KW_MAXEV];       /* the newest events (the oldest is dropped when it is full) */
    long total, noaddr;          /* every event taken; those that name no card (they count for every card) */
    long soft_total, soft_noaddr;   /* ... of them, the lines that are no reset themselves (a program's lost GPU context:
                                       "Failed to initialize parser"; RTM review M27) */
    int ncard;
    struct { char pci[16]; long n, soft; kw_event first; } card[KW_MAXCARDS];   /* the events of each card, never capped (and
                                                                            how many of them are such lines), and its first
                                                                            one (kept when newer lines push it out) */
    kw_event first_noaddr;       /* the first event that named no card (noaddr > 0) */
    long lost;                   /* 3.0 Codex review run 3 F8: kernel lines the watch could not take (the log overran it, a
                                    read error, a record or line too long): a reset may be among them */
    char other[KW_MAXOTHER][200];
    const char *otherp[KW_MAXOTHER];
    char host[256];              /* this PC's host name ("" = none worth masking): masked in what is kept (F22) */
};

static double kw_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* 3.0 Codex review run 3 F22: what the watch keeps of a kernel line (its text, the program it names, a driver error line
   not in the table) goes into gpu-burn's JSON and messages and a search's run log. The host name (as a whole word, any
   case) and anything shaped like a UUID are masked with X there, as SRS's saved reports mask them */
static int kw_an(char c) { return isalnum((unsigned char)c) != 0; }
static void kw_mask(char *p, size_t n) { size_t i; for (i = 0; i < n && p[i]; i++) if (kw_an(p[i])) p[i] = 'X'; }
static int kw_uuid_at(const char *s, size_t i, size_t l)
{
    static const int grp[] = { 8, 4, 4, 4, 12 };
    size_t k = i;
    int g, j;
    if (i + 36 > l || (i && kw_an(s[i - 1]))) return 0;
    for (g = 0; g < 5; g++) {
        for (j = 0; j < grp[g]; j++, k++) if (!isxdigit((unsigned char)s[k])) return 0;
        if (g < 4) { if (s[k] != '-') return 0; k++; }
    }
    return k >= l || !kw_an(s[k]);
}
static void kw_scrub(const kw *k, char *s)
{
    size_t i, l = strlen(s), hl = strlen(k->host);
    for (i = 0; i < l; i++) {
        if (kw_uuid_at(s, i, l)) { kw_mask(s + i, 36); i += 35; continue; }
        if (hl && i + hl <= l && !strncasecmp(s + i, k->host, hl) && (i == 0 || !kw_an(s[i - 1])) && !kw_an(s[i + hl])) { kw_mask(s + i, hl); i += hl - 1; }
    }
}

/* strstr without regard to case (the drivers write "MODE1 reset" and "GPU mode1 reset"). A needle that starts with a
   letter must start a word: "ring " is not found in "during " */
static const char *has(const char *s, const char *needle)
{
    size_t n = strlen(needle);
    const char *p;
    for (p = s; *p; p++)
        if (!strncasecmp(p, needle, n) && (p == s || !isalpha((unsigned char)needle[0]) || !isalpha((unsigned char)p[-1]))) return p;
    return NULL;
}

/* ---- the pattern table: a line is a GPU line when it has one of the driver words, and then the first row whose
   needles are all in it names the kind ---- */
static const char *const kw_drivers[] = { "amdgpu", "radeon", "[drm", "NVRM", "i915", " xe ", "nouveau", NULL };
static const struct { const char *kind, *a, *b; } kw_rows[] = {
    { "ring-timeout",   "ring ",                         " timeout" },    /* amdgpu / radeon: ring gfx_0.0.0 timeout */
    { "gpu-reset-done", "GPU reset",                     "succeeded" },   /* amdgpu: GPU reset(2) succeeded! */
    { "gpu-reset-done", "GPU reset end",                 NULL },          /* amdgpu: GPU reset end with ret = 0 */
    { "gpu-reset",      "GPU reset begin",               NULL },          /* amdgpu: GPU reset begin! */
    { "gpu-reset",      "MODE1 reset",                   NULL },          /* amdgpu: MODE1 reset / GPU mode1 reset */
    { "gpu-reset",      "MODE2 reset",                   NULL },
    { "gpu-reset",      "VRAM is lost",                  NULL },          /* amdgpu: VRAM is lost due to GPU reset! */
    { "device-lost",    "device lost from bus",          NULL },          /* amdgpu */
    { "parser-error",   "Failed to initialize parser",   NULL },          /* amdgpu, after a reset: a program's old context */
    { "nvidia-xid",     "NVRM: Xid",                     NULL },          /* NVIDIA: every Xid report */
    { "gpu-hang",       "GPU HANG",                      NULL },          /* i915 */
    { "gpu-reset",      "Resetting chip",                NULL },          /* i915 */
    { "gpu-reset",      "Resetting rcs",                 NULL },          /* i915: engine reset */
    { "gpu-reset",      "Engine reset",                  NULL },          /* xe */
};

/* "0000:03:00.0" anywhere in the line (NVIDIA writes "PCI:0000:01:00", with no function number). The domain is 4 to 8
   hex digits, taken whole from where its digits begin (3.0 triple check: "10000:03:00.0" is not "0000:03:00.0") */
static void find_pci(const char *line, char *out, size_t n)
{
    const char *s;
    out[0] = 0;
    for (s = line; *s; s++) {
        int i, d = 0, ok = 1;
        const char *b;
        if (s > line && isxdigit((unsigned char)s[-1])) continue;   /* not the start of a run of hex digits */
        while (d < 9 && isxdigit((unsigned char)s[d])) d++;
        if (d < 4 || d > 8 || s[d] != ':') continue;
        b = s + d;   /* ":hh:hh" */
        for (i = 0; i < 6 && ok; i++) ok = i == 0 || i == 3 ? b[i] == ':' : isxdigit((unsigned char)b[i]) != 0;
        if (!ok) continue;
        if (b[6] == '.' && b[7] >= '0' && b[7] <= '7' && !isxdigit((unsigned char)b[8])) i = d + 8;
        else if (!isxdigit((unsigned char)b[6]) && b[6] != '.') i = d + 6;
        else continue;
        if ((size_t)i >= n) return;
        memcpy(out, s, (size_t)i);
        out[i] = 0;
        for (i = 0; out[i]; i++) out[i] = (char)tolower((unsigned char)out[i]);
        return;
    }
}

/* the word after a needle, up to a space, comma or end ("ring gfx_0.0.0 timeout" -> gfx_0.0.0) */
static void word_after(const char *s, const char *needle, char *out, size_t n)
{
    const char *p = has(s, needle);
    size_t k = 0;
    out[0] = 0;
    if (!p) return;
    p += strlen(needle);
    while (*p == ' ' || *p == ':' || *p == '(') p++;
    while (*p && *p != ' ' && *p != ',' && *p != ')' && *p != '\n' && k + 1 < n) out[k++] = *p++;
    out[k] = 0;
}

const char *kw_classify(const char *line, char *pci, size_t pn, char *detail, size_t dn)
{
    size_t i;
    int gpu = 0;
    if (pci && pn) pci[0] = 0;
    if (detail && dn) detail[0] = 0;
    for (i = 0; kw_drivers[i]; i++) if (strstr(line, kw_drivers[i])) gpu = 1;
    if (!gpu) return NULL;
    for (i = 0; i < sizeof kw_rows / sizeof kw_rows[0]; i++) {
        const char *k = kw_rows[i].kind;
        if (!has(line, kw_rows[i].a) || (kw_rows[i].b && !has(line, kw_rows[i].b))) continue;
        if (pci && pn) find_pci(line, pci, pn);
        if (detail && dn) {
            if (!strcmp(k, "ring-timeout")) word_after(line, "ring ", detail, dn);
            else if (!strcmp(k, "nvidia-xid")) {   /* NVRM: Xid (PCI:0000:01:00): 79, pid=... */
                const char *p = has(line, "): ");
                if (p) snprintf(detail, dn, "Xid %d", atoi(p + 3));
            } else if (has(line, "MODE1")) snprintf(detail, dn, "MODE1");
            else if (has(line, "MODE2")) snprintf(detail, dn, "MODE2");
        }
        return k;
    }
    return NULL;
}

/* the message part of a line: after "prio,seq,time,flags;" (/dev/kmsg) or after a "[  123.456] " time stamp (dmesg) */
static const char *msg_of(const char *l)
{
    const char *p = l;
    if (isdigit((unsigned char)*p)) {
        const char *semi = strchr(l, ';');
        const char *q;
        for (q = l; semi && q < semi && (isdigit((unsigned char)*q) || *q == ',' || *q == '-' || isalpha((unsigned char)*q)); q++) ;
        if (semi && q == semi) return semi + 1;
    }
    if (*p == '[') {
        const char *e = strchr(p, ']');
        const char *q;
        for (q = p + 1; e && q < e && (isdigit((unsigned char)*q) || *q == '.' || *q == ' '); q++) ;
        if (e && q == e) { p = e + 1; while (*p == ' ') p++; }
    }
    return p;
}

/* the uncapped counters: one more event of this card (pci "" = it names none); soft = a line that is no reset itself (a
   program's lost GPU context), counted apart too. Returns where its first event is kept when this is the first one
   (filled in by the caller), else NULL */
static kw_event *count(kw *k, const char *pci, int soft)
{
    int i;
    k->total++;
    k->soft_total += soft;
    if (!pci[0] || k->ncard >= KW_MAXCARDS) {   /* none named, or more cards than counted one by one: it counts for every card */
        for (i = 0; pci[0] && i < k->ncard; i++) if (!strcmp(k->card[i].pci, pci)) { k->card[i].n++; k->card[i].soft += soft; return NULL; }
        k->soft_noaddr += soft;
        return k->noaddr++ ? NULL : &k->first_noaddr;
    }
    for (i = 0; i < k->ncard; i++) if (!strcmp(k->card[i].pci, pci)) { k->card[i].n++; k->card[i].soft += soft; return NULL; }
    snprintf(k->card[k->ncard].pci, sizeof k->card[0].pci, "%s", pci);
    k->card[k->ncard].n = 1;
    k->card[k->ncard].soft = soft;
    return &k->card[k->ncard++].first;
}

static void take_line(kw *k, const char *raw)
{
    const char *m = msg_of(raw), *kind, *p;
    char pci[16], detail[48];
    kw_event *e, *first, *last = k->nev ? &k->ev[k->nev - 1] : NULL;
    /* the driver names the program it blames on its own line, right after the ring timeout */
    if (last && !last->process[0] && !strcmp(last->kind, "ring-timeout") && strstr(m, "amdgpu") &&
        ((p = has(m, "process ")) || (p = has(m, "Process "))) && has(m, " pid ")) {
        size_t n = 0;
        p += 8;
        if (!strncasecmp(p, "information: process ", 21)) p += 21;
        while (*p && *p != ' ' && n + 1 < sizeof last->process) last->process[n++] = *p++;
        last->process[n] = 0;
        kw_scrub(k, last->process);
        {   /* ... and on that card's first event when this was it */
            int i;
            kw_event *f = !last->pci[0] ? &k->first_noaddr : NULL;
            for (i = 0; !f && i < k->ncard; i++) if (!strcmp(k->card[i].pci, last->pci)) f = &k->card[i].first;
            if (f && f->t_s == last->t_s && !strcmp(f->kind, last->kind) && !f->process[0]) snprintf(f->process, sizeof f->process, "%s", last->process);
        }
        return;
    }
    kind = kw_classify(m, pci, sizeof pci, detail, sizeof detail);
    if (!kind) {
        if (k->nother < KW_MAXOTHER && (strstr(m, "amdgpu") || strstr(m, "NVRM") || strstr(m, "i915") || strstr(m, "[drm")) && strstr(m, "ERROR")) {
            snprintf(k->other[k->nother], sizeof k->other[0], "%.199s", m);
            kw_scrub(k, k->other[k->nother]);
            k->otherp[k->nother] = k->other[k->nother];
            k->nother++;
        }
        return;
    }
    if (has(m, "VRAM is lost")) {   /* part of the reset that is already listed: mark it, no line of its own (but counted) */
        int i;
        for (i = k->nev - 1; i >= 0; i--)
            if (!strncmp(k->ev[i].kind, "gpu-reset", 9) && (!pci[0] || !k->ev[i].pci[0] || !strcmp(pci, k->ev[i].pci))) {
                kw_event *f;
                k->ev[i].vram_lost = 1;
                if ((f = count(k, k->ev[i].pci, 0))) *f = k->ev[i];
                return;
            }
    }
    if (!strcmp(kind, "gpu-reset")) {   /* one reset is several lines (begin, MODE1 reset, GPU mode1 reset): one event */
        int i;
        for (i = k->nev - 1; i >= 0; i--) {
            kw_event *r = &k->ev[i];
            if (kw_now() - k->t0 - r->t_s > 10) break;
            if (pci[0] && r->pci[0] && strcmp(pci, r->pci)) continue;
            if (!strcmp(r->kind, "gpu-reset-done")) break;   /* that reset is over: this is a new one */
            if (strcmp(r->kind, "gpu-reset")) continue;
            if (!r->detail[0]) snprintf(r->detail, sizeof r->detail, "%s", detail);
            /* 3.0 triple check: one event, but the line is counted - a second reset within 10 s is not lost, and a quiet
               wait that counts this card's lines ends 15 s after the LAST one */
            { kw_event *f = count(k, r->pci, 0); if (f) *f = *r; }
            return;
        }
    }
    /* a line that names no card belongs to the card of the event just before it ONLY when it is a follow-up line of that
       event: a program's lost context after a reset, or the reset's "succeeded". 3.0 Codex review run 3 F9: a ring timeout,
       a reset, an Xid, a hang or a lost device with no address (older kernels print some of them so) is of no known card:
       it counts for every card - it was taken for the card of the line before it, and another card's search passed */
    if (!pci[0] && last && last->pci[0] && kw_now() - k->t0 - last->t_s <= 10 && (!strcmp(kind, "parser-error") || !strcmp(kind, "gpu-reset-done")))
        snprintf(pci, sizeof pci, "%s", last->pci);
    if (k->nev >= KW_MAXEV) { memmove(k->ev, k->ev + 1, sizeof k->ev[0] * (KW_MAXEV - 1)); k->nev--; }   /* keep the newest */
    first = count(k, pci, !strcmp(kind, "parser-error"));
    e = &k->ev[k->nev++];
    memset(e, 0, sizeof *e);
    e->t_s = kw_now() - k->t0;
    e->kind = kind;
    snprintf(e->pci, sizeof e->pci, "%s", pci);
    snprintf(e->detail, sizeof e->detail, "%s", detail);
    snprintf(e->text, sizeof e->text, "%.199s", m);
    kw_scrub(k, e->text);
    e->vram_lost = has(m, "VRAM is lost") != NULL;
    if (!strcmp(kind, "nvidia-xid") && (p = has(m, "name="))) {   /* NVIDIA names the program in the Xid line itself */
        size_t n = 0;
        p += 5;
        while (*p && *p != ',' && *p != ' ' && n + 1 < sizeof e->process) e->process[n++] = *p++;
        e->process[n] = 0;
        if (!strcmp(e->process, "<unknown>")) e->process[0] = 0;
        kw_scrub(k, e->process);
    }
    if (first) *first = *e;   /* this card's first event, kept apart from the newest ones */
}

kw *kw_open(char *why, size_t wn)
{
    const char *t = getenv("SRS_TEST_KMSG");
    kw *k = calloc(1, sizeof *k);
    if (why && wn) why[0] = 0;
    if (!k) { if (why) snprintf(why, wn, "out of memory"); return NULL; }
    {   /* 3.0 triple check: the made-up kernel log only in a test (SRS_TESTING=1), as every other seam */
        const char *ts = getenv("SRS_TESTING");
        if (!ts || strcmp(ts, "1")) t = NULL;
    }
    if (t && *t) {   /* tests: a text file, read from its start (seeking to the end would see nothing) and followed */
        k->fd = open(t, O_RDONLY | O_CLOEXEC);
    } else {
        k->fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        k->records = 1;
        /* only what the kernel writes from now on (F8: checked - from the start of the log, every old reset would count) */
        if (k->fd >= 0 && lseek(k->fd, 0, SEEK_END) < 0) {
            int e = errno;
            if (why) snprintf(why, wn, "Kernel log not readable (/dev/kmsg: cannot go to its end: %s): only the test's own result is checked.", strerror(e));
            close(k->fd);
            free(k);
            return NULL;
        }
    }
    if (k->fd < 0) {
        if (why) snprintf(why, wn, "Kernel log not readable (%s: %s): only the test's own result is checked.", t && *t ? t : "/dev/kmsg", strerror(errno));
        free(k);
        return NULL;
    }
    k->t0 = kw_now();
    if (gethostname(k->host, sizeof k->host)) k->host[0] = 0;
    k->host[sizeof k->host - 1] = 0;
    if (strlen(k->host) < 2 || !strcasecmp(k->host, "localhost")) k->host[0] = 0;   /* (as the reports' masking: never a short or a generic name) */
    return k;
}

int kw_poll(kw *k)
{
    char rec[8192 + 1];   /* (the kernel's longest record is 8 KiB; a smaller buffer gets EINVAL and loses the record) */
    ssize_t r;
    int guard = 4096;   /* a flood of kernel lines must not keep the caller here */
    if (!k) return 0;
    if (k->records) {
        while (guard-- > 0) {
            r = read(k->fd, rec, sizeof rec - 1);
            /* the log overran us: the next read gives the oldest line still there - the lines in between are lost (F8:
               counted, so a step with lost lines cannot pass) */
            if (r < 0 && errno == EPIPE) { k->lost++; continue; }
            if (r < 0 && errno == EINTR) continue;
            if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK) { k->lost++; break; }   /* a read error: what it hid is lost */
            if (r <= 0) break;                       /* EAGAIN: nothing new */
            rec[r] = 0;
            rec[strcspn(rec, "\n")] = 0;             /* the lines after the first are the record's KEY=value pairs */
            take_line(k, rec);
        }
        return k->nev;
    }
    while (guard-- > 0 && ((r = read(k->fd, k->buf + k->len, sizeof k->buf - 1 - k->len)) > 0 || (r < 0 && errno == EINTR))) {
        if (r < 0) continue;
        char *nl, *s = k->buf;
        k->len += (size_t)r;
        k->buf[k->len] = 0;
        while ((nl = strchr(s, '\n'))) { *nl = 0; take_line(k, s); s = nl + 1; }
        k->len = strlen(s);
        memmove(k->buf, s, k->len + 1);
        if (k->len >= sizeof k->buf - 1) { k->len = 0; k->lost++; }   /* one line longer than the buffer: dropped (lost, F8) */
    }
    if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK) k->lost++;
    return k->nev;
}

long kw_lost(const kw *k) { return k ? k->lost : 0; }

int kw_events(const kw *k, const kw_event **ev) { if (ev) *ev = k ? k->ev : NULL; return k ? k->nev : 0; }
int kw_others(const kw *k, const char *const **lines) { if (lines) *lines = k ? k->otherp : NULL; return k ? k->nother : 0; }

/* an address against pci: one card, or several separated by commas (3.0 Codex review run 3 F16: All GPUs - every
   card of the run counts, a line with no address once). NVIDIA's address has no function number: compare what both give */
static int pci_match(const char *have, const char *pci)
{
    size_t n = strlen(have);
    while (pci && *pci) {
        size_t m = strcspn(pci, ",");
        if (m && !strncasecmp(have, pci, n < m ? n : m)) return 1;
        pci += m;
        if (*pci == ',') pci++;
    }
    return 0;
}

int kw_event_for(const kw_event *e, const char *pci)
{
    if (!pci || !pci[0] || !e->pci[0]) return 1;
    return pci_match(e->pci, pci);
}

long kw_count_card(const kw *k, const char *pci)
{
    long c;
    int i;
    if (!k) return 0;
    if (!pci || !pci[0]) return k->total;
    c = k->noaddr;
    for (i = 0; i < k->ncard; i++) if (pci_match(k->card[i].pci, pci)) c += k->card[i].n;
    return c;
}

long kw_count_all(const kw *k) { return k ? k->total : 0; }

long kw_count_card_resets(const kw *k, const char *pci)
{
    long c;
    int i;
    if (!k) return 0;
    if (!pci || !pci[0]) return k->total - k->soft_total;
    c = k->noaddr - k->soft_noaddr;
    for (i = 0; i < k->ncard; i++) if (pci_match(k->card[i].pci, pci)) c += k->card[i].n - k->card[i].soft;
    return c;
}

double kw_tail_s(void)
{
    const char *ts = getenv("SRS_TESTING"), *t = getenv("SRS_TEST_KWATCH_TAIL_S");
    double v;
    char *e;
    if (!ts || strcmp(ts, "1") || !t || !*t) return 5.0;   /* the seam only in a test (SRS_TESTING=1), as every other one */
    v = strtod(t, &e);
    return e != t && v >= 0 && v <= 600 ? v : 5.0;
}

const kw_event *kw_first_card(const kw *k, const char *pci)
{
    int i;
    const kw_event *f = NULL;
    if (!k) return NULL;
    for (i = 0; pci && pci[0] && i < k->ncard; i++) if (pci_match(k->card[i].pci, pci)) { f = &k->card[i].first; break; }
    if (!f && k->noaddr) f = &k->first_noaddr;   /* (one that named no card counts for every card) */
    if (!f && (!pci || !pci[0]) && k->ncard) f = &k->card[0].first;
    return f;
}

int kw_kept_card(const kw *k, const char *pci)
{
    int j, n = 0;
    for (j = 0; k && j < k->nev; j++) if (kw_event_for(&k->ev[j], pci)) n++;
    return n;
}

void kw_summary(const kw *k, const char *pci, char *out, size_t n)
{
    static const struct { const char *kind, *words; } w[] = {
        { "ring-timeout", "the GPU stopped answering, ring timeout" }, { "gpu-reset", "GPU reset" }, { "gpu-reset-done", "GPU reset finished" },
        { "device-lost", "the GPU was lost from the bus" }, { "parser-error", "a program's GPU context was lost" },
        { "nvidia-xid", "NVIDIA driver error" }, { "gpu-hang", "GPU hang" } };
    size_t i, o = 0;
    int j, first = 1, reset = 0;
    out[0] = 0;
    if (!k) return;
    for (i = 0; i < sizeof w / sizeof w[0]; i++) {
        const kw_event *hit = NULL;
        int vram = 0;
        for (j = 0; j < k->nev; j++)
            if (!strcmp(k->ev[j].kind, w[i].kind) && kw_event_for(&k->ev[j], pci)) { if (!hit) hit = &k->ev[j]; vram |= k->ev[j].vram_lost; }
            /* "VRAM is lost" that came after "reset succeeded" was marked on the reset-done event: it belongs to the reset */
            else if (!strcmp(w[i].kind, "gpu-reset") && !strcmp(k->ev[j].kind, "gpu-reset-done") && kw_event_for(&k->ev[j], pci)) vram |= k->ev[j].vram_lost;
        if (!hit) continue;
        if (!strcmp(w[i].kind, "gpu-reset")) reset = 1;
        if (!strcmp(w[i].kind, "gpu-reset-done") && reset) continue;   /* said already */
        {
            char in[160] = "";
            size_t l = 0;
            if (hit->detail[0]) l += (size_t)snprintf(in + l, sizeof in - l, "%s", hit->detail);
            if (hit->process[0]) l += (size_t)snprintf(in + l, sizeof in - l, "%sin %s", l ? ", " : "", hit->process);
            if (vram) l += (size_t)snprintf(in + l, sizeof in - l, "%svideo memory wiped", l ? ", " : "");
            o += (size_t)snprintf(out + o, o < n ? n - o : 0, "%s%s%s%s%s", first ? "kernel log: " : ", then ", w[i].words, l ? " (" : "", in, l ? ")" : "");
        }
        first = 0;
        if (o >= n) break;
    }
    /* this card's events were all pushed out by newer lines (another card's flood): never a blank reason (3.0 phase 6
       review 3) - its first event, kept apart, and how many there were */
    if (!out[0] && kw_count_card(k, pci) > 0) {
        const kw_event *f = kw_first_card(k, pci);
        long c = kw_count_card(k, pci);
        const char *fw = NULL;
        for (i = 0; f && i < sizeof w / sizeof w[0]; i++) if (!strcmp(f->kind, w[i].kind)) fw = w[i].words;
        if (fw) {
            char in[160] = "";
            size_t l = 0;
            if (f->detail[0]) l += (size_t)snprintf(in + l, sizeof in - l, "%s", f->detail);
            if (f->process[0]) l += (size_t)snprintf(in + l, sizeof in - l, "%sin %s", l ? ", " : "", f->process);
            if (f->vram_lost) l += (size_t)snprintf(in + l, sizeof in - l, "%svideo memory wiped", l ? ", " : "");
            snprintf(out, n, "kernel log: %s%s%s%s - %ld kernel-log line%s for this card (older lines no longer kept)", fw, l ? " (" : "", in,
                     l ? ")" : "", c, c == 1 ? "" : "s");
        } else snprintf(out, n, "%ld kernel-log line%s for this card (older lines no longer kept)", c, c == 1 ? "" : "s");
    }
}

int kw_print_card(FILE *f, const kw *k, const char *pci)
{
    const kw_event *ev, *fe;
    int i, ne = kw_events(k, &ev), n = 0;
    long c = kw_count_card(k, pci);
    if (!k || c <= 0) return 0;
    for (i = 0; i < ne; i++) if (kw_event_for(&ev[i], pci)) { fprintf(f, "  %5.1f s  %s\n", ev[i].t_s, ev[i].text); n++; }
    if (!kw_kept_card(k, pci) && (fe = kw_first_card(k, pci))) {   /* all pushed out by newer lines: its first one (review 3) */
        fprintf(f, "  %5.1f s  %s\n  (%ld kernel-log line%s for this card in all; older lines no longer kept)\n", fe->t_s, fe->text, c, c == 1 ? "" : "s");
        n++;
    }
    return n;
}

void kw_close(kw *k)
{
    if (!k) return;
    close(k->fd);
    free(k);
}
