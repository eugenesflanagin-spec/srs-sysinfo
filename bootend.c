/* bootend.c - how the last start-up ended (SRS 4.3, Boot Check). See bootend.h.
 *
 * Task 1 (the shared scaffold): be_class_key and be_class_of_key. Task 12: be_classify (pure: it reads only the texts it is
 * given) and be_notifies. Task 13: where the texts come from and the one sentence:
 *   be_from_root  srs-root's files (<root cache>/boot-check/ and <root cache>/dmesg.txt, Task 3's contract), used only when
 *                 boot.txt's boot_id is this start-up's (an older folder is about an earlier start-up: -1). The files are
 *                 written by root but read as untrusted text: regular files only, each up to its own size limit (the end of
 *                 a file is kept: the end of the start-up is what decides; dmesg.txt keeps its start: the reset reason);
 *   be_from_live  the same queries through rh_journal_lines as the user (a fixed argument list, a small fixed environment, a
 *                 time limit per run), each bounded with -n so the newest lines are the ones read (this start-up's kernel
 *                 lines: no -n, the first that fit, where the reset reason is), this PC's habit from its start-ups -2 .. -6 by Reset
 *                 history's own rule (rh_marker + rh_habit_proof: a line at or after the shutdown line that proves a good
 *                 shutdown is logged here), and the two pstore folders listed (names and dates; the firmware's own usually
 *                 only root may list);
 *   be_sentence   one plain sentence in local time ("08:37" today, "Sat 08:37" another day; the weekday always in English).
 * Thread use: be_from_root / be_from_live may run in a worker thread. The one shared state they touch is explain's built-in
 * list (ex_builtin, a lazy unlocked load): bootend loads it once through pthread_once, so two bootend callers never race;
 * a first use from explain's own page at the same moment is not covered here (see ex_builtin).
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
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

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

/* habit.txt: "boot <index> completion <0|1> request <0|1>"; completion = an earlier shutdown logged a line that proves this PC
   logs a good shutdown; listed / requested = how many start-ups it has, and how many of them have a shutdown line (B14) */
typedef struct { int completion, listed, requested; } habit_ctx;
static void habit_line(void *ctx, const char *line)
{
    habit_ctx *h = ctx;
    int idx, comp, req;
    if (sscanf(line, "boot %d completion %d request %d", &idx, &comp, &req) != 3) return;
    h->listed++;
    if (req == 1) h->requested++;
    if (comp == 1 && req == 1) h->completion = 1;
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

/* pstore.txt: "name size mtime" per file in /sys/fs/pstore (the firmware's own store: dated when it was written), and
   "name size mtime var" per file under /var/lib/systemd/pstore (4.3 final review, B3: where systemd-pstore.service runs, the
   records were moved there before srs-root looked; those are dated when they were saved, at the next start-up) */
static void pstore_line(void *ctx, const char *line)
{
    prev_ctx *c = ctx;
    char name[160], word[8] = "";
    long long size, t;
    if (sscanf(line, "%159s %lld %lld %7s", name, &size, &t, word) >= 3 && t > 0) rh_pstore_add(c->rep, name, t, size, !strcmp(word, "var"));
}

/* ---- the kernel lines near the end ---- */

static int gpu_line(const char *m)
{
    const char *p;
    if (!strstr(m, "amdgpu")) return 0;
    if ((p = strstr(m, "ring ")) && strstr(p, "timeout") && !strstr(p, "soft recovered")) return 1;
    return strstr(m, "GPU reset begin") || strstr(m, "MODE1 reset");
}

/* a kernel error line: a panic, an Oops or a "BUG:" report. "BUG:" counts only at the start of the message or after ": "
   ("watchdog: BUG: soft lockup" too), never inside a word ("DEBUG:") or a sentence (4.3 final review, B4) */
static int panic_line(const char *m)
{
    if (strstr(m, "Kernel panic")) return 1;
    for (const char *p = m; (p = strstr(p, "BUG:")); p += 4)
        if (p == m || (p - m >= 2 && p[-1] == ' ' && p[-2] == ':')) return 1;
    return !strncmp(m, "Oops", 4) || strstr(m, "Oops:") != NULL;
}

/* the kernel's hard-lockup watchdog firing (not "watchdog did not stop!" at a shutdown, not "NMI watchdog: Enabled"; a soft
   lockup's line says "BUG:", a kernel error line, which comes first) */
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

/* logind's "<what> requested from client PID N ('comm') ...": comm, 1-15 printable ASCII characters, else "". logind writes
   this one line shape for every action (its format string is "%s requested from client PID ..."), a suspend or hibernate
   too: only a line that starts with a shutdown's own word names who ended the start-up (4.3 final review, B9; "soft-reboot"
   is not one: it does not end the start-up) */
static void client_line(void *ctx, const char *line)
{
    static const char *const act[] = { "poweroff", "power-off", "reboot", "halt", "kexec" };
    static const char mid[] = " requested from client PID ";
    char *out = ctx, msg[EX_MAXLINE + 1], unit[64];
    const char *p = NULL, *q;
    long long t;
    int prio;
    size_t n, i;
    if (!j_line(line, msg, sizeof msg, &t, &prio, unit, sizeof unit)) return;
    for (i = 0; i < sizeof act / sizeof *act && !p; i++) {
        size_t l = strlen(act[i]);
        if (!strncasecmp(msg, act[i], l) && !strncmp(msg + l, mid, sizeof mid - 1)) p = msg + l + sizeof mid - 1;
    }
    if (!p) return;
    out[0] = 0;   /* the newest such line decides, named or not */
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
    /* (unit: room for a whole unit name, 255 characters at most - an escaped one that holds a UUID is longer than 63) */
    char raw[EX_MAXLINE + 1], msg[EX_MAXLINE], unit[256], out[sizeof ((be_result *)0)->tail[0]], full[sizeof unit + 2 + sizeof msg];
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
    snprintf(full, sizeof full, "%s: %s", unit[0] ? unit : "?", msg);
    {
        /* 4.3 final review (X7): a line too long for the tail ends at its last whole word, so an identifier at the cut (a
           UUID, a serial, a MAC) is never left as a fragment the redaction cannot know; no space before the cut: not kept */
        size_t k = strlen(full);
        if (k >= sizeof out) {
            k = sizeof out - 1;
            if (full[k] != ' ') while (k && full[k - 1] != ' ') k--;   /* inside a word: back to its start */
            while (k && full[k - 1] == ' ') k--;
            if (!k) return;
        }
        memcpy(out, full, k);
        out[k] = 0;
    }
    if (s->n == s->cap) {
        int nc = s->cap ? s->cap * 2 : 64;
        char **x = realloc(s->line, sizeof *x * (size_t)nc);
        if (!x) return;
        s->line = x; s->cap = nc;
    }
    if ((s->line[s->n] = strdup(out))) s->n++;
}

/* explain's built-in list, loaded once (ex_builtin's own load is lazy and unlocked; a worker thread may get here) */
static pthread_once_t ex_once = PTHREAD_ONCE_INIT;
static const ex_set *ex_list;
static void ex_load_once(void) { ex_list = ex_builtin(NULL, 0); }

static void fill_tail(be_result *r, const char *text)
{
    tscan s = { NULL, NULL, 0, 0 };
    pthread_once(&ex_once, ex_load_once);
    s.set = ex_list;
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
    long long b_first = 0, next_first = 0, ps_t = 0;
    habit_ctx hc = { 0, 0, 0 };
    int st, req, hw_mce = 0, ps_near = 0;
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
    if (!boot_at(rep, -1)) { free(rep); return not_known(r, BE_WHY_ONLY_THIS); }
    if ((st = status_of(in->status, "prev-markers.json")) == -1) { free(rep); return not_known(r, "journal not readable"); }
    if (st == -2 || !in->markers) { free(rep); return not_known(r, "boot data not collected"); }

    /* the previous start-up as Reset history reads it: rh_classify once, after every line is in */
    rep->ok = 1; rep->wanted = rep->nboot; rep->markers_read = 1;
    each_line(in->habit, habit_line, &hc);
    rep->habit_completion = hc.completion;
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
    /* 4.3 final review (B3): a pstore record decides only when it is of the end of that start-up: written from BE_NEAR_END_S
       before its last journal line up to the next start-up's first line (the journal's last lines can be minutes older than
       the crash), or, a record systemd-pstore saved (var), saved in this start-up's first BE_NEAR_END_S seconds. An Oops
       from hours earlier, after which the PC ran on, stays on the page (r->pstore) and decides nothing */
    for (int i = 0; i < rep->npstore; i++) {
        long long t = rep->ps[i].t * US, from = b->last_us > 0 ? b->last_us - (long long)BE_NEAR_END_S * US : b_first;
        if (!rep->ps[i].t) continue;
        if (from < b_first) from = b_first;
        if (t >= from && (!next_first || t < next_first)) { ps_near = 1; if (t > ps_t) ps_t = t; }
        else if (rep->ps[i].var && next_first && t >= next_first && t - next_first <= (long long)BE_NEAR_END_S * US) ps_near = 1;
    }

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
       "Journal stopped" with no shutdown line counts as an end only when the data has "Journal started" lines too (srs-root's
       markers query and the one here both ask for them; data from elsewhere may not): without them the initrd's stop, a few
       seconds into a start-up that crashed within RH_BEGAN_SECS, looks like the last one */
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
    } else if (ps_near || ks.panic_near) {
        r->cls = BE_PANIC;
        r->kind = b->shut_kind;   /* (B5: 0 = no shutdown line, which the sentence then says) */
        if (ks.panic_near) { r->event_us = ks.panic_t; snprintf(r->detail, sizeof r->detail, "%s", ks.panic_msg); }
        else r->event_us = ps_t;   /* the newest record written at that start-up's end (0: only saved copies, dated later) */
    } else if (hw_mce || rs.hit || (fch & FCH_HWERR)) {
        r->cls = BE_HWERR;
        r->kind = b->shut_kind;
        if (hw_mce) { r->event_us = ks.mce_t; snprintf(r->detail, sizeof r->detail, "%s", mce_detail); }
        else if (rs.hit) { r->event_us = rs.t; snprintf(r->detail, sizeof r->detail, "%s", rs.msg); }
        else snprintf(r->detail, sizeof r->detail, "%s", r->fch_text);
    } else if (req == REQ_UNFINISHED && b->hang_unit[0]) {
        r->cls = BE_UNFINISHED;
        r->kind = b->shut_kind;
        snprintf(r->waiting, sizeof r->waiting, "%s", b->hang_unit);
        r->event_us = b->shut_us;   /* (Task 13: the sentence says when the shutdown started) */
    } else if (ks.gpu_near) {
        r->cls = BE_GPU_RESET;
        r->kind = b->shut_kind;
        snprintf(r->detail, sizeof r->detail, "%s", ks.card);
        r->event_us = ks.gpu_t;
    } else if (ks.wd || (fch & FCH_WATCHDOG)) {
        r->cls = BE_WATCHDOG;
        r->kind = b->shut_kind;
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
    } else {
        r->cls = BE_NO_SHUTDOWN;
        /* 4.3 final review (B14): a journal that stores no shutdown line at all (MaxLevelStore=warning) reads like this at
           every start-up: when none of BE_QUIET_MIN or more earlier start-ups has one either, say so and do not notify */
        if (hc.listed >= BE_QUIET_MIN && !hc.requested) r->quiet_boots = hc.listed;
    }
    free(rep);
    return 0;
}

int be_notifies(const be_result *r, int notify_clean)
{
    if (!r) return 0;
    if (r->cls == BE_NO_SHUTDOWN && r->quiet_boots >= BE_QUIET_MIN) return 0;   /* (B14: this journal may record no shutdown at all) */
    if (r->cls >= BE_UNFINISHED && r->cls <= BE_NO_SHUTDOWN) return 1;
    return r->cls == BE_CLEAN ? notify_clean != 0 : 0;
}

/* ---- Task 13: where the texts come from ---- */

static int testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }

/* a boot ID as 32 lower-case hex digits; dashes = 1: /proc's shape (8-4-4-4-12) is allowed. 0 = done, -1 = not an ID */
static int norm_id(const char *s, char id[33], int dashes)
{
    int n = 0;
    for (; *s && *s != '\n' && *s != '\r'; s++) {
        if (dashes && *s == '-') continue;
        if (!isxdigit((unsigned char)*s) || n == 32) return -1;
        id[n++] = (char)tolower((unsigned char)*s);
    }
    if (n != 32) return -1;
    id[32] = 0;
    return 0;
}

/* this start-up's ID, the way bootcheck.h's bc_boot_id reads it: /proc/sys/kernel/random/boot_id without its dashes; in test
   mode only SRS_TEST_BOOTCHECK_BOOT_ID (never /proc). 0 = done */
static int this_boot_id(char id[33])
{
    char b[80];
    FILE *f;
    size_t n;
    if (testing()) {
        const char *t = getenv("SRS_TEST_BOOTCHECK_BOOT_ID");
        return t ? norm_id(t, id, 1) : -1;
    }
    if (!(f = fopen("/proc/sys/kernel/random/boot_id", "re"))) return -1;
    n = fread(b, 1, sizeof b - 1, f);
    fclose(f);
    b[n] = 0;
    return norm_id(b, id, 1);
}

#define KIB ((size_t)1 << 10)
#define MIB ((size_t)1 << 20)

/* a regular file, at most cap bytes of it (keep_end: its end, from the first whole line; else its start). NUL bytes become
   spaces. NULL = missing, not a regular file (a FIFO or a folder is never read), or empty of memory */
static char *read_capped(const char *path, size_t cap, int keep_end)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    struct stat sb;
    char *b, *x;
    size_t got = 0, i;
    int cut = 0;
    if (fd < 0) return NULL;
    if (fstat(fd, &sb) || !S_ISREG(sb.st_mode) || !(b = malloc(cap + 1))) { close(fd); return NULL; }
    if (keep_end && sb.st_size > 0 && (unsigned long long)sb.st_size > cap) {
        cut = lseek(fd, (off_t)(sb.st_size - (off_t)cap), SEEK_SET) >= 0;
        if (!cut) { free(b); close(fd); return NULL; }
    }
    while (got < cap) {
        ssize_t l = read(fd, b + got, cap - got);
        if (l < 0 && errno == EINTR) continue;
        if (l <= 0) break;
        got += (size_t)l;
    }
    close(fd);
    for (i = 0; i < got; i++) if (!b[i]) b[i] = ' ';
    b[got] = 0;
    if (cut) {   /* (the first line is only its end: left out) */
        char *nl = strchr(b, '\n');
        size_t skip = nl ? (size_t)(nl + 1 - b) : got;
        memmove(b, b + skip, got - skip + 1);
        got -= skip;
    }
    if ((x = realloc(b, got + 1))) b = x;
    return b;
}

/* boot.txt's boot_id (Task 3: "boot_id=<32 lower-case hex>"); 0 = read */
static int boot_txt_id(const char *text, char id[33])
{
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        if (!strncmp(p, "boot_id=", 8)) {
            char v[40];
            size_t l = (nl ? (size_t)(nl - p) : strlen(p)) - 8;
            if (l && p[8 + l - 1] == '\r') l--;
            if (l != 32) return -1;
            memcpy(v, p + 8, 32); v[32] = 0;
            return norm_id(v, id, 0);
        }
        p = nl ? nl + 1 : NULL;
    }
    return -1;
}

static int root_why(be_result *r, const char *why)
{
    memset(r, 0, sizeof *r);
    r->cls = BE_NOT_KNOWN;
    r->from_root = 1;
    snprintf(r->why, sizeof r->why, "%s", why);
    return -1;
}

/* <root_cache>/boot-check/<name> (or <root_cache>/<name> when sub is NULL), at most cap bytes */
static char *root_file(const char *root_cache, const char *sub, const char *name, size_t cap, int keep_end)
{
    char p[4096];
    int w = sub ? snprintf(p, sizeof p, "%s/%s/%s", root_cache, sub, name) : snprintf(p, sizeof p, "%s/%s", root_cache, name);
    return w > 0 && (size_t)w < sizeof p ? read_capped(p, cap, keep_end) : NULL;
}

int be_from_root(const char *root_cache, be_result *r)
{
    char me[33], theirs[33], *boot;
    char *list, *markers, *kernel, *tail, *logind, *ras, *pstore, *habit, *status, *dmesg;
    be_input in;
    int rc;
    if (!r) return -1;
    if (!root_cache || !root_cache[0]) return root_why(r, "srs-root's boot data was not collected");
    if (!(boot = root_file(root_cache, "boot-check", "boot.txt", 4 * KIB, 0))) return root_why(r, "srs-root's boot data was not collected");
    rc = boot_txt_id(boot, theirs);
    free(boot);
    if (rc) return root_why(r, "srs-root's boot data has no readable start-up ID");
    if (this_boot_id(me)) return root_why(r, "this start-up's ID could not be read");
    if (strcmp(me, theirs)) return root_why(r, "srs-root's boot data is from an earlier start-up");   /* (IDs matched, never shown) */

    /* each file up to its own limit (Task 3's line caps with room to spare); the end of the previous start-up's files */
    list    = root_file(root_cache, "boot-check", "list.txt", 1 * MIB, 1);
    markers = root_file(root_cache, "boot-check", "prev-markers.json", 8 * MIB, 1);
    kernel  = root_file(root_cache, "boot-check", "prev-kernel.json", 32 * MIB, 1);
    tail    = root_file(root_cache, "boot-check", "prev-tail.json", 4 * MIB, 1);
    logind  = root_file(root_cache, "boot-check", "prev-logind.json", 1 * MIB, 1);
    ras     = root_file(root_cache, "boot-check", "prev-ras.json", 2 * MIB, 1);
    pstore  = root_file(root_cache, "boot-check", "pstore.txt", 256 * KIB, 0);
    habit   = root_file(root_cache, "boot-check", "habit.txt", 64 * KIB, 0);
    status  = root_file(root_cache, "boot-check", "status.txt", 64 * KIB, 0);
    dmesg   = root_file(root_cache, NULL, "dmesg.txt", 16 * MIB, 0);   /* (its start: the reset reason is logged early) */
    in.list = list; in.markers = markers; in.kernel = kernel; in.tail = tail; in.logind = logind; in.ras = ras;
    in.pstore = pstore; in.habit = habit; in.cur_kernel = dmesg; in.status = status;
    rc = be_classify(&in, r);
    r->from_root = 1;
    /* 4.3 final review (B1): srs-root runs at boot at the lowest CPU and I/O priority with a time limit per query and for
       the whole step; on a slow disk a query fails (124) or is skipped. Its "not known" is then not the last word, and
       neither is a class decided without the previous start-up's kernel lines (no GPU reset, machine check or panic line
       could be seen): -1, the class and why kept, and the caller reads the journal as the user. Only "the journal keeps only
       this start-up" is final: no later reading finds an earlier start-up */
    if (!rc) {
        if (r->cls == BE_NOT_KNOWN) rc = strcmp(r->why, BE_WHY_ONLY_THIS) ? -1 : 0;
        else if (status_of(status, "prev-kernel.json") < 0) rc = -1;
    }
    free(list); free(markers); free(kernel); free(tail); free(logind); free(ras); free(pstore); free(habit); free(status); free(dmesg);
    return rc;
}

/* ---- be_from_live: the journal read as the user ---- */

/* (the six IDs of srs-root's markers query, "Journal started" f77379a8... too: 4.3 final review, B6 - without it a start-up that
   ended with the final "Journal stopped" alone read "no shutdown" here and "clean" from srs-root's files) */
#define ID_LIST "MESSAGE_ID=98268866d1d54a499c4e98921d93bc40", "+", "MESSAGE_ID=39f53479d3a045ac8e11786248231fbf", "+", \
                "MESSAGE_ID=d93fb3c9c24d451a97cea615ce59c00b", "+", "MESSAGE_ID=9d1aaa27d60140bd96365438aad20286", "+", \
                "MESSAGE_ID=d9b373ed55a64feb8242e02dbe79a49c", "+", "MESSAGE_ID=f77379a8490b408bbe5f6940505a777b"
#define MARKER_FIELDS "--output-fields=MESSAGE,MESSAGE_ID,UNIT,JOB_TYPE,JOB_RESULT,UNIT_RESULT,SYSLOG_IDENTIFIER,_SOURCE_REALTIME_TIMESTAMP"
#define JQ_LINE_MAX MIB   /* run_journal leaves out a line longer than this */
#define LIVE_N_MARKERS 2000
#define LIVE_N_KERNEL 20000
#define LIVE_N_TAIL 300
#define LIVE_N_LOGIND 50
#define LIVE_N_RAS 200
#define LIVE_CUR_CAP (4 * MIB)   /* this start-up's kernel lines: the first that fit (the reset reason is in the first second) */

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* one journalctl query into a new buffer of up to cap bytes. nbuf (the argv's "-n" value, written here): want > 0 = the
   newest want lines; NULL = no -n. rh_journal_lines keeps the FIRST whole lines that fit,
   so a full buffer would lose the newest: when fewer lines came than asked and the buffer may have been full (less room left
   than one line can take), it runs again for the newest half of what fitted. *lines: how many, -1 = it failed (NULL) */
static char *jq(const char *const *argv, char *nbuf, size_t nsz, int want, size_t cap, int *lines)
{
    char *out = malloc(cap), *x;
    int k;
    *lines = -1;
    if (!out) return NULL;
    if (nbuf) snprintf(nbuf, nsz, "%d", want);
    k = rh_journal_lines(argv, out, cap);
    if (nbuf && want > 1 && k > 1 && k < want && strlen(out) + JQ_LINE_MAX + 2 > cap) {
        snprintf(nbuf, nsz, "%d", k / 2);
        k = rh_journal_lines(argv, out, cap);
    }
    if (k < 0) { free(out); return NULL; }
    *lines = k;
    if ((x = realloc(out, strlen(out) + 1))) out = x;
    return out;
}

/* one pstore folder's files for pstore.txt's lines: "name size mtime" (var: "name size mtime var", the name with its dated
   folders, two levels at most); names and dates only, never the contents; a link or an odd name is left out. 1 = listed.
   4.3 re-review (N1): the NEWEST RH_MAX_PSTORE records of both folders together are kept (the oldest kept one goes when a
   newer one is met; the rest stay in the order met), never the first ones met - the saved-records folder only grows, and
   the last crash's record must not be the one left out. At most RH_PSTORE_SCAN folder entries are looked at in all */
typedef struct { char name[160]; long long size, t; int var; } psrec;
typedef struct { psrec e[RH_MAX_PSTORE]; int n, seen; } pslist;
static int pstore_dir(pslist *l, const char *dir, const char *rel, int var, int depth)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d) return 0;
    while (l->seen < RH_PSTORE_SCAN && (e = readdir(d))) {
        char path[900], name[160];
        struct stat sb;
        psrec *s;
        long long mt;
        size_t k = strlen(e->d_name), i;
        if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2]))) continue;   /* (. and .. are not entries) */
        l->seen++;
        if (e->d_name[0] == '.' || strlen(rel) + k > 150) continue;
        for (i = 0; i < k; i++) if ((unsigned char)e->d_name[i] <= ' ' || (unsigned char)e->d_name[i] >= 0x7f) break;
        if (i < k) continue;
        if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path) continue;
        snprintf(name, sizeof name, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name);
        if (lstat(path, &sb)) continue;
        if (S_ISDIR(sb.st_mode)) { if (var && depth < 2) pstore_dir(l, path, name, var, depth + 1); continue; }
        if (!S_ISREG(sb.st_mode)) continue;
        mt = (long long)sb.st_mtime;
        if (mt < 0 || mt > 253402300799LL) mt = 0;   /* (as rh_pstore_add reads it: not known, so the oldest) */
        if (l->n >= RH_MAX_PSTORE) {
            int old = 0, j;
            for (j = 1; j < l->n; j++) if (l->e[j].t < l->e[old].t) old = j;
            if (mt <= l->e[old].t) continue;
            memmove(&l->e[old], &l->e[old + 1], (size_t)(l->n - old - 1) * sizeof l->e[0]);
            l->n--;
        }
        s = &l->e[l->n++];
        snprintf(s->name, sizeof s->name, "%s", name);
        s->size = (long long)sb.st_size; s->t = mt; s->var = var;
    }
    closedir(d);
    return 1;
}

/* the firmware's own pstore folder (/sys/fs/pstore, usually only root may list it) and the folder systemd-pstore.service moves
   its records to at the next start-up (/var/lib/systemd/pstore: 4.3 final review, B3); test mode: SRS_TEST_RESETS_PSTORE/sys
   and /var only. NULL = neither could be listed */
static char *pstore_list(void)
{
    char sys[600] = "/sys/fs/pstore", var[600] = "/var/lib/systemd/pstore", *out;
    size_t used = 0, cap = 48 * KIB;
    pslist *l;
    int any;
    if (testing()) {
        const char *t = getenv("SRS_TEST_RESETS_PSTORE");
        if (!t || t[0] != '/') return NULL;
        snprintf(sys, sizeof sys, "%s/sys", t);
        snprintf(var, sizeof var, "%s/var", t);
    }
    if (!(l = calloc(1, sizeof *l))) return NULL;
    any = pstore_dir(l, sys, "", 0, 0);
    any |= pstore_dir(l, var, "", 1, 0);
    if (!any || !(out = malloc(cap))) { free(l); return NULL; }
    out[0] = 0;
    for (int i = 0; i < l->n; i++) {
        int w = snprintf(out + used, cap - used, "%s %lld %lld%s\n", l->e[i].name, l->e[i].size, l->e[i].t, l->e[i].var ? " var" : "");
        if (w < 0 || (size_t)w >= cap - used) { out[used] = 0; break; }
        used += (size_t)w;
    }
    free(l);
    return out;
}

static void st_add(char *st, size_t n, const char *file, int lines, int ran)
{
    size_t l = strlen(st);
    if (!ran) snprintf(st + l, n - l, "%s skipped time\n", file);
    else if (lines < 0) snprintf(st + l, n - l, "%s failed 1\n", file);
    else snprintf(st + l, n - l, "%s ok\n", file);
}

/* this PC's habit (Task 3's habit.txt, "boot <index> completion <0|1> request <0|1>") from its start-ups -2 .. -6 in the list:
   each one's shutdown lines (the -1 query's, with -b <index>), then Reset history's own rule (rh_habit_proof): completion =
   a line at or after the shutdown line that proves a good shutdown is logged here (an unmount or swapoff with
   JOB_RESULT=done, a "Reached target" completion, the final "Journal stopped"; never a failed unmount: 4.3 final review,
   B2), request = a shutdown line */
static char *live_habit(const char *list, long long deadline, int *ran)
{
    rh_report *rep = calloc(1, sizeof *rep);
    char *out = NULL;
    int asked[5] = { 0 }, any = 0;
    *ran = 1;
    if (!rep) return NULL;
    if (rh_parse_boots(rep, list, RH_MAX_BOOTS) > 0) {
        rep->ok = 1; rep->wanted = rep->nboot; rep->markers_read = 1;
        for (int i = 0; i < rep->nboot; i++) {
            int idx = rep->boot[i].index, k;
            char b[8], n[16], *t;
            if (idx > -2 || idx < -6) continue;
            if (mono_ms() > deadline) { *ran = 0; break; }
            snprintf(b, sizeof b, "%d", idx);
            {
                const char *argv[] = { "journalctl", "--no-pager", "-q", "-b", b, "-o", "json", "-n", n, MARKER_FIELDS, ID_LIST, NULL };
                t = jq(argv, n, sizeof n, LIVE_N_MARKERS, 8 * MIB, &k);
            }
            if (!t) continue;   /* (journalctl: that start-up's data is not there) */
            const char *p = t;
            while (*p) {
                const char *nl = strchr(p, '\n');
                size_t l = nl ? (size_t)(nl - p) : strlen(p);
                char *line = strndup(p, l);
                if (line) { rh_marker(rep, line); free(line); }
                p = nl ? nl + 1 : p + l;
            }
            free(t);
            asked[-idx - 2] = 1;
            any = 1;
        }
        if (any) {
            rh_classify(rep);
            if ((out = malloc(512))) {
                out[0] = 0;
                for (int i = 0; i < rep->nboot; i++) {
                    const rh_boot *bt = &rep->boot[i];
                    size_t l = strlen(out);
                    if (bt->index > -2 || bt->index < -6 || !asked[-bt->index - 2]) continue;
                    snprintf(out + l, 512 - l, "boot %d completion %d request %d\n", bt->index, rh_habit_proof(bt), bt->shut_kind != 0);
                }
            }
        }
    }
    free(rep);
    return out;
}

static int has_prev(const char *list)
{
    rh_report *rep;
    int yes = 0;
    if (!list || !(rep = calloc(1, sizeof *rep))) return 0;
    if (rh_parse_boots(rep, list, RH_MAX_BOOTS) > 0)
        for (int i = 0; i < rep->nboot; i++) yes |= rep->boot[i].index == -1;
    free(rep);
    return yes;
}

int be_from_live(be_result *r)
{
    char *list = NULL, *markers = NULL, *kernel = NULL, *tail = NULL, *logind = NULL, *ras = NULL, *pstore = NULL, *habit = NULL;
    char *cur = NULL, status[1024] = "", n[16];
    int k_list, k_cur, k_kernel = -1, k_markers = -1, k_tail = -1, k_logind = -1, k_ras = -1, ran_habit = 1, ran_tail = 1, ran_ras = 1;
    int prev, rc;
    long long deadline = mono_ms() + (long long)RH_TOTAL_SECS * 1000;   /* (the optional queries start only before this) */
    be_input in;
    if (!r) return -1;

    /* the boot list (plain, as srs-root saves it) and this start-up's oldest kernel lines (the reset reason) */
    {
        const char *argv[] = { "journalctl", "--no-pager", "-q", "--list-boots", NULL };
        list = jq(argv, NULL, 0, 0, 4 * MIB, &k_list);
    }
    {   /* no -n here, on purpose: "-n +N" (the oldest N) is systemd 254's; older journalctl reads "+3000" as 3000, the NEWEST
           lines, and exits 0, so the reset reason from the first second would be lost late in a long session. Without -n,
           rh_journal_lines keeps the first whole lines that fit, which are the oldest; the run stays bounded by its time
           limit (RH_JOURNAL_SECS) and run_journal's 64 MB limit */
        const char *argv[] = { "journalctl", "--no-pager", "-q", "-b", "0", "-k", "-o", "cat", NULL };
        cur = jq(argv, NULL, 0, 0, LIVE_CUR_CAP, &k_cur);
    }
    prev = has_prev(list);
    if (prev) {
        const char *argv[] = { "journalctl", "--no-pager", "-q", "-b", "-1", "-k", "-o", "json", "-n", n,
                               "--output-fields=MESSAGE,PRIORITY,_SOURCE_MONOTONIC_TIMESTAMP", NULL };
        kernel = jq(argv, n, sizeof n, LIVE_N_KERNEL, 32 * MIB, &k_kernel);
    }
    /* an account outside the systemd-journal / adm / wheel groups sees only its own journal: a boot list (from its own
       files) and its own programs' lines, but no kernel lines at all, for this start-up or the one before (journalctl's
       "insufficient permissions" hint goes to stderr, which is not read). Not known: never "no shutdown". (This start-up
       always has kernel lines in a journal one may read; the previous one's query may also have failed outright) */
    if (k_cur == 0 && (!prev || k_kernel <= 0)) {
        free(list); free(cur); free(kernel);
        memset(r, 0, sizeof *r);
        r->cls = BE_NOT_KNOWN;
        snprintf(r->why, sizeof r->why, "your account cannot read the system journal");
        return 0;
    }
    if (prev) {
        {
            const char *argv[] = { "journalctl", "--no-pager", "-q", "-b", "-1", "-o", "json", "-n", n, MARKER_FIELDS, ID_LIST, NULL };
            markers = jq(argv, n, sizeof n, LIVE_N_MARKERS, 8 * MIB, &k_markers);
        }
        {
            const char *argv[] = { "journalctl", "--no-pager", "-q", "-b", "-1", "-o", "json", "-n", n, "--output-fields=MESSAGE",
                                   "SYSLOG_IDENTIFIER=systemd-logind", NULL };
            logind = jq(argv, n, sizeof n, LIVE_N_LOGIND, 4 * MIB, &k_logind);
        }
        habit = live_habit(list, deadline, &ran_habit);
        if ((ran_ras = mono_ms() <= deadline)) {
            const char *argv[] = { "journalctl", "--no-pager", "-q", "-b", "-1", "-o", "json", "-n", n, "--output-fields=MESSAGE",
                                   "SYSLOG_IDENTIFIER=rasdaemon", NULL };
            ras = jq(argv, n, sizeof n, LIVE_N_RAS, 4 * MIB, &k_ras);
        }
        if ((ran_tail = mono_ms() <= deadline)) {
            const char *argv[] = { "journalctl", "--no-pager", "-q", "-b", "-1", "-o", "json", "-n", n, "-p", "warning",
                                   "--output-fields=MESSAGE,SYSLOG_IDENTIFIER,PRIORITY", NULL };
            tail = jq(argv, n, sizeof n, LIVE_N_TAIL, 4 * MIB, &k_tail);
        }
        pstore = pstore_list();
    }
    st_add(status, sizeof status, "list.txt", k_list, 1);
    st_add(status, sizeof status, "prev-markers.json", k_markers, 1);
    st_add(status, sizeof status, "prev-kernel.json", k_kernel, 1);
    st_add(status, sizeof status, "prev-tail.json", k_tail, ran_tail);
    st_add(status, sizeof status, "prev-logind.json", k_logind, 1);
    st_add(status, sizeof status, "prev-ras.json", k_ras, ran_ras);
    st_add(status, sizeof status, "habit.txt", habit ? 0 : -1, ran_habit);
    in.list = list; in.markers = markers; in.kernel = kernel; in.tail = tail; in.logind = logind; in.ras = ras;
    in.pstore = pstore; in.habit = habit; in.cur_kernel = cur; in.status = status;
    rc = be_classify(&in, r);
    r->from_root = 0;
    free(list); free(markers); free(kernel); free(tail); free(logind); free(ras); free(pstore); free(habit); free(cur);
    return rc;
}

/* ---- be_sentence ---- */

/* now (test mode: SRS_TEST_BOOTEND_NOW, unix seconds, so "today" does not depend on when the test runs) */
static time_t be_now(void)
{
    const char *t = testing() ? getenv("SRS_TEST_BOOTEND_NOW") : NULL;
    return t && *t ? (time_t)strtoll(t, NULL, 10) : time(NULL);
}

/* local time: "08:37" today, "Sat 08:37" another day; secs: with seconds. The weekday from a fixed table, not strftime's
   "%a": srs-gui runs in the user's locale and the command line in "C", and the sentence is English (4.3 final review, B10) */
static void be_when(long long us, int secs, char *b, size_t n)
{
    static const char *const wd[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    time_t t = (time_t)(us / 1000000), now = be_now();
    struct tm tm, tn;
    char day[8] = "", sec[8] = "";
    if (!localtime_r(&t, &tm) || !localtime_r(&now, &tn)) { snprintf(b, n, "?"); return; }
    if ((tm.tm_year != tn.tm_year || tm.tm_yday != tn.tm_yday) && tm.tm_wday >= 0 && tm.tm_wday < 7) snprintf(day, sizeof day, "%s ", wd[tm.tm_wday]);
    if (secs) snprintf(sec, sizeof sec, ":%02d", tm.tm_sec % 100);
    snprintf(b, n, "%s%02d:%02d%s", day, tm.tm_hour % 100, tm.tm_min % 100, sec);
}

/* journal text for a sentence: control characters as spaces, without a closing full stop (the sentence has its own) */
static void plain(const char *s, char *out, size_t n)
{
    size_t i = 0, l;
    for (; s && *s && i + 1 < n; s++) out[i++] = (unsigned char)*s < 0x20 || (unsigned char)*s == 0x7f ? ' ' : *s;
    out[i] = 0;
    l = strlen(out);
    while (l && (out[l - 1] == '.' || out[l - 1] == ' ')) out[--l] = 0;
}

/* who asked for the shutdown, in the words its own menu uses (R4) */
static void client_words(const be_result *r, char *b, size_t n)
{
    int restart = r->kind == RH_RESTART || r->kind == RH_KEXEC;
    char c[sizeof r->client];
    plain(r->client, c, sizeof c);
    if (!strcmp(r->client, "plasma-shutdown")) snprintf(b, n, "%s", restart ? "Plasma's Restart" : "Plasma's Shut Down");
    else if (!strcmp(r->client, "gnome-session-b")) snprintf(b, n, "%s", restart ? "GNOME's Restart" : "GNOME's Power Off");
    else if (!strcmp(r->client, "systemctl")) snprintf(b, n, "systemctl");
    else snprintf(b, n, "a program (%s)", c);
}

void be_sentence(const be_result *r, char *out, size_t n)
{
    char t[48] = "", last[48] = "", who[80], d[(sizeof r->detail > sizeof r->waiting ? sizeof r->detail : sizeof r->waiting) + 8], at[64] = "";
    char nosd[96] = "";   /* (B5) "No shutdown was recorded after it (last entry 08:37:58)." when the start-up has no shutdown line */
    long long ev;
    if (!out || !n) return;
    out[0] = 0;
    if (!r || r->cls <= BE_NOT_KNOWN || r->cls >= BE_N) {
        if (r && r->cls == BE_NOT_KNOWN) plain(r->why, d, sizeof d);
        else d[0] = 0;
        if (d[0]) snprintf(out, n, "How the last start-up ended is not known: %s.", d);
        else snprintf(out, n, "How the last start-up ended is not known.");
        return;
    }
    ev = r->event_us > 0 ? r->event_us : r->last_us;   /* (no deciding line with a time: the last entry; neither: no time) */
    if (ev > 0) { be_when(ev, 0, t, sizeof t); snprintf(at, sizeof at, " at %s", t); }
    if (r->last_us > 0) be_when(r->last_us, 1, last, sizeof last);
    /* 4.3 final review (B5): a kernel error, a hardware error, a graphics-card reset or a watchdog is not yet the end: say
       that the log then stopped without a shutdown, and when (spec section 6: each result shows the last journal time) */
    if (!r->kind && last[0]) snprintf(nosd, sizeof nosd, " No shutdown was recorded after it (last entry %s).", last);
    else if (!r->kind) snprintf(nosd, sizeof nosd, " No shutdown was recorded after it.");
    switch (r->cls) {
    case BE_CLEAN:
        if (r->certain && r->client[0]) {
            client_words(r, who, sizeof who);
            snprintf(out, n, "The last start-up ended normally: %s%s.", who, at);
        } else if (r->certain) snprintf(out, n, "The last start-up ended normally%s.", at);
        else {
            plain(r->detail, d, sizeof d);
            if (d[0]) snprintf(out, n, "The last start-up ended normally%s (no 'finished' line was logged; a stop job timed out: %s).", at, d);
            else snprintf(out, n, "The last start-up ended normally%s (no 'finished' line was logged).", at);
        }
        break;
    case BE_UNFINISHED: {
        char started[64] = "", lastp[80] = "";
        if (r->event_us > 0) { be_when(r->event_us, 0, t, sizeof t); snprintf(started, sizeof started, " started at %s", t); }
        if (last[0]) snprintf(lastp, sizeof lastp, " (last entry %s)", last);
        plain(r->waiting, d, sizeof d);
        if (d[0]) snprintf(out, n, "The last shutdown%s %sdid not finish: the last thing it was waiting for was %s%s.", started, started[0] ? "but " : "", d, lastp);
        else snprintf(out, n, "The last shutdown%s %sdid not finish: the PC froze while shutting down%s.", started, started[0] ? "but " : "", lastp);
        break;
    }
    case BE_PANIC:   /* (B4: what the log shows - a panic, an Oops or a BUG report; after the last two the kernel may have run on) */
        snprintf(out, n, "The last start-up ended after a kernel error (panic, Oops or BUG)%s.%s", at, nosd);
        break;
    case BE_HWERR:
        plain(r->detail, d, sizeof d);
        if (d[0]) snprintf(out, n, "The last start-up ended with a hardware error: %s.%s", d, nosd);
        else snprintf(out, n, "The last start-up ended with a hardware error.%s", nosd);
        break;
    case BE_GPU_RESET:
        snprintf(out, n, "The graphics card reset%s; settings on the card may be back to defaults.%s", at, nosd);
        break;
    case BE_WATCHDOG:   /* (B5: "fired", not "reset the PC": the log shows the watchdog, not what reset the PC) */
        plain(r->detail, d, sizeof d);
        if (r->event_us > 0) { be_when(r->event_us, 0, t, sizeof t); snprintf(at, sizeof at, " at %s", t); }
        else at[0] = 0;   /* (the chipset's watchdog bit has no time of its own: never the last entry's) */
        if (d[0]) snprintf(out, n, "The last start-up ended after a watchdog fired%s (%s).%s", at, d, nosd);
        else snprintf(out, n, "The last start-up ended after a watchdog fired%s.%s", at, nosd);
        break;
    default: {   /* BE_NO_SHUTDOWN: never which of them (spec section 6) */
        char quiet[160] = "";
        /* (B14) a journal that may not record shutdowns at all: said, and not notified (be_notifies) */
        if (r->quiet_boots >= BE_QUIET_MIN)
            snprintf(quiet, sizeof quiet, " This PC's journal recorded no shutdown for the last %d start-ups either, so it may not record "
                                          "them at all.", r->quiet_boots);
        if (last[0]) snprintf(out, n, "The PC lost power or froze: no shutdown was recorded (last entry %s). A power cut, a tripped "
                                     "breaker, a freeze or a hard reset look the same from here.%s", last, quiet);
        else snprintf(out, n, "The PC lost power or froze: no shutdown was recorded. A power cut, a tripped breaker, a freeze or a "
                              "hard reset look the same from here.%s", quiet);
        break;
    }
    }
}
