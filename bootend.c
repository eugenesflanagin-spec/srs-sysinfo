/* bootend.c - how the last start-up ended (SRS 4.3, Boot Check). See bootend.h.
 *
 * Task 1 (the shared scaffold): be_class_key and be_class_of_key. Task 12: be_classify (pure: it reads only the texts it is
 * given) and be_notifies. be_from_root, be_from_live and be_sentence are still stubs that say "not known (not built yet)"
 * (Task 13).
 *
 * be_classify builds the previous start-up the way Reset history does (reset_hist.h): its boot list, its shutdown,
 * completion and stop-job timeout lines (rh_marker), its kernel lines (rh_kernel_text), the pstore records, then
 * rh_classify once (it turns the list newest first and keeps only the completion and timeout lines at or after the shutdown
 * line). Then the plan's list, first match wins: not known; a finished shutdown (clean, certain); a kernel panic; a
 * hardware error; a shutdown that hung on a stop job (on a PC whose shutdowns normally log completion lines); a GPU reset at
 * the end; a watchdog; a shutdown that went silent (same PC habit); a shutdown with no completion line (clean, less
 * certain); no shutdown at all. "At the end" = within BE_NEAR_END_S of the start-up's last journal line (wall clock).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "bootend.h"

#include "explain.h"
#include "mce_monitor.h"
#include "tjson.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const be_keys[BE_N] = {
    "not-known", "clean", "unfinished", "panic", "hardware-error", "gpu-reset", "watchdog", "no-shutdown",
};

const char *be_class_key(int cls)
{
    return cls >= 0 && cls < BE_N ? be_keys[cls] : be_keys[BE_NOT_KNOWN];
}

int be_class_of_key(const char *key)
{
    if (!key) return -1;
    for (int i = 0; i < BE_N; i++)
        if (!strcmp(key, be_keys[i])) return i;
    return -1;
}

/* the stubs' one answer: not known, and why */
static void be_not_built(be_result *r)
{
    if (!r) return;
    memset(r, 0, sizeof *r);
    r->cls = BE_NOT_KNOWN;
    snprintf(r->why, sizeof r->why, "not built yet");
}

int be_from_root(const char *root_cache, be_result *r)
{
    (void)root_cache;
    be_not_built(r);
    return -1;
}

int be_from_live(be_result *r)
{
    be_not_built(r);
    return -1;
}

void be_sentence(const be_result *r, char *out, size_t n)
{
    (void)r;
    if (out && n) out[0] = 0;
}

/* ---- Task 12: the classifier ---- */

#define US 1000000LL
#define GPU_GAP_US (60 * US)   /* GPU reset lines closer together than this are one reset (ring timeout, reset begin, MODE1) */
/* the AMD reset reason's bits (the kernel's table, arch/x86/kernel/cpu/amd.c): a hardware error = thermal trip (0), CPU
   thermal limit (9), CPU shutdown event (23), data fabric sync flood (27), parity error (30), software sync flood (31); the
   hardware watchdog (25) is the watchdog row. 29 (FCH and MP1 warm reset handshake) is a fault for rh_fch_fault but not in
   the plan's list: shown as logged, never the reason on its own */
#define FCH_HWERR ((1u << 0) | (1u << 9) | (1u << 23) | (1u << 27) | (1u << 30) | (1u << 31))
#define FCH_WATCHDOG (1u << 25)

/* each line of text (no line end), empty lines left out */
typedef void (*be_line_fn)(void *ctx, const char *line);
static void each_line(const char *text, be_line_fn fn, void *ctx)
{
    const char *p = text;
    char *line;
    if (!p || !*p || !(line = malloc(strlen(p) + 1))) return;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p), used = len;   /* (moves on by the line as read, before its '\r' is cut) */
        memcpy(line, p, len); line[len] = 0;
        if (len && line[len - 1] == '\r') line[--len] = 0;
        if (len) fn(ctx, line);
        p = nl ? nl + 1 : p + used;
    }
    free(line);
}

/* a JSON line's __REALTIME_TIMESTAMP (wall-clock microseconds), 0 = none or not a JSON object */
static long long j_time(const char *json)
{
    const char *v;
    char b[32];
    long long t;
    if (*tj_ws(json) != '{' || !(v = tj_key(json, "__REALTIME_TIMESTAMP")) || !tj_text(v, b, sizeof b)) return 0;
    t = strtoll(b, NULL, 10);
    return t > 0 ? t : 0;
}

/* a JSON line's MESSAGE (explain's reader: a byte-array MESSAGE too), its time, level and program; 0 = no message */
static int j_line(const char *json, char *msg, size_t mn, long long *t, int *prio, char *unit, size_t un)
{
    int origin;
    long long s;
    if (!ex_journal_line(json, msg, mn, &origin, prio, &s, unit, un)) return 0;
    *t = j_time(json);
    return 1;
}

/* status.txt's word for a file: 1 ok, -1 failed, -2 skipped, 0 not listed (the last mention counts) */
typedef struct { const char *file; int st; } st_ctx;
static void st_line(void *ctx, const char *line)
{
    st_ctx *c = ctx;
    char name[128], word[16];
    if (sscanf(line, "%127s %15s", name, word) != 2 || strcmp(name, c->file)) return;
    c->st = !strcmp(word, "ok") ? 1 : !strcmp(word, "failed") ? -1 : !strcmp(word, "skipped") ? -2 : 0;
}
static int status_of(const char *status, const char *file)
{
    st_ctx c = { file, 0 };
    each_line(status, st_line, &c);
    return c.st;
}

/* habit.txt: "boot <index> completion <0|1> request <0|1>"; 1 = an earlier shutdown logged a completion line */
static void habit_line(void *ctx, const char *line)
{
    int idx, comp, req;
    if (sscanf(line, "boot %d completion %d request %d", &idx, &comp, &req) == 3 && comp == 1 && req == 1) *(int *)ctx = 1;
}

/* the previous start-up being read: its report, the newest time seen in its files, its kernel messages */
typedef struct {
    rh_report *rep;
    long long seen;
    char *k; size_t kused, kcap;
} prev_ctx;

static void seen_line(void *ctx, const char *line)
{
    prev_ctx *c = ctx;
    long long t = j_time(line);
    if (t > c->seen) c->seen = t;
}

static void marker_line(void *ctx, const char *line)
{
    prev_ctx *c = ctx;
    seen_line(ctx, line);
    rh_marker(c->rep, line);
}

/* prev-kernel.json is JSON; rh_kernel_text reads -o cat text: the messages, one per line */
static void kjoin_line(void *ctx, const char *line)
{
    prev_ctx *c = ctx;
    char msg[EX_MAXLINE + 1], unit[64];
    long long t;
    int prio;
    size_t l;
    seen_line(ctx, line);
    if (!j_line(line, msg, sizeof msg, &t, &prio, unit, sizeof unit)) return;
    l = strlen(msg);
    if (c->kused + l + 2 > c->kcap) {
        size_t nc = c->kcap ? c->kcap * 2 : 1 << 16;
        char *x;
        while (nc < c->kused + l + 2) nc *= 2;
        if (!(x = realloc(c->k, nc))) return;
        c->k = x; c->kcap = nc;
    }
    memcpy(c->k + c->kused, msg, l);
    c->kused += l;
    c->k[c->kused++] = '\n';
    c->k[c->kused] = 0;
}

/* pstore.txt: "name size mtime" per file in /sys/fs/pstore (the firmware's own store: dated when it was written) */
static void pstore_line(void *ctx, const char *line)
{
    prev_ctx *c = ctx;
    char name[160];
    long long size, t;
    if (sscanf(line, "%159s %lld %lld", name, &size, &t) == 3 && t > 0) rh_pstore_add(c->rep, name, t, size, 0);
}

/* ---- the kernel lines near the end ---- */

static int gpu_line(const char *m)
{
    const char *p;
    if (!strstr(m, "amdgpu")) return 0;
    if ((p = strstr(m, "ring ")) && strstr(p, "timeout") && !strstr(p, "soft recovered")) return 1;
    return strstr(m, "GPU reset begin") || strstr(m, "MODE1 reset");
}

static int panic_line(const char *m)
{
    if (strstr(m, "Kernel panic")) return 1;
    if (strstr(m, "BUG:")) return 1;   /* (the plan's list: "watchdog: BUG: soft lockup" too) */
    return !strncmp(m, "Oops", 4) || strstr(m, "Oops:") != NULL;
}

/* the kernel's hard-lockup watchdog firing (not "watchdog did not stop!" at a shutdown, not "NMI watchdog: Enabled"; a soft
   lockup's line says "BUG:", a panic line in the plan's list, which comes first) */
static const char *watchdog_line(const char *m)
{
    return strstr(m, "hard LOCKUP") ? "the kernel's hard-lockup watchdog" : NULL;
}

static int mce_line(const char *m)
{
    return strstr(m, "[Hardware Error]") || strstr(m, "mce:") || strstr(m, "Machine check");
}

/* the first PCI address ("0000:03:00.0") in m */
static void pci_of(const char *m, char *out, size_t n)
{
    static const char shape[] = "xxxx:xx:xx.d";
    for (; *m; m++) {
        size_t i;
        for (i = 0; shape[i]; i++) {
            unsigned char ch = (unsigned char)m[i];
            if (shape[i] == 'x' ? !isxdigit(ch) : shape[i] == 'd' ? !isdigit(ch) : ch != (unsigned char)shape[i]) break;
        }
        if (!shape[i]) { snprintf(out, n, "%.12s", m); return; }
    }
    snprintf(out, n, "amdgpu");
}

typedef struct {
    long long near, last_gpu;
    int gpu_resets;
    int gpu_near; long long gpu_t; char card[32];
    int panic_near; long long panic_t; char panic_msg[200];
    const char *wd; long long wd_t;
    char *mce; size_t mused, mcap; long long mce_t;
} kscan;

static void kscan_line(void *ctx, const char *line)
{
    kscan *s = ctx;
    char msg[EX_MAXLINE + 1], unit[64];
    long long t;
    int prio, near;
    const char *w;
    if (!j_line(line, msg, sizeof msg, &t, &prio, unit, sizeof unit)) return;
    near = s->near > 0 && t >= s->near;
    if (gpu_line(msg)) {
        /* one reset per incident: a line within GPU_GAP_US of the last one is the same reset */
        if (!s->gpu_resets || !t || !s->last_gpu || t - s->last_gpu > GPU_GAP_US) s->gpu_resets++;
        if (t) s->last_gpu = t;
        if (near) { s->gpu_near = 1; s->gpu_t = t; pci_of(msg, s->card, sizeof s->card); }
    }
    if (!near) return;
    if (!s->panic_near && panic_line(msg)) { s->panic_near = 1; s->panic_t = t; snprintf(s->panic_msg, sizeof s->panic_msg, "%s", msg); }
    if (!s->wd && (w = watchdog_line(msg))) { s->wd = w; s->wd_t = t; }
    if (mce_line(msg)) {
        size_t l = strlen(msg);
        if (s->mused + l + 2 > s->mcap) {
            size_t nc = s->mcap ? s->mcap * 2 : 1 << 14;
            char *x;
            while (nc < s->mused + l + 2) nc *= 2;
            if (nc > (8u << 20) || !(x = realloc(s->mce, nc))) return;
            s->mce = x; s->mcap = nc;
        }
        memcpy(s->mce + s->mused, msg, l);
        s->mused += l;
        s->mce[s->mused++] = '\n';
        s->mce[s->mused] = 0;
        s->mce_t = t;
    }
}

/* rasdaemon's records near the end: a machine check, memory or PCIe error record that says it was uncorrected or fatal (a
   record that says neither - and rasdaemon's own "... event enabled" lines at its start - never counts) */
typedef struct { long long near; int hit; long long t; char msg[200]; } rscan;
static void ras_line(void *ctx, const char *line)
{
    rscan *s = ctx;
    char msg[EX_MAXLINE + 1], unit[64];
    long long t;
    int prio;
    if (s->hit || !j_line(line, msg, sizeof msg, &t, &prio, unit, sizeof unit) || s->near <= 0 || t < s->near) return;
    if (!strstr(msg, "mce_record") && !strstr(msg, "mc_event") && !strstr(msg, "aer_event") && !strcasestr(msg, "machine check")
        && !strstr(msg, "Hardware Error")) return;
    if (!strcasestr(msg, "uncorrected") && !strcasestr(msg, "fatal")) return;
    s->hit = 1; s->t = t;
    snprintf(s->msg, sizeof s->msg, "%s", msg);
}

/* logind's "<what> requested from client PID N ('comm') ...": comm, 1-15 printable ASCII characters, else "" */
static void client_line(void *ctx, const char *line)
{
    char *out = ctx, msg[EX_MAXLINE + 1], unit[64];
    const char *p, *q;
    long long t;
    int prio;
    size_t n, i;
    if (!j_line(line, msg, sizeof msg, &t, &prio, unit, sizeof unit) || !(p = strstr(msg, "requested from client PID "))) return;
    out[0] = 0;   /* the newest such line decides, named or not */
    p += strlen("requested from client PID ");
    if (!isdigit((unsigned char)*p)) return;
    while (isdigit((unsigned char)*p)) p++;
    if (strncmp(p, " ('", 3)) return;
    p += 3;
    if (!(q = strstr(p, "')"))) return;
    n = (size_t)(q - p);
    if (n < 1 || n > 15) return;
    for (i = 0; i < n; i++) if ((unsigned char)p[i] < 0x20 || (unsigned char)p[i] > 0x7e) return;
    memcpy(out, p, n);
    out[n] = 0;
}

/* ---- the tail: warnings and worse, as the explain feature shows them ---- */

static int srs_own(const char *unit)
{
    return !strncmp(unit, "srs-", 4) || !strncmp(unit, "srs_", 4) || !strcmp(unit, "srs") || !strncmp(unit, "sysreport", 9);
}

typedef struct { const ex_set *set; char **line; int n, cap; } tscan;
static void tail_line(void *ctx, const char *json)
{
    tscan *s = ctx;
    char raw[EX_MAXLINE + 1], msg[EX_MAXLINE], unit[64], out[sizeof ((be_result *)0)->tail[0]];
    long long t;
    int prio, ent;
    if (!j_line(json, raw, sizeof raw, &t, &prio, unit, sizeof unit) || srs_own(unit)) return;
    ex_clean(raw, msg, sizeof msg, NULL);
    if (!msg[0]) return;
    if (s->set) {   /* explain's filter: warnings and worse, or a line its list knows; never one it calls harmless */
        ent = ex_match(s->set, msg, EX_FROM_ANY, NULL);
        if (ent >= 0 && s->set->e[ent].level == EX_HARMLESS) return;
        if (prio > 4 && ent < 0) return;
    } else if (prio > 4) return;
    snprintf(out, sizeof out, "%s: %s", unit[0] ? unit : "?", msg);
    if (s->n == s->cap) {
        int nc = s->cap ? s->cap * 2 : 64;
        char **x = realloc(s->line, sizeof *x * (size_t)nc);
        if (!x) return;
        s->line = x; s->cap = nc;
    }
    if ((s->line[s->n] = strdup(out))) s->n++;
}

static void fill_tail(be_result *r, const char *text)
{
    tscan s = { ex_builtin(NULL, 0), NULL, 0, 0 };
    int pick[BE_TAIL], np = 0, i, j;
    each_line(text, tail_line, &s);
    /* newest first, a repeat kept only at its newest place; then oldest first */
    for (i = s.n - 1; i >= 0 && np < BE_TAIL; i--) {
        for (j = 0; j < np; j++) if (!strcmp(s.line[pick[j]], s.line[i])) break;
        if (j == np) pick[np++] = i;
    }
    for (j = 0; j < np; j++) snprintf(r->tail[j], sizeof r->tail[j], "%s", s.line[pick[np - 1 - j]]);
    r->ntail = np;
    for (i = 0; i < s.n; i++) free(s.line[i]);
    free(s.line);
}

/* ---- be_classify ---- */

static int not_known(be_result *r, const char *why)
{
    r->cls = BE_NOT_KNOWN;
    snprintf(r->why, sizeof r->why, "%s", why);
    return 0;
}

static rh_boot *boot_at(rh_report *rep, int index)
{
    for (int i = 0; i < rep->nboot; i++) if (rep->boot[i].index == index) return &rep->boot[i];
    return NULL;
}

static int clean_kind(int end) { return end == RH_RESTART || end == RH_POWEROFF || end == RH_HALT || end == RH_KEXEC || end == RH_CLEAN; }

enum { REQ_NONE, REQ_DONE, REQ_UNFINISHED, REQ_LESS };

int be_classify(const be_input *in, be_result *r)
{
    rh_report *rep = NULL;
    rh_boot *b, *cur = NULL;
    prev_ctx pc;
    kscan ks;
    rscan rs;
    long long b_first = 0, next_first = 0;
    int st, req, hw_mce = 0;
    char mce_detail[sizeof r->detail] = "";
    unsigned fch;
    if (!r) return -1;
    memset(r, 0, sizeof *r);
    r->cls = BE_NOT_KNOWN;
    if (!in || !in->status) return not_known(r, "boot data not collected");
    /* not known: srs-root did not save it, or the journal could not be read, or it keeps no start-up before this one */
    if ((st = status_of(in->status, "list.txt")) == -1) return not_known(r, "journal not readable");
    if (st == -2 || !in->list) return not_known(r, "boot data not collected");
    if (!(rep = calloc(1, sizeof *rep))) return not_known(r, "boot data not collected");
    if (rh_parse_boots(rep, in->list, RH_MAX_BOOTS) < 0) { free(rep); return not_known(r, "journal not readable"); }
    if (!boot_at(rep, -1)) { free(rep); return not_known(r, "the journal keeps only this start-up"); }
    if ((st = status_of(in->status, "prev-markers.json")) == -1) { free(rep); return not_known(r, "journal not readable"); }
    if (st == -2 || !in->markers) { free(rep); return not_known(r, "boot data not collected"); }

    /* the previous start-up as Reset history reads it: rh_classify once, after every line is in */
    rep->ok = 1; rep->wanted = rep->nboot; rep->markers_read = 1;
    each_line(in->habit, habit_line, &rep->habit_completion);
    memset(&pc, 0, sizeof pc);
    pc.rep = rep;
    each_line(in->markers, marker_line, &pc);
    each_line(in->kernel, kjoin_line, &pc);
    each_line(in->tail, seen_line, &pc);
    each_line(in->logind, seen_line, &pc);
    each_line(in->ras, seen_line, &pc);
    each_line(in->pstore, pstore_line, &pc);
    b = boot_at(rep, -1);
    if (pc.seen > b->last_us) b->last_us = pc.seen;   /* the newest line in its files, when the list's own is older */
    if (in->kernel) rh_kernel_text(b, pc.k ? pc.k : "");
    free(pc.k);
    rh_classify(rep);
    b = boot_at(rep, -1);
    {   /* the pstore record's time: the window rh_classify used (this start-up's first line to the next one's) */
        rh_boot *nx = boot_at(rep, 0);
        b_first = b->first_us;
        next_first = nx ? nx->first_us : 0;
    }
    r->last_us = b->last_us;
    r->mce_corr = b->mce_corr;
    r->mce_other = b->mce_other;
    r->pstore = b->pstore;

    /* this start-up's kernel: the chipset's reset reason about the previous start-up */
    if (in->cur_kernel && (cur = calloc(1, sizeof *cur))) {
        rh_kernel_text(cur, in->cur_kernel);
        r->fch_have = cur->fch_have;
        r->fch = cur->fch;
        snprintf(r->fch_text, sizeof r->fch_text, "%s", cur->fch_text);
        free(cur);
    }
    fch = r->fch_have ? r->fch : 0;

    /* the kernel and rasdaemon lines near the end, the GPU resets of the whole start-up */
    memset(&ks, 0, sizeof ks);
    ks.near = r->last_us > 0 ? r->last_us - (long long)BE_NEAR_END_S * US : 0;
    each_line(in->kernel, kscan_line, &ks);
    r->gpu_resets = ks.gpu_resets;
    memset(&rs, 0, sizeof rs);
    rs.near = ks.near;
    each_line(in->ras, ras_line, &rs);
    if (ks.mce) {
        mcm_event *ev = calloc(RH_MCE_MAX, sizeof *ev);
        int n = ev ? mcm_events(ks.mce, ev, RH_MCE_MAX) : 0;
        for (int i = 0; i < n && !hw_mce; i++)
            if (ev[i].kind != MCM_CORRECTED && ev[i].kind != MCM_UNDECODED) { hw_mce = 1; mcm_line(&ev[i], mce_detail, sizeof mce_detail); }
        free(ev);
        free(ks.mce);
    }
    each_line(in->logind, client_line, r->client);
    fill_tail(r, in->tail);

    /* the shutdown as rh_classify judged it (a log that ran on after its shutdown line, RH_BEGAN, by the same rules). A
       "Journal stopped" with no shutdown line counts as an end only when the data has "Journal started" lines too: srs-root's
       markers query (Task 3) does not ask for them, and without them the initrd's stop, a few seconds into a start-up that
       crashed within RH_BEGAN_SECS, looks like the last one */
    if (clean_kind(b->end) && !b->shut_kind && b->jstart_us <= 0) req = REQ_NONE;
    else if (clean_kind(b->end)) req = b->certain ? REQ_DONE : REQ_LESS;
    else if (b->end == RH_UNFINISHED) req = REQ_UNFINISHED;
    else if (b->end == RH_BEGAN)
        req = b->done_us > 0 && b->done_us >= b->hang_us ? REQ_DONE : rep->habit_completion ? REQ_UNFINISHED : REQ_LESS;
    else req = REQ_NONE;

    if (req == REQ_DONE) {
        r->cls = BE_CLEAN; r->certain = 1;
        r->kind = b->shut_kind ? b->shut_kind : RH_CLEAN;
        r->event_us = b->done_us;
    } else if (b->pstore > 0 || ks.panic_near) {
        r->cls = BE_PANIC;
        if (ks.panic_near) { r->event_us = ks.panic_t; snprintf(r->detail, sizeof r->detail, "%s", ks.panic_msg); }
        else
            for (int i = 0; i < rep->npstore; i++) {   /* the newest record of that start-up */
                long long t = rep->ps[i].t * US;
                if (!rep->ps[i].var && rep->ps[i].t && t >= b_first && (!next_first || t < next_first) && t > r->event_us) r->event_us = t;
            }
    } else if (hw_mce || rs.hit || (fch & FCH_HWERR)) {
        r->cls = BE_HWERR;
        if (hw_mce) { r->event_us = ks.mce_t; snprintf(r->detail, sizeof r->detail, "%s", mce_detail); }
        else if (rs.hit) { r->event_us = rs.t; snprintf(r->detail, sizeof r->detail, "%s", rs.msg); }
        else snprintf(r->detail, sizeof r->detail, "%s", r->fch_text);
    } else if (req == REQ_UNFINISHED && b->hang_unit[0]) {
        r->cls = BE_UNFINISHED;
        r->kind = b->shut_kind;
        snprintf(r->waiting, sizeof r->waiting, "%s", b->hang_unit);
        r->event_us = b->hang_us;
    } else if (ks.gpu_near) {
        r->cls = BE_GPU_RESET;
        snprintf(r->detail, sizeof r->detail, "%s", ks.card);
        r->event_us = ks.gpu_t;
    } else if (ks.wd || (fch & FCH_WATCHDOG)) {
        r->cls = BE_WATCHDOG;
        snprintf(r->detail, sizeof r->detail, "%s", ks.wd ? ks.wd : "the chipset's hardware watchdog timer");
        r->event_us = ks.wd ? ks.wd_t : 0;
    } else if (req == REQ_UNFINISHED) {
        r->cls = BE_UNFINISHED;
        r->kind = b->shut_kind;
        r->event_us = b->shut_us;
    } else if (req == REQ_LESS) {
        /* asked for, no completion line, on a PC whose shutdowns never logged one: clean, less certain. A stop-job timeout
           there (ruling T12-a) is kept in detail, not in waiting (only an unfinished shutdown waits on a unit) */
        r->cls = BE_CLEAN; r->certain = 0;
        r->kind = b->shut_kind;
        snprintf(r->detail, sizeof r->detail, "%s", b->hang_unit);
        r->event_us = b->shut_us;
    } else r->cls = BE_NO_SHUTDOWN;
    free(rep);
    return 0;
}

int be_notifies(const be_result *r, int notify_clean)
{
    if (!r) return 0;
    if (r->cls >= BE_UNFINISHED && r->cls <= BE_NO_SHUTDOWN) return 1;
    return r->cls == BE_CLEAN ? notify_clean != 0 : 0;
}
