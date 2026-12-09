/* burnerd_session.c - srs-burnerd's tuning session, automatic return and "how it was" (see burnerd_session.h).
 *
 * Tux Burner's plan for its phase 7 (11-23 design items T4 / T5: "tuning_session_begin stores the starting values; if
 * the client goes silent, the daemon restores them after a quiet wait, never immediately") was never built there; it
 * is built here first, in C (owner's answer 5 to the 3.0 design: "only in SRS"). Tux Burner is Copyright (C) 2026
 * Eugene Flanagin, a fork of PenguinBurner by jpietek; both GPL-3.0-or-later.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_session.h"
#include "burner_nvplan.h"
#include "burnerd_watch.h"
#include "burnerd_req.h"
#include "burner_plan.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { BS_NONE, BS_ACTIVE, BS_ORPHANED, BS_RETURN_DUE, BS_RETURNING };

/* the values a session or "how it was" keeps. AMD: vo, sclk (the core clock offset), mclk (the highest memory clock), cap_w.
   NVIDIA (3.0, untested on real hardware): sclk = the core clock offset, nvmem = the memory clock offset, cap_w, and the
   clock lock SRS's service had set (lmin / lmax, BC_NONE = none it knew of: NVML cannot read a lock back). cap_mw: NVIDIA's
   power limit exactly, in milliwatts (NVML keeps it so: 250.5 W set by nvidia-smi is not 250 W; RTM fix p1-F21), BC_NONE =
   not known (AMD keeps whole watts) */
typedef struct { int vo, sclk, mclk, cap_w, nvmem, lmin, lmax, nvidia, cap_mw; } bs_values;

typedef struct {
    int state;
    char token[BD_TOKEN_LEN + 1];
    unsigned uid;
    char pci[16], card[16];
    unsigned vid, did, svid, sdid;
    bs_values start;                /* what the driver's table showed when the session began (the table sysfs shows is the
                                       STAGED one: design 7.v item 12a) */
    long long begun_ms, last_hb_ms, gone_ms;
    long long hb_boot_ms, saved_hb_boot_ms;   /* the last heartbeat on CLOCK_BOOTTIME (kept on disk, at most BS_HB_SAVE_MS old) */
    int override_lact;              /* begun while LACT ran, with "test anyway" that root allows: the return uses it too */
    int no_return;                  /* begun although the return could not run then (the user typed the confirmation) */
    char no_return_why[400];
    int mclk_up_only;               /* 3.1.0: begun "memory clock up only" (Find best VRAM speed): bs_write_gate refuses a highest
                                       memory clock below start.mclk and going back to factory settings ("below-start") */
    long long due_since_ms, next_try_ms;   /* RETURN_DUE: when the return first fell due; not before next_try_ms */
    int tries;                      /* returns refused for a passing reason (nothing written), so far */
    int postponed;                  /* the return fell due but waited for quiet (a reset, or the service had just started) */
    char wait_code[32], wait_why[600];     /* the last such reason */
    char why_return[120];           /* why the return is made: "no heartbeat for 20 s", "its client asked" */
    char pub[BS_PUB_LEN + 1];       /* a public id of this session (not secret, unlike the token): in "last_return", so a
                                       client can tell its own return's outcome from another session's (3.0 triple check) */
    long long due_since_boot_ms;    /* due_since_ms on CLOCK_BOOTTIME, kept on disk (0 = not due yet) */
    /* 3.1.0 (the owner's hands-on test, 2026-12-01): what the session has put on the card (cur: the values of its last change
       that reached the driver, the start values before any), and the reset events of the card already looked at (seen_boot_s,
       CLOCK_BOOTTIME s): a GPU reset of the card while the session is open counts against cur (crash_note). asked: the
       client asked for the start values (tuning_session_end restore start): its return puts them back exactly, as before -
       the client has already avoided values that crashed the card itself (gpu_tune_run.c safe_return) */
    bs_values cur, prev;
    double seen_boot_s;
    int asked;
} bs_session;

static struct {
    char root[200], dir[240], boot[64];
    long owner;
    int hb_ms, quiet_ms, test, disk;   /* disk: the state folder can be used */
    int pause_ms;                      /* (the test build: SRS_BURNERD_TEST_RETURN_PAUSE_MS) */
    long long stale_ms, giveup_ms;
    void (*gates)(bd_gates *g);
} C = { "", "", "", 0, BS_HEARTBEAT_TIMEOUT_MS, RW_QUIET_MS, 0, 0, 0, BS_STALE_MS, BS_GIVE_UP_MS, NULL };

static pthread_mutex_t slk = PTHREAD_MUTEX_INITIALIZER;
static bs_session S;
static struct { int have, ok; char pci[16], token[BD_TOKEN_LEN + 1], pub[BS_PUB_LEN + 1], msg[1500]; long long mono_ms; } last;
static long long svc_start_ms;
static struct { int used; char pci[16]; unsigned vid, did, svid, sdid; bs_values v; } starts[BC_MAXGPU];
static pthread_t th;
static int th_running;
static volatile int th_stop;

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static long long boot_ms(void)   /* CLOCK_BOOTTIME: goes on while the PC sleeps, and while the service is stopped */
{
    struct timespec ts;
    clock_gettime(CLOCK_BOOTTIME, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void slog(int prio, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void slog(int prio, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "<%d>srs-burnerd: ", prio);   /* the journal's priority: 3 error, 4 warning, 5 notice */
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static long long left_s(long long ms) { return ms > 0 ? (ms + 999) / 1000 : 0; }
/* a time in plain words: "1 h", "10 min", "3 s" (whole units, rounded up) */
static const char *dur(long long ms, char *b, size_t n)
{
    if (ms < 0) ms = 0;
    if (ms >= 3600000 && ms % 3600000 == 0) snprintf(b, n, "%lld h", ms / 3600000);
    else if (ms >= 60000) snprintf(b, n, "%lld min", (ms + 59999) / 60000);
    else snprintf(b, n, "%lld s", (ms + 999) / 1000);
    return b;
}

static void vtext(const bs_values *v, char *b, size_t n)
{
    size_t l = 0;
    b[0] = 0;
#define V(x, f) if ((x) != BC_NONE && l < n) l += (size_t)snprintf(b + l, n - l, f, l ? ", " : "", x)
    V(v->vo, "%svoltage offset %+d mV");
    V(v->sclk, "%score clock offset %+d MHz");
    V(v->mclk, "%smemory clock %d MHz");
    if (v->cap_w != BC_NONE && v->cap_mw != BC_NONE && v->cap_mw % 1000 && l < n)   /* (p1-F21: 250.5 W is said as such) */
        l += (size_t)snprintf(b + l, n - l, "%spower limit %d.%03d W", l ? ", " : "", v->cap_mw / 1000, v->cap_mw % 1000);
    else V(v->cap_w, "%spower limit %d W");
    V(v->nvmem, "%smemory clock offset %+d MHz");
#undef V
    if (v->nvidia && l < n) {
        if (v->lmin != BC_NONE) l += (size_t)snprintf(b + l, n - l, "%score clock lock %d .. %d MHz (SRS's)", l ? ", " : "", v->lmin, v->lmax);
        else l += (size_t)snprintf(b + l, n - l, "%sno core clock lock of SRS", l ? ", " : "");
    }
    if (!l) snprintf(b, n, "no values known");
}

/* ------------------------------------------------------------------ 3.1.0: values that crashed the card */
/* The owner's hands-on test (2026-12-01): a search put back start values that had crashed the card. The search's own end
   avoids them now (gpu_tune_run.c safe_return), but when its client dies - and a GPU reset often takes the desktop and
   SRS with it - the service's automatic return put the plain start values back. So the service keeps, for 24 h and in
   memory only, the values a card had when the kernel reported a GPU reset of it during a tuning session (AMD: the
   voltage offset and the core clock offset; the memory clock is put back as it was, as a search never lowers it, and the
   power limit is not judged). The blame goes to the values the session had changed from its start values (the memory
   clock and the power limit count as changed values too: a reset during a VRAM or efficiency search never blames the
   offsets it left alone); when nothing was changed, to both offsets. What the service cannot see: a hang the kernel
   sends no device event for, anything before the service started, and a value that crashed the card outside a session
   or before a restart of the service (the client's own records cover more: run records of the last 24 h, its markers) */
#define BS_CRASH_MAX 16
#define BS_CRASH_KEEP_MS (24LL * 3600 * 1000)
static struct { long long mono_ms; time_t wall; char pci[16]; unsigned vid, did, svid, sdid; int vo, sclk, own; char tok[BD_TOKEN_LEN + 1]; } crashes[BS_CRASH_MAX];
static int ncrash;

/* a reset of S's card while S had cur on it (slk held) */
static void crash_add(void)
{
    int dvo = S.cur.vo != S.start.vo, dsc = S.cur.sclk != S.start.sclk, any = dvo || dsc || S.cur.mclk != S.start.mclk || S.cur.cap_w != S.start.cap_w;
    /* 3.1.1 (review F3 of 3.1.0): an offset of 0 is factory and is never blamed (crash_hit never judges a start offset of
       0 either). Before, a reset while nothing was changed blamed both offsets as they were - also a 0: the record then
       said "+0 MHz", and for 24 h every positive core clock offset (or every undervolt, for a 0 mV record) counted as "as
       high / as deep as" it, so the automatic return put such start offsets back at 0 */
    int vo = (dvo || !any) && S.cur.vo != 0 ? S.cur.vo : BC_NONE, sclk = (dsc || !any) && S.cur.sclk != 0 ? S.cur.sclk : BC_NONE, i;
    long long now = mono_ms();
    char vt[200];
    vtext(&S.cur, vt, sizeof vt);
    if (vo == BC_NONE && sclk == BC_NONE) {
        if (dvo || dsc || !any)
            slog(4, "a GPU reset of the card at PCI %s during the tuning session of user id %u, while the card had %s: the offsets it could blame "
                    "are 0 (factory), so neither offset is blamed", S.pci, S.uid, vt);
        else
            slog(4, "a GPU reset of the card at PCI %s during the tuning session of user id %u, while the card had %s: only its memory clock or power "
                    "limit was changed, so neither offset is blamed (the memory clock is put back as it was)", S.pci, S.uid, vt);
        return;
    }
    for (i = 0; i < ncrash; i++) if (now - crashes[i].mono_ms > BS_CRASH_KEEP_MS) { crashes[i--] = crashes[--ncrash]; }
    if (ncrash == BS_CRASH_MAX) { memmove(&crashes[0], &crashes[1], (BS_CRASH_MAX - 1) * sizeof crashes[0]); ncrash--; }
    i = ncrash++;
    memset(&crashes[i], 0, sizeof crashes[i]);
    crashes[i].mono_ms = now;
    crashes[i].wall = time(NULL);
    snprintf(crashes[i].pci, sizeof crashes[i].pci, "%s", S.pci);
    crashes[i].vid = S.vid; crashes[i].did = S.did; crashes[i].svid = S.svid; crashes[i].sdid = S.sdid;
    crashes[i].vo = vo;
    crashes[i].sclk = sclk;
    snprintf(crashes[i].tok, sizeof crashes[i].tok, "%s", S.token);
    slog(4, "a GPU reset of the card at PCI %s during the tuning session of user id %u, while the card had %s: noted for 24 h - an automatic "
            "return never puts back a %s as %s as that", S.pci, S.uid, vt,
         vo != BC_NONE && sclk != BC_NONE ? "voltage offset or core clock offset" : vo != BC_NONE ? "voltage offset" : "core clock offset",
         vo != BC_NONE && sclk != BC_NONE ? "deep / high" : vo != BC_NONE ? "deep" : "high");
}

/* the card's reset events since the last look (slk held; S open, AMD): a GPU reset (recovered or wedged) of S's card counts
   against S.cur. Not "events-lost" (it names no card) and not "card-removed" */
static void crash_note(void)
{
    rw_event ev[RW_MAXEV];
    int n, i, hit = 0;
    double last = S.seen_boot_s;
    if (S.state == BS_NONE || S.start.nvidia) return;
    n = rw_events(ev, RW_MAXEV, S.pci, 0);
    for (i = 0; i < n; i++) {
        if (ev[i].boot_s <= S.seen_boot_s) continue;
        if (ev[i].boot_s > last) last = ev[i].boot_s;
        if (!strcmp(ev[i].pci, S.pci) && (!strcmp(ev[i].kind, "gpu-reset") || !strcmp(ev[i].kind, "gpu-wedged"))) hit = 1;
    }
    S.seen_boot_s = last;
    if (hit) crash_add();
}

/* would the automatic return put back a start offset that crashed s's card (as deep for the voltage offset, as high for the
   core clock offset; an offset of 0 - factory - is never replaced, and a noted 0 never blames anything: 3.1.1)? why: when and
   in which session. 1 = yes */
static int crash_hit(const bs_session *s, int vo, int v, char *why, size_t n)
{
    int i;
    long long now = mono_ms();
    if (v == BC_NONE || v == 0 || s->start.nvidia) return 0;
    for (i = ncrash - 1; i >= 0; i--) {
        int c = vo ? crashes[i].vo : crashes[i].sclk;
        struct tm tm;
        char hm[16] = "?";
        if (c == BC_NONE || c == 0 || now - crashes[i].mono_ms > BS_CRASH_KEEP_MS || strcmp(crashes[i].pci, s->pci) || crashes[i].vid != s->vid ||
            crashes[i].did != s->did || crashes[i].svid != s->svid || crashes[i].sdid != s->sdid) continue;
        if (vo ? v > c : v < c) continue;
        if (localtime_r(&crashes[i].wall, &tm)) strftime(hm, sizeof hm, "%H:%M:%S", &tm);
        snprintf(why, n, "the kernel reported a GPU reset of this card at %s while it had %+d %s, %s", hm, c, vo ? "mV" : "MHz",
                 !strcmp(crashes[i].tok, s->token) ? "in this session" : "in an earlier session");
        return 1;
    }
    return 0;
}

static void vjson(bd_buf *o, const char *key, const bs_values *v)
{
    bd_putf(o, ",\"%s\":{", key);
    bd_jint(o, "voltage_offset_mv", v->vo); bd_puts(o, ",");
    bd_jint(o, "sclk_offset_mhz", v->sclk); bd_puts(o, ",");
    bd_jint(o, "mclk_max_mhz", v->mclk); bd_puts(o, ",");
    bd_jint(o, "power_limit_w", v->cap_w);
    if (v->nvidia) {   /* (3.0) an NVIDIA card's own values; an AMD card's answer is as before */
        bd_puts(o, ",");
        bd_jint(o, "memory_offset_mhz", v->nvmem); bd_puts(o, ",");
        bd_jint(o, "core_lock_min_mhz", v->lmin); bd_puts(o, ",");
        bd_jint(o, "core_lock_max_mhz", v->lmax);
    }
    bd_puts(o, "}");
}

static void values_of(const bc_card *g, bs_values *v)
{
    if (!strcmp(g->vendor, "nvidia")) {   /* (3.0) NVML's values, and SRS's own record of its clock lock */
        v->vo = v->mclk = BC_NONE;
        v->sclk = g->nv_core_off;
        v->cap_w = g->cap_w;
        v->nvmem = g->nv_mem_off;
        v->lmin = g->nv_lock_min;
        v->lmax = g->nv_lock_max;
        v->nvidia = 1;
        v->cap_mw = g->cap_w != BC_NONE && g->cap_uw >= 0 && g->cap_uw / 1000000 == g->cap_w ? (int)(g->cap_uw / 1000) : BC_NONE;
        return;
    }
    v->vo = g->vo_mv; v->sclk = g->sclk_off_mhz; v->mclk = g->mclk_max_mhz; v->cap_w = g->cap_w;
    v->nvmem = v->lmin = v->lmax = v->cap_mw = BC_NONE;
    v->nvidia = 0;
}

/* ------------------------------------------------------------------ the state folder */
static void file_name(char *b, size_t n, const char *what, const char *pci)
{
    char p[20];
    size_t i;
    snprintf(p, sizeof p, "%s", pci ? pci : "");
    for (i = 0; p[i]; i++) if (!isxdigit((unsigned char)p[i])) p[i] = '_';
    snprintf(b, n, "%s/%s%s%s", C.dir, what, pci ? "-" : "", p);
}

/* written whole, then renamed over the old one (never half written), root's only */
static int put_file(const char *path, const char *body, size_t l)
{
    char tmp[320];
    int fd, dfd;
    if (!C.disk) return -1;
    snprintf(tmp, sizeof tmp, "%s.tmp.XXXXXX", path);
    if ((fd = mkostemp(tmp, O_CLOEXEC | O_NOFOLLOW)) < 0) return -1;
    if (fchmod(fd, 0600) || write(fd, body, l) != (ssize_t)l || fsync(fd)) { close(fd); unlink(tmp); return -1; }
    close(fd);
    if (rename(tmp, path)) { unlink(tmp); return -1; }
    if ((dfd = open(C.dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) { fsync(dfd); close(dfd); }
    return 0;
}

static void drop_file(const char *path)
{
    int dfd;
    if (!C.disk) return;
    if (unlink(path) && errno != ENOENT) slog(3, "cannot remove %s: %s", path, strerror(errno));
    if ((dfd = open(C.dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) { fsync(dfd); close(dfd); }
}

/* a record of this service's (key = value lines), checked like the settings file: a plain file, the owner's, nobody
   else may read or change it. 1 = read (buf), 0 = none, -1 = there but not to be trusted (why) */
static int get_file(const char *path, char *buf, size_t n, char *why, size_t wn)
{
    struct stat st;
    ssize_t r;
    size_t got = 0;
    int fd;
    if (!C.disk) return 0;
    if ((fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NOCTTY | O_NONBLOCK)) < 0) {
        if (errno == ENOENT) return 0;
        snprintf(why, wn, "%s cannot be read (%s)", path, strerror(errno));
        return -1;
    }
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || (long)st.st_uid != C.owner || (st.st_mode & 077)) {
        close(fd);
        snprintf(why, wn, "%s is not a plain file that only the service may read and write", path);
        return -1;
    }
    r = 0;
    while (got < n - 1 && ((r = read(fd, buf + got, n - 1 - got)) > 0 || (r < 0 && errno == EINTR))) if (r > 0) got += (size_t)r;
    close(fd);
    if (r < 0) { snprintf(why, wn, "%s cannot be read (%s)", path, strerror(errno)); return -1; }   /* (triage #34: never a cut-short record) */
    if (got >= n - 1) { snprintf(why, wn, "%s is too long", path); return -1; }
    buf[got] = 0;
    if (memchr(buf, 0, got)) { snprintf(why, wn, "%s holds a NUL byte", path); return -1; }
    return 1;
}

/* the state folder for the start-up profile (burnerd_boot.c, 3.0): the same rules as the session's own records */
const char *bs_boot_id(void) { return C.boot; }
int  bs_state_disk(void) { return C.disk && C.boot[0]; }
const char *bs_state_root(void) { return C.root; }
long bs_state_owner(void) { return C.owner; }
int  bs_state_put(const char *name, const char *body)
{
    char path[300];
    if (!bs_state_disk()) return -1;
    file_name(path, sizeof path, name, NULL);
    return put_file(path, body, strlen(body));
}
int  bs_state_get(const char *name, char *buf, size_t n, char *why, size_t wn)
{
    char path[300];
    file_name(path, sizeof path, name, NULL);
    return get_file(path, buf, n, why, wn);
}
void bs_state_drop(const char *name)
{
    char path[300];
    file_name(path, sizeof path, name, NULL);
    drop_file(path);
}
int  bs_state_rename(const char *from, const char *to)
{
    char a[300], b[300];
    int dfd;
    if (!C.disk) { errno = ENOENT; return -1; }
    file_name(a, sizeof a, from, NULL);
    file_name(b, sizeof b, to, NULL);
    if (rename(a, b)) return -1;
    if ((dfd = open(C.dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) { fsync(dfd); close(dfd); }
    return 0;
}
int  bs_state_mtime(const char *name, long long *sec)
{
    char path[300];
    struct stat st;
    if (!C.disk) return -1;
    file_name(path, sizeof path, name, NULL);
    if (lstat(path, &st)) return -1;
    *sec = (long long)st.st_mtime;
    return 0;
}

typedef struct {
    char boot[64], token[BD_TOKEN_LEN + 1], pci[16], card[16];
    unsigned uid;                   /* a user id (uid_t: up to 4294967294) */
    int have_uid;
    unsigned vid, did, svid, sdid;
    int have_ids;
    int returning;                  /* the session's record says: the automatic return had begun ("returning = 1") */
    long long hb_boot_ms;           /* heartbeat_boottime_ms: the last heartbeat, CLOCK_BOOTTIME */
    int have_hb;
    int override_lact, no_return;
    int mclk_up_only;               /* mclk_up_only = 1 (3.1.0; an older record has none) */
    int given_up;                   /* the session had been given up (its client gone) when this was written: its return was due */
    long long due_boot_ms;          /* due_since_boottime_ms: when its return first fell due (CLOCK_BOOTTIME), 0 = not yet */
    char pub[BS_PUB_LEN + 1];       /* id: its public id ("" = a record of an older service) */
    bs_values v;
} rec;

/* "1" -> 1 for the record's yes-lines; anything else refused */
static int yes_line(const char *val, int *out) { if (strcmp(val, "1")) return -1; *out = 1; return 0; }

/* the record's text -> r. 0 = every line known and well formed; -1 = not (why) */
static int rec_parse(char *buf, rec *r, char *why, size_t wn)
{
    char *line, *save = NULL;
    memset(r, 0, sizeof *r);
    r->v.vo = r->v.sclk = r->v.mclk = r->v.cap_w = r->v.nvmem = r->v.lmin = r->v.lmax = r->v.cap_mw = BC_NONE;
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char k[24], val[80], *e;
        long x;
        if (line[0] == '#' || !line[0]) continue;
        if (sscanf(line, "%23s = %79s", k, val) != 2) { snprintf(why, wn, "a line is not \"name = value\""); return -1; }
        if (!strcmp(k, "boot")) snprintf(r->boot, sizeof r->boot, "%s", val);
        else if (!strcmp(k, "returning") || !strcmp(k, "override_lact") || !strcmp(k, "no_return") || !strcmp(k, "given_up") ||
                 !strcmp(k, "mclk_up_only")) {
            if (yes_line(val, k[0] == 'r' ? &r->returning : k[0] == 'o' ? &r->override_lact : k[0] == 'g' ? &r->given_up :
                              k[0] == 'm' ? &r->mclk_up_only : &r->no_return)) {
                snprintf(why, wn, "the line %.23s is not 1", k);
                return -1;
            }
        } else if (!strcmp(k, "uid")) {   /* unsigned: a user id may be above 2^31 (and long is 32 bits on i686) */
            unsigned long long u;
            if (val[0] < '0' || val[0] > '9') { snprintf(why, wn, "the user id is not a whole number"); return -1; }
            errno = 0;
            u = strtoull(val, &e, 10);
            if (errno || *e || u >= 4294967295ULL) { snprintf(why, wn, "the user id is not valid"); return -1; }
            r->uid = (unsigned)u;
            r->have_uid = 1;
        } else if (!strcmp(k, "id")) {   /* (3.0 triple check; an older record has none) */
            if (strlen(val) != BS_PUB_LEN || strspn(val, "0123456789abcdef") != BS_PUB_LEN) { snprintf(why, wn, "the session's id is not valid"); return -1; }
            snprintf(r->pub, sizeof r->pub, "%s", val);
        } else if (!strcmp(k, "due_since_boottime_ms")) {
            long long b;
            if (val[0] < '0' || val[0] > '9') { snprintf(why, wn, "the time the return fell due is not a whole number"); return -1; }
            errno = 0;
            b = strtoll(val, &e, 10);
            if (errno || *e || b < 0) { snprintf(why, wn, "the time the return fell due is not valid"); return -1; }
            r->due_boot_ms = b;
        } else if (!strcmp(k, "heartbeat_boottime_ms")) {
            long long b;
            if (val[0] < '0' || val[0] > '9') { snprintf(why, wn, "the time of the last heartbeat is not a whole number"); return -1; }
            errno = 0;
            b = strtoll(val, &e, 10);
            if (errno || *e || b < 0) { snprintf(why, wn, "the time of the last heartbeat is not valid"); return -1; }
            r->hb_boot_ms = b;
            r->have_hb = 1;
        }
        else if (!strcmp(k, "token")) {
            if (strlen(val) != BD_TOKEN_LEN || strspn(val, "0123456789abcdef") != BD_TOKEN_LEN) { snprintf(why, wn, "the session name is not valid"); return -1; }
            snprintf(r->token, sizeof r->token, "%s", val);
        } else if (!strcmp(k, "pci")) {
            if (!bc_pci_ok(val)) { snprintf(why, wn, "the PCI address is not valid"); return -1; }
            snprintf(r->pci, sizeof r->pci, "%s", val);
        } else if (!strcmp(k, "card")) {
            if (strncmp(val, "card", 4) || strlen(val) > 9) { snprintf(why, wn, "the card name is not valid"); return -1; }
            snprintf(r->card, sizeof r->card, "%s", val);
        } else if (!strcmp(k, "ids")) {
            if (sscanf(val, "%4x:%4x:%4x:%4x", &r->vid, &r->did, &r->svid, &r->sdid) != 4) { snprintf(why, wn, "the card's ids are not valid"); return -1; }
            r->have_ids = 1;
        } else if (!strcmp(k, "power_limit_mw")) {   /* (RTM fix p1-F21, NVIDIA; an older record has none) */
            errno = 0;
            x = strtol(val, &e, 10);
            if (errno || *e || e == val || x < 1 || x > 99999000) { snprintf(why, wn, "the value of power_limit_mw is not valid"); return -1; }
            r->v.cap_mw = (int)x;
        } else {
            int *dst = !strcmp(k, "voltage_offset_mv") ? &r->v.vo : !strcmp(k, "sclk_offset_mhz") ? &r->v.sclk :
                       !strcmp(k, "mclk_max_mhz") ? &r->v.mclk : !strcmp(k, "power_limit_w") ? &r->v.cap_w :
                       !strcmp(k, "memory_offset_mhz") ? &r->v.nvmem : !strcmp(k, "core_lock_min_mhz") ? &r->v.lmin :
                       !strcmp(k, "core_lock_max_mhz") ? &r->v.lmax : (int *)-1;
            if (dst == (int *)-1) { snprintf(why, wn, "the line %.23s is not known", k); return -1; }
            errno = 0;
            x = strtol(val, &e, 10);
            if (errno || *e || e == val || x < -100000 || x > 100000) { snprintf(why, wn, "the value of %.23s is not a whole number", k); return -1; }
            *dst = (int)x;
        }
    }
    if (!r->boot[0] || !r->pci[0] || !r->have_ids) { snprintf(why, wn, "the boot, the card or its ids are missing"); return -1; }
    r->v.nvidia = r->vid == 0x10de;
    if (r->v.cap_mw != BC_NONE && (r->v.cap_w == BC_NONE || r->v.cap_mw / 1000 != r->v.cap_w)) r->v.cap_mw = BC_NONE;   /* (not one value: whole watts count) */
    if (!r->v.nvidia && (r->v.nvmem != BC_NONE || r->v.lmin != BC_NONE || r->v.lmax != BC_NONE || r->v.cap_mw != BC_NONE)) { snprintf(why, wn, "NVIDIA values for a card that is not NVIDIA's"); return -1; }
    if ((r->v.lmin == BC_NONE) != (r->v.lmax == BC_NONE) || (r->v.lmin != BC_NONE && (r->v.lmin < 1 || r->v.lmax < r->v.lmin))) {
        snprintf(why, wn, "the clock lock is not valid");
        return -1;
    }
    return 0;
}

static size_t rec_text(char *b, size_t n, const char *head, const char *token, unsigned uid, const char *pci, const char *card,
                       unsigned vid, unsigned did, unsigned svid, unsigned sdid, const bs_values *v)
{
    size_t l = (size_t)snprintf(b, n, "# %s\n# Written by srs-burnerd; root's only. A new boot makes it stale. See man 8 srs-burnerd.\nboot = %s\n", head, C.boot);
#define ADD(...) do { if (l < n) l += (size_t)snprintf(b + l, n - l, __VA_ARGS__); } while (0)
    if (token) ADD("token = %s\nuid = %u\n", token, uid);
    ADD("pci = %s\n", pci);
    if (card && card[0]) ADD("card = %s\n", card);
    ADD("ids = %04x:%04x:%04x:%04x\n", vid & 0xffff, did & 0xffff, svid & 0xffff, sdid & 0xffff);
    if (v->vo != BC_NONE) ADD("voltage_offset_mv = %d\n", v->vo);
    if (v->sclk != BC_NONE) ADD("sclk_offset_mhz = %d\n", v->sclk);
    if (v->mclk != BC_NONE) ADD("mclk_max_mhz = %d\n", v->mclk);
    if (v->cap_w != BC_NONE) ADD("power_limit_w = %d\n", v->cap_w);
    if (v->cap_w != BC_NONE && v->cap_mw != BC_NONE) ADD("power_limit_mw = %d\n", v->cap_mw);
    if (v->nvmem != BC_NONE) ADD("memory_offset_mhz = %d\n", v->nvmem);
    if (v->lmin != BC_NONE) ADD("core_lock_min_mhz = %d\ncore_lock_max_mhz = %d\n", v->lmin, v->lmax);
#undef ADD
    return l;
}

/* the session's record (slk held). returning = 1: written (and synced) right BEFORE the automatic return writes anything
   (bd_write calls back once every check passed), so a service that dies during the return (a write that hangs, the
   watchdog) does not try it again after its restart: one attempt (bs_load). 0 = written, or nothing is kept on disk
   (then a restart forgets the session: it cannot write twice either); -1 = it could not be written (logged) */
static int session_save(int returning)
{
    char path[300], body[1400];
    size_t l;
    if (!C.disk || !C.boot[0]) return 0;
    file_name(path, sizeof path, "session", NULL);
    l = rec_text(body, sizeof body, "srs-burnerd tuning session: what the driver's table showed when the session began (its automatic return)",
                 S.token, S.uid, S.pci, S.card, S.vid, S.did, S.svid, S.sdid, &S.start);
#define ADD(...) do { if (l < sizeof body) l += (size_t)snprintf(body + l, sizeof body - l, __VA_ARGS__); } while (0)
    ADD("heartbeat_boottime_ms = %lld\n", S.hb_boot_ms);
    if (S.pub[0]) ADD("id = %s\n", S.pub);
    /* 3.0 triple check: a session that was given up keeps that (and when its return first fell due) across a restart:
       it is not revived as open, and its bound of BS_GIVE_UP_MS does not start again */
    if (S.state != BS_ACTIVE) ADD("given_up = 1\n");
    if (S.state != BS_ACTIVE && S.due_since_boot_ms > 0) ADD("due_since_boottime_ms = %lld\n", S.due_since_boot_ms);
    if (S.override_lact) ADD("override_lact = 1\n");
    if (S.no_return) ADD("no_return = 1\n");
    if (S.mclk_up_only) ADD("mclk_up_only = 1\n");
    if (returning) ADD("returning = 1\n");
#undef ADD
    if (l >= sizeof body || put_file(path, body, l)) {
        slog(3, "the tuning session could not be written to %s (%s)%s", path, strerror(errno),
             returning ? ": the automatic return does not write without that note (a restart could write twice); it tries again later"
                       : ": a restart of the service would forget it");
        return -1;
    }
    S.saved_hb_boot_ms = S.hb_boot_ms;
    return 0;
}

/* a heartbeat (or a change naming the session) came (slk held): noted, and on disk at most every BS_HB_SAVE_MS */
static void heartbeat_now(void)
{
    S.last_hb_ms = mono_ms();
    S.hb_boot_ms = boot_ms();
    if (S.hb_boot_ms - S.saved_hb_boot_ms >= BS_HB_SAVE_MS) {
        S.saved_hb_boot_ms = S.hb_boot_ms;   /* tried now: a disk that refuses it is not tried (and logged) every 5 s */
        session_save(0);
    }
}

static void session_drop_file(void)
{
    char path[300];
    if (!C.disk) return;
    file_name(path, sizeof path, "session", NULL);
    drop_file(path);
}

/* ------------------------------------------------------------------ set-up */
void bs_configure(const bs_conf *c)
{
    char p[320], b[80];
    struct stat st;
    int fd;
    ssize_t r;
    snprintf(C.root, sizeof C.root, "%s", c->root ? c->root : "");
    snprintf(C.dir, sizeof C.dir, "%s", c->state_dir ? c->state_dir : "");
    C.owner = c->owner_uid;
    C.hb_ms = c->heartbeat_ms > 0 ? c->heartbeat_ms : BS_HEARTBEAT_TIMEOUT_MS;
    C.quiet_ms = c->quiet_ms > 0 ? c->quiet_ms : RW_QUIET_MS;
    C.test = c->test_build;
    C.pause_ms = c->test_build ? c->test_return_pause_ms : 0;
    C.stale_ms = c->stale_ms > 0 ? c->stale_ms : BS_STALE_MS;
    C.giveup_ms = c->giveup_ms > 0 ? c->giveup_ms : BS_GIVE_UP_MS;
    C.gates = c->gates;
    C.boot[0] = 0;
    snprintf(p, sizeof p, "%s/proc/sys/kernel/random/boot_id", C.root);
    if ((fd = open(p, O_RDONLY | O_CLOEXEC)) >= 0) {
        if ((r = read(fd, b, sizeof b - 1)) > 0) {
            b[r] = 0;
            b[strcspn(b, " \r\n")] = 0;
            if (strlen(b) >= 8 && strlen(b) < sizeof C.boot && strspn(b, "0123456789abcdef-") == strlen(b)) snprintf(C.boot, sizeof C.boot, "%s", b);
        }
        close(fd);
    }
    C.disk = 0;
    if (C.dir[0]) {
        if (lstat(C.dir, &st) || !S_ISDIR(st.st_mode) || (long)st.st_uid != C.owner || (st.st_mode & 077))
            slog(3, "the state folder %s is missing or not root's alone (mode 0700): tuning sessions and \"how it was\" are kept in memory only",
                 C.dir);
        else C.disk = 1;
    }
    if (!C.boot[0] && C.dir[0]) slog(3, "the boot's id cannot be read: tuning sessions and \"how it was\" are kept in memory only");
    svc_start_ms = mono_ms();
}

void bs_load(void)
{
    char path[300], buf[4096], why[300];
    rec r;
    int g;
    file_name(path, sizeof path, "session", NULL);
    g = get_file(path, buf, sizeof buf, why, sizeof why);
    if (!g) return;
    if (g < 0 || rec_parse(buf, &r, why, sizeof why) || !r.token[0] || !r.have_uid) {
        slog(3, "the tuning session record %s cannot be used (%s); it is removed. If a session was open, its start values are NOT put back "
                "automatically: check the card (burner status)", path, g < 0 ? why : why[0] ? why : "no session name or user");
        drop_file(path);
        return;
    }
    if (!C.boot[0] || strcmp(r.boot, C.boot)) {
        slog(5, "a tuning session record of an earlier boot was dropped: the PC has restarted since, so the card started at its factory "
                "or LACT values");
        drop_file(path);
        return;
    }
    if (!r.returning && r.given_up) {
        /* 3.0 triple check: a session that had been given up (its client gone) when the service stopped: its return was
           already due, so it is NOT revived as open, and its bound runs on from when the return first fell due (or, before
           that, from its last heartbeat): within the bound, the return is made after the quiet wait; past it, it is given up */
        long long now_b = boot_ms(), from = r.due_boot_ms ? r.due_boot_ms : r.hb_boot_ms;
        char st[200], du[24];
        vtext(&r.v, st, sizeof st);
        if (!r.have_hb || now_b < from || now_b - from >= C.giveup_ms) {
            pthread_mutex_lock(&slk);
            memset(&last, 0, sizeof last);
            last.have = 1;
            snprintf(last.pci, sizeof last.pci, "%s", r.pci);
            snprintf(last.token, sizeof last.token, "%s", r.token);
            snprintf(last.pub, sizeof last.pub, "%s", r.pub);
            snprintf(last.msg, sizeof last.msg, "the start values (%s) were NOT put back: the session had been given up, and its return waited "
                     "longer than %s (srs-burnerd was stopped meanwhile). It does not try any more; check the card", st, dur(C.giveup_ms, du, sizeof du));
            last.mono_ms = mono_ms();
            pthread_mutex_unlock(&slk);
            slog(3, "TUNING SESSION OF USER ID %u ON THE CARD AT PCI %s: it had been given up, and its return waited longer than %s (srs-burnerd "
                    "was stopped meanwhile). The start values (%s) are NOT put back automatically. Check the card (burner status)", r.uid, r.pci,
                 dur(C.giveup_ms, du, sizeof du), st);
            drop_file(path);
            return;
        }
        pthread_mutex_lock(&slk);
        memset(&S, 0, sizeof S);
        S.state = BS_RETURN_DUE;
        snprintf(S.token, sizeof S.token, "%s", r.token);
        snprintf(S.pub, sizeof S.pub, "%s", r.pub);
        S.uid = r.uid;
        snprintf(S.pci, sizeof S.pci, "%s", r.pci);
        snprintf(S.card, sizeof S.card, "%s", r.card);
        S.vid = r.vid; S.did = r.did; S.svid = r.svid; S.sdid = r.sdid;
        S.start = r.v;
        S.cur = S.prev = r.v;   /* (3.1.0: what the session had on the card before the restart is not known - nor its resets) */
        S.seen_boot_s = boot_ms() / 1000.0;
        S.override_lact = r.override_lact;
        S.no_return = r.no_return;
        S.mclk_up_only = r.mclk_up_only;
        if (S.no_return) snprintf(S.no_return_why, sizeof S.no_return_why, "begun without an automatic return (the user confirmed it)");
        S.begun_ms = S.last_hb_ms = S.gone_ms = S.next_try_ms = mono_ms();
        S.hb_boot_ms = S.saved_hb_boot_ms = r.hb_boot_ms;
        S.due_since_boot_ms = from;
        S.due_since_ms = mono_ms() - (now_b - from);
        if (!S.due_since_ms) S.due_since_ms = 1;
        snprintf(S.why_return, sizeof S.why_return, "its client had stopped answering before srs-burnerd restarted");
        pthread_mutex_unlock(&slk);
        slog(4, "a tuning session of user id %u on the card at PCI %s had been given up when srs-burnerd stopped: its start values are put back "
                "after the quiet wait (it gives up %s after its return first fell due)", r.uid, r.pci, dur(C.giveup_ms, du, sizeof du));
        return;
    }
    if (!r.returning && (!r.have_hb || boot_ms() - r.hb_boot_ms > C.stale_ms || boot_ms() < r.hb_boot_ms)) {
        /* the service was stopped (systemctl stop, a crash it did not come back from) and starts again much later: its
           client is long gone and the card may have been changed since by anybody. Putting values back now, without
           anybody watching, is not what the session promised: dropped, said loudly */
        char st[200];
        vtext(&r.v, st, sizeof st);
        char du[24];
        slog(3, "TUNING SESSION OF USER ID %u ON THE CARD AT PCI %s: its record is %s, so srs-burnerd was stopped for longer than %s "
                "while it was open. It is dropped: the start values (%s) are NOT put back automatically. Check the card (burner status)",
             r.uid, r.pci, r.have_hb ? "older than that" : "without the time of its last heartbeat", dur(C.stale_ms, du, sizeof du), st);
        drop_file(path);
        return;
    }
    if (r.returning) {   /* the service stopped DURING the automatic return: one attempt only, never a second one */
        char st[200];
        vtext(&r.v, st, sizeof st);
        pthread_mutex_lock(&slk);
        memset(&last, 0, sizeof last);
        last.have = 1;
        last.ok = 0;
        snprintf(last.pci, sizeof last.pci, "%s", r.pci);
        snprintf(last.token, sizeof last.token, "%s", r.token);
        snprintf(last.pub, sizeof last.pub, "%s", r.pub);
        snprintf(last.msg, sizeof last.msg, "the start values (%s) were NOT put back for sure: srs-burnerd stopped while it was putting them back "
                 "(a write that hung, or a restart). It does not try again; check the card", st);
        last.mono_ms = mono_ms();
        pthread_mutex_unlock(&slk);
        slog(3, "TUNING SESSION OF USER ID %u ON THE CARD AT PCI %s: srs-burnerd stopped while it was putting the start values (%s) back; "
                "it does not try again. Check the card (burner status)", r.uid, r.pci, st);
        drop_file(path);
        return;
    }
    pthread_mutex_lock(&slk);
    memset(&S, 0, sizeof S);
    S.state = BS_ACTIVE;
    snprintf(S.token, sizeof S.token, "%s", r.token);
    snprintf(S.pub, sizeof S.pub, "%s", r.pub);
    S.uid = r.uid;
    snprintf(S.pci, sizeof S.pci, "%s", r.pci);
    snprintf(S.card, sizeof S.card, "%s", r.card);
    S.vid = r.vid; S.did = r.did; S.svid = r.svid; S.sdid = r.sdid;
    S.start = r.v;
    S.cur = S.prev = r.v;   /* (3.1.0: what the session had on the card before the restart is not known - nor its resets) */
    S.seen_boot_s = boot_ms() / 1000.0;
    S.override_lact = r.override_lact;
    S.no_return = r.no_return;
    S.mclk_up_only = r.mclk_up_only;
    if (S.no_return) snprintf(S.no_return_why, sizeof S.no_return_why, "begun without an automatic return (the user confirmed it)");
    S.begun_ms = S.last_hb_ms = mono_ms();
    S.hb_boot_ms = S.saved_hb_boot_ms = r.hb_boot_ms;   /* not refreshed here: only a heartbeat of its client moves it */
    pthread_mutex_unlock(&slk);
    slog(4, "a tuning session of user id %u on the card at PCI %s was open when srs-burnerd stopped. It goes on: if its client does not "
            "answer within %d s, the start values are put back after the quiet wait", r.uid, r.pci, C.hb_ms / 1000);
}

void bs_forget_all(void)
{
    pthread_mutex_lock(&slk);
    memset(&S, 0, sizeof S);
    memset(&last, 0, sizeof last);
    memset(starts, 0, sizeof starts);
    pthread_mutex_unlock(&slk);
}

/* ------------------------------------------------------------------ "how it was" */
static int start_find(const bc_card *g)   /* (slk held) the slot of this card's record, loaded from disk if needed; -1 = none */
{
    int i, k = -1;
    for (i = 0; i < BC_MAXGPU; i++)
        if (starts[i].used && !strcmp(starts[i].pci, g->pci)) {
            if (starts[i].vid == g->vendor_id && starts[i].did == g->device_id && starts[i].svid == g->sub_vendor && starts[i].sdid == g->sub_device) return i;
            starts[i].used = 0;   /* another card at that address: not "how it was" for this one */
        }
    if (C.disk && C.boot[0]) {
        char path[300], buf[2048], why[300];
        rec r;
        int gr;
        file_name(path, sizeof path, "start", g->pci);
        if ((gr = get_file(path, buf, sizeof buf, why, sizeof why)) > 0 && !rec_parse(buf, &r, why, sizeof why) && !strcmp(r.boot, C.boot) &&
            !strcmp(r.pci, g->pci) && r.vid == g->vendor_id && r.did == g->device_id && r.svid == g->sub_vendor && r.sdid == g->sub_device) {
            for (i = 0; i < BC_MAXGPU; i++) if (!starts[i].used) { k = i; break; }
            if (k < 0) return -1;
            starts[k].used = 1;
            snprintf(starts[k].pci, sizeof starts[k].pci, "%s", g->pci);
            starts[k].vid = r.vid; starts[k].did = r.did; starts[k].svid = r.svid; starts[k].sdid = r.sdid;
            starts[k].v = r.v;
            return k;
        }
        if (gr != 0) drop_file(path);   /* of another boot or card, or not to be trusted: stale */
    }
    return -1;
}

int bs_note_start(const bc_card *g)
{
    int i, k = -1;
    char path[300], body[1200];
    size_t l;
    pthread_mutex_lock(&slk);
    if (start_find(g) >= 0) { pthread_mutex_unlock(&slk); return 0; }
    for (i = 0; i < BC_MAXGPU; i++) if (!starts[i].used) { k = i; break; }
    if (k < 0) k = 0;
    memset(&starts[k], 0, sizeof starts[k]);
    starts[k].used = 1;
    snprintf(starts[k].pci, sizeof starts[k].pci, "%s", g->pci);
    starts[k].vid = g->vendor_id; starts[k].did = g->device_id; starts[k].svid = g->sub_vendor; starts[k].sdid = g->sub_device;
    values_of(g, &starts[k].v);
    if (C.disk && C.boot[0]) {
        file_name(path, sizeof path, "start", g->pci);
        l = rec_text(body, sizeof body, "srs-burnerd: the card's values right before SRS's first change since the PC started (\"Go back to how it was\")",
                     NULL, 0, g->pci, g->card, g->vendor_id, g->device_id, g->sub_vendor, g->sub_device, &starts[k].v);
        if (l >= sizeof body || put_file(path, body, l)) slog(3, "\"how it was\" for the card at PCI %s could not be written to %s: a restart of "
                                                              "the service would forget it", g->pci, path);
    }
    pthread_mutex_unlock(&slk);
    return 1;
}

int bs_nv_start(const bc_card *g, int *core, int *mem, int *power, int *lmin, int *lmax)
{
    int k, r = 0;
    pthread_mutex_lock(&slk);
    if ((k = start_find(g)) >= 0 && starts[k].v.nvidia) {
        *core = starts[k].v.sclk; *mem = starts[k].v.nvmem; *power = starts[k].v.cap_w; *lmin = starts[k].v.lmin; *lmax = starts[k].v.lmax;
        r = 1;
    }
    pthread_mutex_unlock(&slk);
    return r;
}

void bs_forget_start(const bc_card *g)
{
    int i;
    char path[300];
    pthread_mutex_lock(&slk);
    for (i = 0; i < BC_MAXGPU; i++) if (starts[i].used && !strcmp(starts[i].pci, g->pci)) starts[i].used = 0;
    file_name(path, sizeof path, "start", g->pci);
    drop_file(path);
    pthread_mutex_unlock(&slk);
}

/* the return falls due now (slk held): noted once, on both clocks, and kept on disk with the session (3.0 triple check:
   a restart does not start its bound again) */
static void due_now(long long now)
{
    if (S.due_since_ms) return;
    S.due_since_ms = now ? now : 1;
    S.due_since_boot_ms = boot_ms();
    session_save(0);
}

/* ------------------------------------------------------------------ the gate for changes */

/* when the return is due next (monotonic ms; slk held) */
static long long due_at(long long now)
{
    long long due = S.state == BS_ORPHANED ? S.gone_ms + C.quiet_ms : S.state == BS_RETURN_DUE && S.next_try_ms > now ? S.next_try_ms : now;
    long long q = rw_quiet_left_ms(S.pci);
    if (svc_start_ms + C.quiet_ms > due) due = svc_start_ms + C.quiet_ms;
    if (now + q > due) due = now + q;
    return due;
}

static void returning_words(char *msg, size_t n)   /* (slk held) */
{
    long long now = mono_ms(), due = due_at(now);
    char du[24];
    if (S.state == BS_RETURNING) snprintf(msg, n, "the GPU service is putting the start values of the tuning session on the card at PCI %s back now (%s)", S.pci, S.why_return);
    else if (S.tries)
        snprintf(msg, n, "the tuning session on the card at PCI %s is being given up (%s), but its start values could not be put back yet: %s. "
                         "Nothing was written; the GPU service tries again after the next quiet wait (in about %lld s), for at most %s "
                         "more. Nothing else is written to that card until then", S.pci, S.why_return, S.wait_why, left_s(due - now),
                 dur(S.due_since_ms + C.giveup_ms - now, du, sizeof du));
    else snprintf(msg, n, "the tuning session on the card at PCI %s is being given up (%s): the GPU service puts its start values back after the quiet "
                          "wait, in about %lld s (later if it cannot write then: while LACT runs, the card sleeps or the GPU was just reset, "
                          "for at most %s). Nothing else is written to that card until then", S.pci, S.why_return, left_s(due - now),
                 dur(C.giveup_ms, du, sizeof du));
}

int bs_write_gate(const bd_ctx *ctx, const bd_request *rq, const char **code, char *msg, size_t n)
{
    int rc = 0;
    if (ctx->internal) return 0;
    pthread_mutex_lock(&slk);
    if (S.state == BS_NONE) {
        if (rq->has_session) {
            *code = "no-session";
            if (last.have && !strcmp(last.token, rq->session)) snprintf(msg, n, "this tuning session has ended: %s. Nothing was changed; begin a new session", last.msg);
            else snprintf(msg, n, "this request names a tuning session that is not open (it ended, or the service has restarted on another boot). "
                                   "Nothing was changed; begin a new session");
            rc = -1;
        }
    } else if (rq->has_session && !strcmp(rq->session, S.token)) {
        if (ctx->uid != S.uid && ctx->uid != 0) { *code = "not-yours"; snprintf(msg, n, "this tuning session belongs to another user"); rc = -1; }
        else if (S.state != BS_ACTIVE) { *code = "session-returning"; returning_words(msg, n); rc = -1; }
        else if (strcmp(rq->pci, S.pci)) { *code = "wrong-card"; snprintf(msg, n, "this tuning session is for the card at PCI %s, not %s", S.pci, rq->pci); rc = -1; }
        else if (rq->vendor_id != S.vid || rq->device_id != S.did || rq->sub_vendor != S.svid || rq->sub_device != S.sdid) {
            /* (triage #4: another card model at the same address since the session began - its start values are not this card's) */
            *code = "wrong-card";
            snprintf(msg, n, "the card at PCI %s is not the card this tuning session began on (its ids differ); nothing was changed. End the session "
                     "and begin a new one", S.pci);
            rc = -1;
        }
        /* 3.1.0 (the owner's hands-on test, 2026-12-01): a session begun "memory clock up only" (Find best VRAM speed) never
           lowers the memory clock - a search's first write of 1259 MHz on a card at 1375 MHz froze the PC. Nothing below the
           session's start, and no "back to factory settings" (which can lower it too); the session's own return (internal)
           puts the start back exactly and is not gated here */
        else if (S.mclk_up_only && rq->want.has_mclk && (S.start.mclk == BC_NONE || rq->want.mclk_max_mhz < S.start.mclk)) {
            *code = "below-start";
            if (S.start.mclk == BC_NONE)
                snprintf(msg, n, "this tuning session only raises the memory clock, and its start value is not known; nothing was changed");
            else
                snprintf(msg, n, "this tuning session only raises the memory clock: %d MHz is below its start, %d MHz (changing the memory clock "
                         "can freeze the PC on some cards, and lowering it is never part of a search). Nothing was changed",
                         rq->want.mclk_max_mhz, S.start.mclk);
            rc = -1;
        } else if (S.mclk_up_only && rq->method == BDM_RESET_DEFAULTS) {
            *code = "below-start";
            snprintf(msg, n, "this tuning session only raises the memory clock: going back to factory settings could lower it below its start "
                     "(%d MHz). Nothing was changed; end the session with its start values instead", S.start.mclk);
            rc = -1;
        }
        else {
            heartbeat_now();   /* a change that names the session counts as its heartbeat */
            /* 3.1.0: a reset since the last change counts against what the card had then; from now on the change's values
               (a reset DURING the change counts against them; bs_write_seen takes them back when nothing reached the driver) */
            crash_note();
            S.prev = S.cur;
            if (rq->method == BDM_RESET_DEFAULTS) {
                if (S.cur.vo != BC_NONE) S.cur.vo = 0;
                if (S.cur.sclk != BC_NONE) S.cur.sclk = 0;
            } else {
                if (rq->want.has_vo) S.cur.vo = rq->want.vo_mv;
                if (rq->want.has_sclk) S.cur.sclk = rq->want.sclk_off_mhz;
                if (rq->want.has_mclk) S.cur.mclk = rq->want.mclk_max_mhz;
                if (rq->want.has_power) S.cur.cap_w = rq->want.power_w;
            }
        }
    } else if (rq->has_session || !strcmp(rq->pci, S.pci)) {
        if (S.state != BS_ACTIVE && !strcmp(rq->pci, S.pci)) { *code = "session-returning"; returning_words(msg, n); }
        else {
            *code = "session-active";
            snprintf(msg, n, "another tuning session is open on the card at PCI %s (user id %u, %lld s old): only the program that holds it (SRS's "
                             "window or a search) may change that card now. Close that window, or wait until its session ends", S.pci, S.uid,
                     (mono_ms() - S.begun_ms) / 1000);
        }
        rc = -1;
    }
    pthread_mutex_unlock(&slk);
    return rc;
}

/* a change that named the open session has ended (bd_write, at its end): it counts as a heartbeat again (3.0 triple check:
   a write that took long - it waits up to 30 s for another change - does not leave its own session without one) */
void bs_write_seen(const bd_ctx *ctx, const bd_request *rq)
{
    if (ctx->internal || !rq->has_session) return;
    pthread_mutex_lock(&slk);
    if (S.state == BS_ACTIVE && !strcmp(rq->session, S.token) && (ctx->uid == S.uid || ctx->uid == 0) && !strcmp(rq->pci, S.pci)) {
        heartbeat_now();
        if (!ctx->writes_reached) S.cur = S.prev;   /* (3.1.0: nothing of it reached the driver: the card has what it had) */
    }
    pthread_mutex_unlock(&slk);
}

/* ------------------------------------------------------------------ the return */
/* the fields of one of this service's own answers (bd_write's): ok, code, error (JSON escapes undone) */
static void ans_fields(const char *a, int *ok, char *code, size_t cn, char *msg, size_t mn)
{
    const char *keys[2] = { "\"error\":\"", "\"code\":\"" };
    char *outs[2] = { msg, code };
    size_t lens[2] = { mn, cn };
    int k;
    *ok = a && !strncmp(a, "{\"ok\":true", 10);
    for (k = 0; k < 2; k++) {
        const char *p = a ? strstr(a, keys[k]) : NULL;
        size_t o = 0;
        if (lens[k]) outs[k][0] = 0;
        if (!p) continue;
        for (p += strlen(keys[k]); *p && *p != '"' && o + 1 < lens[k]; p++) {
            if (*p == '\\' && p[1]) {
                p++;
                if (*p == 'u') {   /* \u00XX: a control character the service escaped; shown as "?" */
                    int j;
                    for (j = 0; j < 4 && p[1]; j++) p++;
                    outs[k][o++] = '?';
                    continue;
                }
            }
            outs[k][o++] = *p;
        }
        outs[k][o] = 0;
    }
}

/* the reasons a return can be refused that pass by themselves, with nothing planned or written: such a refusal is not
   the return's one attempt; it waits for the next quiet wait and tries again (at most C.giveup_ms) */
static const char *passing(const char *code)   /* the code as a lasting string, or NULL = not a passing reason */
{
    static const char *const w[] = { "busy", "reset-wait", "asleep", "lact-running", "other-service", "no-agreement", "bad-limits",
                                     "state-unwritable", "fan-staged", "nvml-unavailable" };
    /* (3.0: fan-staged - the return first puts the card's own fan back, which waits for an awake card and a clean table.
       RTM review L39: nvml-unavailable - NVML failing in bd_write's own read of an NVIDIA card is refused before anything is
       written, and do_return already waits on the same state when its own read finds it; curve-shaped and wrong-card stay
       spent) */
    size_t i;
    for (i = 0; code && i < sizeof w / sizeof w[0]; i++) if (!strcmp(code, w[i])) return w[i];
    return NULL;
}

/* bd_write calls this right before the return's first write, after every check passed (slk NOT held there): the
   record says "returning = 1" from now on. Non-zero = it could not be noted: nothing is written */
static int mark_returning(void *arg)
{
    const char *token = arg;
    int rc = -1;
    pthread_mutex_lock(&slk);
    if (S.state == BS_RETURNING && !strcmp(S.token, token)) rc = session_save(1);
    pthread_mutex_unlock(&slk);
    if (!rc && C.test && C.pause_ms > 0) {   /* (the test build only: a moment between the note and the first write) */
        struct timespec ts = { C.pause_ms / 1000, (long)(C.pause_ms % 1000) * 1000000L };
        nanosleep(&ts, NULL);
    }
    return rc;
}

/* would the automatic return of start values v on card g pass the planner's checks now? Each value alone (as the
   return names only the values that differ), the two typed confirmations implied, "test anyway" only as the session
   has it. Values SRS cannot change on this card at all (no range, the older table) cannot differ by SRS's doing and
   are not counted. 0 = every value could be put back; -1 = not: why lists each, *code the first refusal's code */
static int return_check_nv(const bc_card *g, const bs_values *v, const bp_limits *L, int lact, int override, char *why, size_t n, const char **code)
{
    static const char *const what[4] = { "the memory clock offset", "the core clock offset", "the core clock lock", "the power limit" };
    size_t o = 0;
    int k, bad = 0;
    why[0] = 0;
    *code = NULL;
    for (k = 0; k < 4; k++) {
        bp_want w;
        bn_plan p;
        const char *c = NULL;
        char m[700];
        memset(&w, 0, sizeof w);
        if (k == 0) { if (v->nvmem == BC_NONE) continue; w.has_nvmem = 1; w.nvmem_off_mhz = v->nvmem; }
        else if (k == 1) { if (v->sclk == BC_NONE) continue; w.has_sclk = 1; w.sclk_off_mhz = v->sclk; }
        else if (k == 2) { if (v->lmin == BC_NONE) w.unlock = 1; else { w.has_lock = 1; w.lock_min_mhz = v->lmin; w.lock_max_mhz = v->lmax; } }
        else { if (v->cap_w == BC_NONE) continue; w.has_power = 1; w.power_w = v->cap_w; w.rewrite = 1; }
        w.past_suggested_cap = 1;
        w.override_lact = override;
        if (!bn_make(g, L, &w, lact, &p, &c, m, sizeof m)) continue;
        if (!strcmp(c, "no-range") || !strcmp(c, "not-supported")) continue;
        if (!*code) *code = c;
        bad = 1;
        if (!strcmp(c, "lact-running")) { snprintf(why, n, "%s", m); return -1; }   /* (the planner's words, as they are: owner F7) */
        if (o < n) o += (size_t)snprintf(why + o, n - o, "%s%s: %s", o ? "; " : "", what[k], m);
    }
    return bad ? -1 : 0;
}

static int return_check(const bc_card *g, const bs_values *v, const bp_limits *L, int lact, int override, char *why, size_t n, const char **code)
{
    static const char *const what[4] = { "the memory clock", "the core clock offset", "the voltage offset", "the power limit" };
    const int val[4] = { v->mclk, v->sclk, v->vo, v->cap_w };
    size_t o = 0;
    int k, bad = 0;
    if (v->nvidia) return return_check_nv(g, v, L, lact, override, why, n, code);
    why[0] = 0;
    *code = NULL;
    for (k = 0; k < 4; k++) {
        bp_want w;
        bp_plan p;
        const char *c = NULL;
        char m[700];
        if (val[k] == BC_NONE) continue;
        memset(&w, 0, sizeof w);
        if (k == 0) { w.has_mclk = 1; w.mclk_max_mhz = val[k]; }
        else if (k == 1) { w.has_sclk = 1; w.sclk_off_mhz = val[k]; }
        else if (k == 2) { w.has_vo = 1; w.vo_mv = val[k]; }
        else { w.has_power = 1; w.power_w = val[k]; w.rewrite = 1; }
        w.past_suggested_cap = w.above_factory_power = 1;
        w.override_lact = override;
        if (!bp_make(g, L, &w, lact, &p, &c, m, sizeof m)) continue;
        if (!strcmp(c, "no-range") || !strcmp(c, "not-supported")) continue;
        if (!*code) *code = c;
        bad = 1;
        if (!strcmp(c, "lact-running")) { snprintf(why, n, "%s", m); return -1; }   /* the same for every value (the planner's words say
                                                                                         "LACT is running ..." already: owner F7) */
        if (o < n) o += (size_t)snprintf(why + o, n - o, "%s%s: %s", o ? "; " : "", what[k], m);
    }
    return bad ? -1 : 0;
}

/* one try to put s's start values back on its card, as the service's own change through every check ("test anyway"
   only when the session was begun with it). 0 = done (or nothing to do); -1 = refused or failed: the one attempt is
   spent (*code_out); 1 = refused for a passing reason with nothing written (*code_out): tried again later. *unspent = 1
   when the writes had begun (the record says "returning = 1") but none reached the driver (a GPU reset or the card going
   to sleep in the moment between the checks and the first write; 3.0 triple check): the record must be written again
   without it before the attempt counts as not spent */
static int do_return(const bs_session *s, char *out, size_t on, const char **code_out, int *unspent)
{
    bc_card cards[BC_MAXGPU], *g = NULL;
    bd_request rq;
    bd_ctx ctx;
    bd_buf o = { 0 };
    bs_values now;
    char vt[200], st[200], code[32] = "", msg[1300], tok[BD_TOKEN_LEN + 1], pw_left[260] = "", repl[700] = "", w1[200], w2[200];
    int n, i, ok = 0, diff = 0, tvo = s->start.vo, tsclk = s->start.sclk;
    static const char *const left = " The card was left as it is";
    static const char *const fan_first = "the card's own automatic fan was put back first (\"r\" in its fan curve: a commit of the driver's "
                                         "table, which reached the card); then ";
    static const char *const fan_first_unknown = "the GPU service first wrote \"r\" in the card's fan curve (the card's own automatic fan: a "
                                                 "commit of the driver's whole table); the driver answered it with an error after it was "
                                                 "handed over, so it may or may not have reached the card (RTM fix F1 L3); then ";
    *code_out = NULL;
    *unspent = 0;
    /* RTM fix p1-F14 / p2-F9: a barrier. The session is RETURNING now (set under slk), so no new change passes
       bs_write_gate; one that passed it before holds the write lock until its last read-back. Waiting for that lock here
       means the card is read below only after such a change ended - else the return could find the start values,
       answer "nothing was written", and the change would then put its trial values on the card (bd_write takes the lock
       again itself: it is not held across) */
    if (bd_write_lock(5000)) {
        snprintf(out, on, "another change to the card is still in progress; nothing was written");
        *code_out = "busy";
        return 1;
    }
    bd_write_unlock();
    n = bc_cards(C.root, cards, BC_MAXGPU, 0);   /* never woken */
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, s->pci)) g = &cards[i];
    vtext(&s->start, st, sizeof st);
    /* 3.1.0 (the owner's hands-on test): an automatic return (its client gone) never puts back a start offset that crashed
       the card - as deep / as high as one the card had at a GPU reset the kernel reported during a session of the last 24 h
       (crash_add). It is put back at 0 (factory) instead; the other start values as they were (the memory clock too: a
       search never lowers it). The service knows no checked value of the client's. A return the client asked for puts the
       start values back exactly (the client has already avoided crashed values itself) */
    if (!s->asked) {
        int bv, bs;
        pthread_mutex_lock(&slk);
        bv = crash_hit(s, 1, s->start.vo, w1, sizeof w1);
        bs = crash_hit(s, 0, s->start.sclk, w2, sizeof w2);
        pthread_mutex_unlock(&slk);
        if (bv) tvo = 0;
        if (bs) tsclk = 0;
        if (bv || bs) {
            size_t l = 0;
            l += (size_t)snprintf(repl + l, sizeof repl - l, "; but NOT ");
            if (bv && l < sizeof repl) l += (size_t)snprintf(repl + l, sizeof repl - l, "the voltage offset %+d mV (%s)", s->start.vo, w1);
            if (bs && l < sizeof repl) l += (size_t)snprintf(repl + l, sizeof repl - l, "%sthe core clock offset %+d MHz (%s)", bv ? ", nor " : "", s->start.sclk, w2);
            if (l < sizeof repl)
                snprintf(repl + l, sizeof repl - l, ": SRS's GPU service put %s back instead, the other start values as they were (it knows no "
                         "value the client checked; set a safe one with Try a setting)", bv && bs ? "0 mV and 0 MHz (factory)" : bv ? "0 mV (factory)" : "0 MHz (factory)");
            slog(4, "tuning session of user id %u on the card at PCI %s: its automatic return does not put back a start value that crashed the card -%s",
                 s->uid, s->pci, repl + 5);
        }
    }
#define FAILR(c, ...) do { char _m[700]; snprintf(_m, sizeof _m, __VA_ARGS__); snprintf(out, on, "the start values (%s) were NOT put back: %s.%s", st, _m, left); \
                           *code_out = c; return -1; } while (0)
#define WAITR(c, ...) do { snprintf(out, on, __VA_ARGS__); *code_out = c; return 1; } while (0)
    if (!g) FAILR("no-card", "the card at PCI %s is not found any more", s->pci);
    if (g->vendor_id != s->vid || g->device_id != s->did || g->sub_vendor != s->svid || g->sub_device != s->sdid)
        FAILR("wrong-card", "the card at PCI %s is not the card the session began on", s->pci);
    if (g->asleep) WAITR("asleep", "the card is asleep (powered down by the kernel), and the GPU service does not wake a card to change it");
    if (s->start.nvidia) {   /* (3.0, NVIDIA) its values come through NVML; a moment without NVML is a passing reason */
        if (strcmp(g->vendor, "nvidia") || g->nv != 1) WAITR("nvml-unavailable", "the card cannot be read through NVML now (%s)", g->nv_why[0] ? g->nv_why : "not asked");
    } else if (strcmp(g->vendor, "amd") || g->od != BC_OD_OFFSETS) WAITR("table-unreadable", "the card's OverDrive table cannot be read now");
    values_of(g, &now);
    memset(&rq, 0, sizeof rq);
#define D(start, cur, has, field, what) do { if ((start) != BC_NONE) { \
        if ((cur) == BC_NONE) WAITR("read-back-now", "its %s cannot be read now", what); \
        if ((start) != (cur)) { rq.want.has = 1; rq.want.field = (start); diff = 1; } } } while (0)
    D(s->start.mclk, now.mclk, has_mclk, mclk_max_mhz, "memory clock");
    D(s->start.nvmem, now.nvmem, has_nvmem, nvmem_off_mhz, "memory clock offset");
    D(tsclk, now.sclk, has_sclk, sclk_off_mhz, "core clock offset");
    D(tvo, now.vo, has_vo, vo_mv, "voltage offset");
    D(s->start.cap_w, now.cap_w, has_power, power_w, "power limit");
#undef D
    /* RTM fix p1-F21 / p2-F12 (NVIDIA): the start power limit exactly, in milliwatts - 250.5 W set by nvidia-smi is put back
       as 250.5 W, never as 250 W called "put back" */
    if (s->start.nvidia && s->start.cap_mw != BC_NONE && now.cap_mw != BC_NONE && s->start.cap_mw != now.cap_mw) {
        rq.want.has_power = 1;
        rq.want.power_w = s->start.cap_w;
        diff = 1;
    }
    if (rq.want.has_power && s->start.nvidia && s->start.cap_mw != BC_NONE) rq.want.power_mw = s->start.cap_mw;
    /* RTM fix F1 L4 (the decision of 2026-11-28): the return is exempt from the power-limit-alone refusal (M30 / L46), as the
       service's own write-backs are - putting the start values back must always work */
    if (rq.want.has_power) rq.want.rewrite = 1;
    if (s->start.nvidia && (s->start.lmin != now.lmin || s->start.lmax != now.lmax)) {   /* the lock SRS set since: back as it was */
        if (s->start.lmin == BC_NONE) rq.want.unlock = 1;
        else { rq.want.has_lock = 1; rq.want.lock_min_mhz = s->start.lmin; rq.want.lock_max_mhz = s->start.lmax; }
        diff = 1;
    }
    /* 3.0 phase 11 triple check: on an NVIDIA card a start power limit that is above the card's factory limit NOW (the
       default NVML reports changed during the session) is left out - SRS never writes one there - and the rest is put back,
       as "Go back to how it was" by hand does; before, the whole return was refused and the card kept the session's values */
    if (s->start.nvidia && rq.want.has_power && (bn_above_factory(g, rq.want.power_w) ||
                                                 (rq.want.power_mw > 0 && g->nv_default_mw > 0 && rq.want.power_mw > g->nv_default_mw))) {
        rq.want.has_power = 0;
        snprintf(pw_left, sizeof pw_left, "; the power limit of %d W was left out: it is above this card's factory limit now (%d W), and SRS never sets "
                 "a power limit above factory on an NVIDIA card", s->start.cap_w, g->cap_default_w);
        diff = rq.want.has_sclk || rq.want.has_nvmem || rq.want.has_lock || rq.want.unlock;
    }
    if (!diff) { snprintf(out, on, "the card already had the start values (%s); nothing was written%s%s", st, pw_left, repl); return 0; }
    rq.method = BDM_APPLY_SETTINGS;
    snprintf(rq.pci, sizeof rq.pci, "%s", s->pci);
    rq.has_pci = 1;
    rq.vendor_id = s->vid; rq.device_id = s->did; rq.sub_vendor = s->svid; rq.sub_device = s->sdid;
    /* values the card had at the start: the two typed confirmations are implied (the service's own follow-up, design 7.z
       item 5); "test anyway" (override_lact) only when the session itself was begun with it (and root allows it:
       the planner checks that again) - nobody is there to confirm it now (design 7.v item 2) */
    rq.want.past_suggested_cap = rq.want.above_factory_power = 1;
    rq.want.override_lact = s->override_lact;
    memset(&ctx, 0, sizeof ctx);
    ctx.root = C.root;
    ctx.test_build = C.test;
    ctx.uid = 0;
    ctx.internal = 1;
    ctx.gates = C.gates;
    snprintf(tok, sizeof tok, "%s", s->token);
    ctx.before_writes = mark_returning;
    ctx.before_arg = tok;
    bd_write(&ctx, &rq, &o);
    ans_fields(o.b, &ok, code, sizeof code, msg, sizeof msg);
    bd_buf_free(&o);
    if (ctx.log[0]) slog(ok ? 5 : 3, "%s", ctx.log);
    vtext(&now, vt, sizeof vt);
    if (!ok && !ctx.writes_started && passing(code)) {   /* refused before anything was written, for a reason that passes */
        snprintf(out, on, "%s%s", ctx.fan_back == 2 ? fan_first_unknown : ctx.fan_back ? fan_first : "", msg);
        *code_out = passing(code);
        return 1;
    }
    /* 3.0 triple check: the writes had begun, but the first one never reached the driver - the kernel reported a GPU
       reset of this card, or the card went to sleep, in the moment between the checks and that write. Nothing changed
       on the card: a passing reason too (the record is written again without "returning = 1" first) */
    if (!ok && ctx.writes_started && !ctx.writes_reached && (ctx.unreached_err == ECANCELED || ctx.unreached_err == EHOSTDOWN)) {
        snprintf(out, on, "%s", msg);
        *code_out = ctx.unreached_err == ECANCELED ? "reset-wait" : "asleep";
        *unspent = 1;
        return 1;
    }
    if (!ok) {
        snprintf(out, on, "%sthe start values (%s) were NOT put back: the GPU service's own checks refused it, or it failed (%s): %s. Nothing more is "
                          "tried (the card read %s before the attempt)", ctx.fan_back == 2 ? fan_first_unknown : ctx.fan_back ? fan_first : "", st, code[0] ? code : "?", msg, vt);
        *code_out = code[0] ? (!strcmp(code, "lact-running") ? "lact-running" : !strcmp(code, "foreign-value") ? "foreign-value" : "return-failed") : "return-failed";
        return -1;
    }
    snprintf(out, on, "%sthe start values were put back: %s (the card read %s before)%s%s", ctx.fan_back == 2 ? fan_first_unknown : ctx.fan_back ? fan_first : "", st, vt, pw_left, repl);
    return 0;
#undef FAILR
#undef WAITR
}

/* a try was refused for a passing reason (nothing written; slk NOT held): the session waits for the next quiet wait and
   tries again - unless it has waited C.giveup_ms since the return first fell due: then the attempt is spent (FAILED,
   said loudly). 1 = it waits; 0 = given up (the caller finishes it with the text in out) */
static int wait_again(const bs_session *s, const char *code, const char *why, int unspend, char *out, size_t on)
{
    long long now = mono_ms();
    int same, waits = 0, saved = 1;
    char st[200], du[24];
    vtext(&s->start, st, sizeof st);
    pthread_mutex_lock(&slk);
    if (S.state == BS_RETURNING && !strcmp(S.token, s->token)) {
        due_now(now);
        if (now - S.due_since_ms < C.giveup_ms) {
            same = !strcmp(S.wait_code, code);
            S.state = BS_RETURN_DUE;
            /* the record again, without "returning = 1" (3.0 triple check: when the writes had begun but none reached the
               driver, the one attempt is not spent - only once the record says so; if it cannot, the attempt stays spent) */
            saved = !session_save(0) || !unspend;
            if (saved) {
            S.next_try_ms = now + C.quiet_ms;
            S.tries++;
            snprintf(S.wait_code, sizeof S.wait_code, "%s", code);
            snprintf(S.wait_why, sizeof S.wait_why, "%s", why);
            waits = 1;
            if (!same)   /* once per reason, not every quiet wait */
                slog(4, "tuning session of user id %u on the card at PCI %s: the start values (%s) cannot be put back now (%s: %s). Nothing was "
                        "written; srs-burnerd tries again after each quiet wait, for at most %s", S.uid, S.pci, st, code, why, dur(C.giveup_ms, du, sizeof du));
            } else S.state = BS_RETURNING;
        }
    }
    pthread_mutex_unlock(&slk);
    if (!waits && !saved)
        snprintf(out, on, "the start values (%s) were NOT put back: nothing reached the driver (%s), but the GPU service could not note in its "
                          "state folder that its one attempt is not spent, so it does not try again. The card was left as it is", st, why);
    else if (!waits) snprintf(out, on, "the start values (%s) were NOT put back: for %s the GPU service could not write them (last: %s). It "
                                       "does not try any more. The card was left as it is", st, dur(C.giveup_ms, du, sizeof du), why);
    return waits;
}

/* the return has ended: forget the session, keep its outcome (slk NOT held) */
static void finish(const bs_session *s, int ok, const char *text)
{
    pthread_mutex_lock(&slk);
    memset(&last, 0, sizeof last);
    last.have = 1;
    last.ok = ok;
    snprintf(last.pci, sizeof last.pci, "%s", s->pci);
    snprintf(last.token, sizeof last.token, "%s", s->token);
    snprintf(last.pub, sizeof last.pub, "%s", s->pub);
    snprintf(last.msg, sizeof last.msg, "%s (%s)", text, s->why_return);
    last.mono_ms = mono_ms();
    if (!strcmp(S.token, s->token)) { memset(&S, 0, sizeof S); session_drop_file(); }
    pthread_mutex_unlock(&slk);
    if (ok) slog(5, "tuning session of user id %u on the card at PCI %s: %s (%s)", s->uid, s->pci, text, s->why_return);
    else slog(3, "TUNING SESSION OF USER ID %u ON THE CARD AT PCI %s: %s (%s)", s->uid, s->pci, text, s->why_return);
}

static void *session_main(void *arg)
{
    (void)arg;
    while (!th_stop) {
        struct timespec nap = { 0, 100 * 1000000L };
        long long now = mono_ms();
        int due = 0, giveup = 0;
        bs_session copy;
        pthread_mutex_lock(&slk);
        if (S.state == BS_ACTIVE && now - S.last_hb_ms > C.hb_ms) {
            crash_note();   /* (3.1.0: a reset before the client went silent - often what took it down - counts; one after it does not) */
            S.state = BS_ORPHANED;
            S.gone_ms = now;
            snprintf(S.why_return, sizeof S.why_return, "its client sent no heartbeat for %d s", C.hb_ms / 1000);
            session_save(0);   /* given up: kept so on disk (3.0 triple check: a restart does not revive it as open) */
            slog(4, "the client of the tuning session on the card at PCI %s (user id %u) stopped answering (no heartbeat for %d s): the start "
                    "values are put back after the quiet wait", S.pci, S.uid, C.hb_ms / 1000);
        }
        if ((S.state == BS_ORPHANED && now >= S.gone_ms + C.quiet_ms) || (S.state == BS_RETURN_DUE && now >= S.next_try_ms)) {
            due = now >= svc_start_ms + C.quiet_ms && rw_quiet_left_ms(S.pci) <= 0;
            /* the bound of the return starts when it first falls due, also when it is only postponed (3.0 phase 6 review
               3: a card reset more often than every quiet wait would otherwise keep it waiting for ever) */
            due_now(now);
            if (!due && !S.postponed) {   /* once per postponement: postponed, nothing written */
                char du[24];
                S.postponed = 1;
                slog(4, "tuning session of user id %u on the card at PCI %s: its return is due but postponed - %s. Nothing is written "
                        "until there was quiet for %d s; it gives up after %s", S.uid, S.pci,
                     now < svc_start_ms + C.quiet_ms ? "srs-burnerd has just started"
                                                     : "the kernel keeps reporting GPU resets of this card (or lost device events)",
                     C.quiet_ms / 1000, dur(C.giveup_ms, du, sizeof du));
            }
            if (due) S.postponed = 0;   /* it is tried now: no longer postponed (3.0 triple check) */
            if (!due && now - S.due_since_ms >= C.giveup_ms) {   /* never quiet for the whole bound: given up, nothing written */
                giveup = 1;
                S.state = BS_RETURNING;
                copy = S;
            }
        }
        if (due) {   /* ("returning = 1" goes to disk only when the writes begin: mark_returning) */
            S.state = BS_RETURNING;
            copy = S;
        }
        pthread_mutex_unlock(&slk);
        if (giveup) {
            char st[200], du[24], text[700];
            vtext(&copy.start, st, sizeof st);
            snprintf(text, sizeof text, "the start values (%s) were NOT put back: for %s the GPU service never had the %d s of quiet it waits for "
                     "before it writes (the kernel kept reporting GPU resets of this card, or lost device events). Nothing was written; it does "
                     "not try any more. The card was left as it is", st, dur(C.giveup_ms, du, sizeof du), C.quiet_ms / 1000);
            finish(&copy, 0, text);
        }
        if (due) {
            char text[1500], fin[1800];
            const char *code;
            int unspent = 0, rc = do_return(&copy, text, sizeof text, &code, &unspent);
            if (rc != 1) finish(&copy, rc == 0, text);
            else if (!wait_again(&copy, code, text, unspent, fin, sizeof fin)) finish(&copy, 0, fin);
        }
        nanosleep(&nap, NULL);
    }
    return NULL;
}

int bs_start_thread(void)
{
    if (th_running) return 0;
    th_stop = 0;
    if (pthread_create(&th, NULL, session_main, NULL)) return -1;
    th_running = 1;
    return 0;
}

void bs_stop_thread(void)
{
    if (!th_running) return;
    th_stop = 1;
    pthread_join(th, NULL);
    th_running = 0;
}

/* ------------------------------------------------------------------ the three requests */
void bs_new_hex(char *t, size_t bytes, int *ok)   /* bytes random bytes as 2 * bytes hex digits (t holds them and a 0) */
{
    unsigned char r[BD_TOKEN_LEN / 2];
    size_t got = 0, i;
    *ok = 0;
    if (bytes > sizeof r) return;
    while (got < bytes) {
        ssize_t k = getrandom(r + got, bytes - got, 0);
        if (k < 0) { if (errno == EINTR) continue; return; }
        got += (size_t)k;
    }
    for (i = 0; i < bytes; i++) snprintf(t + 2 * i, 3, "%02x", r[i]);
    *ok = 1;
}
static void new_token(char *t, int *ok) { bs_new_hex(t, BD_TOKEN_LEN / 2, ok); }

static void a_begin(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_gates gt;
    bc_card cards[BC_MAXGPU], *g = NULL;
    bs_values sv;
    const char *code, *rcode;
    char msg[2600], st[200], rwhy[1200], du[24];
    int n, i, tok, lact, override, rc, kept;
    memset(&gt, 0, sizeof gt);
    bp_limits_default(&gt.limits);
    gt.limits_ok = 1;
    if (ctx->gates) ctx->gates(&gt);
    if (!bd_writes_allowed(&gt, &code, msg, sizeof msg)) { bd_error(o, code, msg); return; }
    if (bd_write_lock(5000)) { bd_error(o, "busy", "a change to a graphics card is still in progress; try again in a moment"); return; }
    pthread_mutex_lock(&slk);
    if (S.state != BS_NONE) {
        if (S.state == BS_ACTIVE) snprintf(msg, sizeof msg, "another tuning session is open on the card at PCI %s (user id %u%s): only one at a time. "
                                           "Close the other SRS window (or wait for its search), then try again", S.pci, S.uid, S.uid == ctx->uid ? ", this user" : "");
        else returning_words(msg, sizeof msg);
        bd_error(o, S.state == BS_ACTIVE ? "session-active" : "session-returning", msg);
        goto out;
    }
    n = bc_cards(ctx->root, cards, BC_MAXGPU, 0);
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, rq->pci)) g = &cards[i];
    if (!g) { snprintf(msg, sizeof msg, "no graphics card at PCI %s", rq->pci); bd_error(o, "no-card", msg); goto out; }
    if (g->vendor_id != rq->vendor_id || g->device_id != rq->device_id || g->sub_vendor != rq->sub_vendor || g->sub_device != rq->sub_device) {
        snprintf(msg, sizeof msg, "the card at PCI %s is not the one the request names; ask gpu_capabilities again", rq->pci);
        bd_error(o, "wrong-card", msg);
        goto out;
    }
    if (g->asleep) { bd_error(o, "asleep", "the card is asleep (powered down by the kernel); the GPU service does not wake a card for a session"); goto out; }
    if (!strcmp(g->vendor, "nvidia") && !strcmp(g->driver, "nvidia")) {   /* (3.0) an NVIDIA card: its values through NVML */
        if (g->nv != 1) {
            snprintf(msg, sizeof msg, "a tuning session needs the card's values, and NVML cannot give them: %s", g->nv_why[0] ? g->nv_why : "not asked");
            bd_error(o, "nvml-unavailable", msg);
            goto out;
        }
    } else if (strcmp(g->vendor, "amd") || strcmp(g->driver, "amdgpu") || g->od != BC_OD_OFFSETS) {
        bd_error(o, "not-supported", "a tuning session needs an AMD card whose OverDrive table SRS can read (RDNA 3 / RDNA 4, amdgpu), or an NVIDIA "
                                     "card NVML can read");
        goto out;
    }
    /* the dry run (design 7.v item 3, Fable review 2026-11-25): would the automatic return of these start values pass the
       planner's checks? A session that promises a return that cannot happen is not begun - unless the user typed that
       this session has no automatic return (accept_no_return). While LACT runs, a change needs "test anyway" anyway:
       the session is begun with it only when root allows it, and the return then uses it too (design 7.v item 2) */
    lact = bc_lact_running(ctx->root);
    override = lact && rq->want.override_lact && gt.limits.allow_lact_override;
    values_of(g, &sv);
    rc = return_check(g, &sv, &gt.limits, lact, override, rwhy, sizeof rwhy, &rcode);
    if (rc && rcode && !strcmp(rcode, "lact-running")) {
        snprintf(msg, sizeof msg, "no tuning session was begun: %s. A change of this card needs \"test anyway\" now, and so would its automatic "
                                  "return: begin the session with \"override_lact\": true%s", rwhy,
                 gt.limits.allow_lact_override ? "" : " (the administrator must allow that first: pkexec /usr/lib/srs/srs-burnerd --set-limit "
                                                      "allow-lact-override=1 --i-accept-the-risk)");
        bd_error(o, "lact-running", msg);
        goto out;
    }
    if (rc && !rq->accept_no_return) {
        vtext(&sv, st, sizeof st);
        snprintf(msg, sizeof msg, "no tuning session was begun (nothing was changed): if this window or program stopped answering, the GPU service "
                                  "could NOT put back what the driver's table shows now (%s), because its own checks would refuse it. To go on "
                                  "without an automatic return, the user must confirm it (typed): \"accept_no_return\": true. Why: %s", st, rwhy);
        bd_error(o, "no-auto-return", msg);
        goto out;
    }
    memset(&S, 0, sizeof S);
    new_token(S.token, &tok);
    if (tok) bs_new_hex(S.pub, BS_PUB_LEN / 2, &tok);   /* its public id (3.0 triple check) */
    if (!tok) { memset(&S, 0, sizeof S); bd_error(o, "busy", "the service could not make a session name (no random numbers); try again"); goto out; }
    S.state = BS_ACTIVE;
    S.uid = ctx->uid;
    snprintf(S.pci, sizeof S.pci, "%s", g->pci);
    snprintf(S.card, sizeof S.card, "%s", g->card);
    S.vid = g->vendor_id; S.did = g->device_id; S.svid = g->sub_vendor; S.sdid = g->sub_device;
    S.start = sv;
    S.cur = S.prev = sv;                  /* (3.1.0: crash_note) */
    S.seen_boot_s = boot_ms() / 1000.0;   /* (only resets from now on count against the session) */
    S.override_lact = override;
    S.mclk_up_only = rq->mclk_up_only;
    S.no_return = rc != 0;
    if (rc) snprintf(S.no_return_why, sizeof S.no_return_why, "%s", rwhy);
    S.begun_ms = S.last_hb_ms = mono_ms();
    S.hb_boot_ms = boot_ms();
    /* kept_on_disk: the record was really written (3.0 triple check: not only "a state folder exists") */
    kept = C.disk && C.boot[0] && !session_save(0);
    vtext(&S.start, st, sizeof st);
    bd_puts(o, "{\"ok\":true,\"result\":{\"session\":");
    bd_jstr(o, S.token);
    bd_puts(o, ",\"id\":");
    bd_jstr(o, S.pub);
    bd_puts(o, ",\"pci\":");
    bd_jstr(o, S.pci);
    bd_puts(o, ",\"card\":");
    bd_jstr(o, S.card);
    vjson(o, "start", &S.start);
    bd_putf(o, ",\"heartbeat_every_s\":%d,\"heartbeat_timeout_s\":%d,\"quiet_wait_s\":%d,\"lact_running\":%s,\"override_lact\":%s,"
               "\"memory_clock_up_only\":%s,\"kept_on_disk\":%s,\"auto_return\":%s,\"auto_return_why\":",
            BS_HEARTBEAT_EVERY_MS / 1000, C.hb_ms / 1000, C.quiet_ms / 1000, lact ? "true" : "false", override ? "true" : "false",
            S.mclk_up_only ? "true" : "false", kept ? "true" : "false", S.no_return ? "false" : "true");
    if (S.no_return) bd_jstr(o, S.no_return_why);
    else bd_puts(o, "null");
    bd_puts(o, ",\"note\":");
    if (S.no_return)
        snprintf(msg, sizeof msg, "while this session is open, only requests that name it may change this card. This session has NO automatic "
                                  "return (the user confirmed it): if its client stops answering, the GPU service tries to put back what the "
                                  "driver's table showed at the start (%s), but its checks refuse that now (%s)", st, S.no_return_why);
    else
        snprintf(msg, sizeof msg, "while this session is open, only requests that name it may change this card. If no heartbeat comes for %d s, the "
                                  "GPU service gives the session up and, after the quiet wait (%d s, and %d s after a GPU reset), puts back what the "
                                  "driver's table showed at the start (%s) - through all its checks%s. If it cannot write then (LACT runs, the card "
                                  "sleeps, a GPU reset), it tries again after each quiet wait, for at most %s",
                 C.hb_ms / 1000, C.quiet_ms / 1000, C.quiet_ms / 1000, st, override ? ", with \"test anyway\" as this session was begun with it"
                 : ", never while LACT runs", dur(C.giveup_ms, du, sizeof du));
    bd_jstr(o, msg);
    bd_puts(o, "}}\n");
    snprintf(ctx->log, sizeof ctx->log, "user %u: tuning session begun on %s (PCI %s)%s%s%s; start values (the driver's table): %s", ctx->uid, S.card, S.pci,
             override ? " with \"test anyway\" (LACT runs)" : "", S.no_return ? ", WITHOUT an automatic return (confirmed)" : "",
             S.mclk_up_only ? ", memory clock up only" : "", st);
out:
    pthread_mutex_unlock(&slk);
    bd_write_unlock();
}

/* the request's session is the open one, and the caller's (slk held). 0 = yes; else the refusal is in o */
static int mine(const bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    char msg[1700];
    if (S.state == BS_NONE || strcmp(rq->session, S.token)) {
        if (last.have && !strcmp(last.token, rq->session)) snprintf(msg, sizeof msg, "this tuning session has ended: %s", last.msg);
        else snprintf(msg, sizeof msg, "no tuning session of that name is open (it ended, or the PC has restarted since)");
        bd_error(o, "no-session", msg);
        return -1;
    }
    if (ctx->uid != S.uid && ctx->uid != 0) { bd_error(o, "not-yours", "this tuning session belongs to another user"); return -1; }
    if (S.state != BS_ACTIVE) { returning_words(msg, sizeof msg); bd_error(o, "session-returning", msg); return -1; }
    return 0;
}

static void a_heartbeat(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    pthread_mutex_lock(&slk);
    if (!mine(ctx, rq, o)) {
        heartbeat_now();
        bd_putf(o, "{\"ok\":true,\"result\":{\"state\":\"open\",\"pci\":");
        bd_jstr(o, S.pci);
        bd_putf(o, ",\"heartbeat_timeout_s\":%d}}\n", C.hb_ms / 1000);
    }
    pthread_mutex_unlock(&slk);
}

static void a_end(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bs_session copy;
    char text[1500];
    const char *code;
    long long now = mono_ms(), wait;
    int rc, unspent = 0;
    pthread_mutex_lock(&slk);
    if (mine(ctx, rq, o)) { pthread_mutex_unlock(&slk); return; }
    crash_note();   /* (3.1.0: kept for 24 h, for a later session whose client dies) */
    if (rq->restore == BD_RESTORE_KEEP) {
        char pci[16];
        snprintf(pci, sizeof pci, "%s", S.pci);
        memset(&S, 0, sizeof S);
        session_drop_file();
        pthread_mutex_unlock(&slk);
        bd_puts(o, "{\"ok\":true,\"result\":{\"restore\":\"keep\",\"pci\":");
        bd_jstr(o, pci);
        bd_puts(o, ",\"note\":\"the session has ended; the card keeps its values\"}}\n");
        snprintf(ctx->log, sizeof ctx->log, "user %u: tuning session on PCI %s ended by its client; the card keeps its values", ctx->uid, pci);
        return;
    }
    snprintf(S.why_return, sizeof S.why_return, "its client asked for the start values");
    S.asked = 1;
    wait = rw_quiet_left_ms(S.pci);
    if (svc_start_ms + C.quiet_ms - now > wait) wait = svc_start_ms + C.quiet_ms - now;
    if (wait > 0) {   /* a reset was reported a moment ago (or the service has just started): the return waits for quiet */
        char du[24];
        S.state = BS_RETURN_DUE;
        S.gone_ms = now;
        S.postponed = 1;
        due_now(now);   /* its bound starts now (3.0 phase 6 review 3), kept on disk (3.0 triple check) */
        slog(4, "tuning session of user id %u on the card at PCI %s: its client asked for the start values, but the return is postponed - %s. "
                "Nothing is written until there was quiet for %d s; it gives up after %s", S.uid, S.pci,
             svc_start_ms + C.quiet_ms > now ? "srs-burnerd has just started" : "the kernel reported a GPU reset of this card (or lost device events) a moment ago",
             C.quiet_ms / 1000, dur(C.giveup_ms, du, sizeof du));
        bd_puts(o, "{\"ok\":true,\"result\":{\"restore\":\"start\",\"pending\":true,\"pci\":");
        bd_jstr(o, S.pci);
        bd_putf(o, ",\"in_s\":%lld,\"note\":", left_s(wait));
        snprintf(text, sizeof text, "the kernel reported a GPU reset of this card or lost device events a moment ago (or the service has just started): "
                                    "the GPU service puts the start values back by itself after the quiet wait, in about %lld s. Ask status for the outcome",
                 left_s(wait));
        bd_jstr(o, text);
        bd_puts(o, "}}\n");
        pthread_mutex_unlock(&slk);
        return;
    }
    S.state = BS_RETURNING;   /* ("returning = 1" goes to disk only when the writes begin: mark_returning) */
    due_now(now);
    copy = S;
    pthread_mutex_unlock(&slk);
    rc = do_return(&copy, text, sizeof text, &code, &unspent);
    if (rc == 1) {   /* refused for a passing reason, nothing written: the service tries again after the quiet wait */
        char fin[1800], du[24];
        if (wait_again(&copy, code, text, unspent, fin, sizeof fin)) {
            bd_puts(o, "{\"ok\":true,\"result\":{\"restore\":\"start\",\"pending\":true,\"pci\":");
            bd_jstr(o, copy.pci);
            bd_putf(o, ",\"in_s\":%lld,\"note\":", left_s(C.quiet_ms));
            snprintf(fin, sizeof fin, "the start values cannot be put back right now (%s: %s); nothing was written. The GPU service tries again by "
                                      "itself after the quiet wait, for at most %s. Ask status for the outcome", code, text, dur(C.giveup_ms, du, sizeof du));
            bd_jstr(o, fin);
            bd_puts(o, "}}\n");
            return;
        }
        finish(&copy, 0, fin);
        bd_error(o, code ? code : "return-failed", fin);
        return;
    }
    finish(&copy, rc == 0, text);
    if (rc) { bd_error(o, code ? code : "return-failed", text); return; }
    bd_puts(o, "{\"ok\":true,\"result\":{\"restore\":\"start\",\"pending\":false,\"pci\":");
    bd_jstr(o, copy.pci);
    vjson(o, "start", &copy.start);
    bd_puts(o, ",\"note\":");
    bd_jstr(o, text);
    bd_puts(o, "}}\n");
}

void bs_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    if (rq->method == BDM_SESSION_BEGIN) a_begin(ctx, rq, o);
    else if (rq->method == BDM_SESSION_HEARTBEAT) a_heartbeat(ctx, rq, o);
    else a_end(ctx, rq, o);
}

/* ------------------------------------------------------------------ status, capabilities */
void bs_status_json(bd_buf *o, unsigned uid)
{
    long long now = mono_ms();
    pthread_mutex_lock(&slk);
    if (S.state == BS_NONE) bd_puts(o, ",\"session\":null");
    else {
        static const char *const words[] = { "none", "open", "given-up", "return-due", "returning" };
        long long due = due_at(now);
        bd_puts(o, ",\"session\":{\"state\":");
        bd_jstr(o, words[S.state]);
        bd_puts(o, ",\"pci\":");
        bd_jstr(o, S.pci);
        bd_puts(o, ",\"card\":");
        bd_jstr(o, S.card);
        bd_putf(o, ",\"yours\":%s,\"owner_uid\":%u,\"age_s\":%lld,\"heartbeat_age_s\":%lld,\"heartbeat_every_s\":%d,\"heartbeat_timeout_s\":%d,\"quiet_wait_s\":%d",
                S.uid == uid ? "true" : "false", S.uid, (now - S.begun_ms) / 1000, (now - S.last_hb_ms) / 1000, BS_HEARTBEAT_EVERY_MS / 1000,
                C.hb_ms / 1000, C.quiet_ms / 1000);
        if (S.state == BS_ACTIVE) bd_puts(o, ",\"return_in_s\":null");
        else bd_putf(o, ",\"return_in_s\":%lld", left_s(due - now));
        bd_putf(o, ",\"override_lact\":%s,\"auto_return\":%s,\"auto_return_why\":", S.override_lact ? "true" : "false", S.no_return ? "false" : "true");
        if (S.no_return) bd_jstr(o, S.no_return_why);
        else bd_puts(o, "null");
        bd_putf(o, ",\"return_tries\":%d,\"return_postponed\":%s,\"return_waits_for\":", S.tries, S.postponed && S.state != BS_ACTIVE ? "true" : "false");
        if (S.tries && S.state != BS_ACTIVE) bd_jstr(o, S.wait_why);
        else if (S.postponed && S.state != BS_ACTIVE) {   /* (3.0 phase 6 review 3) */
            char w[200];
            snprintf(w, sizeof w, "%d s without a GPU reset of this card or a lost device event, and %d s after the service started (nothing is "
                                  "written before that)", C.quiet_ms / 1000, C.quiet_ms / 1000);
            bd_jstr(o, w);
        } else bd_puts(o, "null");
        bd_putf(o, ",\"return_gives_up_in_s\":");
        if (S.state == BS_ACTIVE || !S.due_since_ms) bd_puts(o, "null");
        else bd_putf(o, "%lld", left_s(S.due_since_ms + C.giveup_ms - now));
        vjson(o, "start", &S.start);
        bd_puts(o, "}");
    }
    if (!last.have) bd_puts(o, ",\"last_return\":null");
    else {
        bd_putf(o, ",\"last_return\":{\"ok\":%s,\"pci\":", last.ok ? "true" : "false");
        bd_jstr(o, last.pci);
        bd_putf(o, ",\"ago_s\":%lld,\"message\":", (now - last.mono_ms) / 1000);
        bd_jstr(o, last.msg);
        if (last.pub[0]) { bd_puts(o, ",\"session_id\":"); bd_jstr(o, last.pub); }   /* (3.0 triple check: never the token) */
        bd_puts(o, "}");
    }
    pthread_mutex_unlock(&slk);
}

void bs_card_json(bd_buf *o, const bc_card *g, unsigned uid)
{
    int k;
    /* would a tuning session begun now have its automatic return (the same dry run as tuning_session_begin)? "yes";
       "test-anyway" = only when begun with "test anyway" (LACT runs, root allows it); "no" (why says why); null = this
       card has no tuning session at all */
    if (((!strcmp(g->vendor, "amd") && !strcmp(g->driver, "amdgpu") && g->od == BC_OD_OFFSETS) || (!strcmp(g->vendor, "nvidia") && g->nv == 1)) && !g->asleep) {
        bd_gates gt;
        bs_values v;
        const char *c1, *c2;
        char w1[1200], w2[1200];
        int lact = bc_lact_running(C.root), r1, r2 = -1;
        memset(&gt, 0, sizeof gt);
        bp_limits_default(&gt.limits);
        gt.limits_ok = 1;
        if (C.gates) C.gates(&gt);
        values_of(g, &v);
        r1 = return_check(g, &v, &gt.limits, lact, 0, w1, sizeof w1, &c1);
        if (r1 && lact && gt.limits.allow_lact_override) r2 = return_check(g, &v, &gt.limits, lact, 1, w2, sizeof w2, &c2);
        bd_putf(o, ",\"auto_return\":\"%s\",\"auto_return_why\":", !r1 ? "yes" : !r2 ? "test-anyway" : "no");
        if (!r1) bd_puts(o, "null");
        else if (!r2 || !(lact && gt.limits.allow_lact_override)) bd_jstr(o, w1);   /* LACT's reason, or the only one */
        else bd_jstr(o, w2);                                                        /* refused even with "test anyway" */
        (void)c1; (void)c2;
    } else bd_puts(o, ",\"auto_return\":null,\"auto_return_why\":null");
    pthread_mutex_lock(&slk);
    k = g->pci[0] ? start_find(g) : -1;
    if (k < 0) bd_puts(o, ",\"start_values\":null");
    else vjson(o, "start_values", &starts[k].v);
    bd_puts(o, ",\"session\":");
    bd_jstr(o, S.state == BS_NONE || strcmp(S.pci, g->pci) ? "none" : S.state != BS_ACTIVE ? "returning" : S.uid == uid ? "yours" : "other");
    pthread_mutex_unlock(&slk);
}
