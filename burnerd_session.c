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

typedef struct { int vo, sclk, mclk, cap_w; } bs_values;

typedef struct {
    int state;
    char token[BD_TOKEN_LEN + 1];
    unsigned uid;
    char pci[16], card[16];
    unsigned vid, did, svid, sdid;
    bs_values start;
    long long begun_ms, last_hb_ms, gone_ms;
    char why_return[120];           /* why the return is made: "no heartbeat for 20 s", "its client asked" */
} bs_session;

static struct {
    char root[200], dir[240], boot[64];
    long owner;
    int hb_ms, quiet_ms, test, disk;   /* disk: the state folder can be used */
    void (*gates)(bd_gates *g);
} C = { "", "", "", 0, BS_HEARTBEAT_TIMEOUT_MS, RW_QUIET_MS, 0, 0, NULL };

static pthread_mutex_t slk = PTHREAD_MUTEX_INITIALIZER;
static bs_session S;
static struct { int have, ok; char pci[16], token[BD_TOKEN_LEN + 1], msg[1500]; long long mono_ms; } last;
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

static void vtext(const bs_values *v, char *b, size_t n)
{
    size_t l = 0;
    b[0] = 0;
#define V(x, f) if ((x) != BC_NONE && l < n) l += (size_t)snprintf(b + l, n - l, f, l ? ", " : "", x)
    V(v->vo, "%svoltage offset %+d mV");
    V(v->sclk, "%score clock offset %+d MHz");
    V(v->mclk, "%smemory clock %d MHz");
    V(v->cap_w, "%spower limit %d W");
#undef V
    if (!l) snprintf(b, n, "no values known");
}

static void vjson(bd_buf *o, const char *key, const bs_values *v)
{
    bd_putf(o, ",\"%s\":{", key);
    bd_jint(o, "voltage_offset_mv", v->vo); bd_puts(o, ",");
    bd_jint(o, "sclk_offset_mhz", v->sclk); bd_puts(o, ",");
    bd_jint(o, "mclk_max_mhz", v->mclk); bd_puts(o, ",");
    bd_jint(o, "power_limit_w", v->cap_w);
    bd_puts(o, "}");
}

static void values_of(const bc_card *g, bs_values *v) { v->vo = g->vo_mv; v->sclk = g->sclk_off_mhz; v->mclk = g->mclk_max_mhz; v->cap_w = g->cap_w; }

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
    while (got < n - 1 && (r = read(fd, buf + got, n - 1 - got)) > 0) got += (size_t)r;
    close(fd);
    if (got >= n - 1) { snprintf(why, wn, "%s is too long", path); return -1; }
    buf[got] = 0;
    if (memchr(buf, 0, got)) { snprintf(why, wn, "%s holds a NUL byte", path); return -1; }
    return 1;
}

typedef struct {
    char boot[64], token[BD_TOKEN_LEN + 1], pci[16], card[16];
    long uid;
    unsigned vid, did, svid, sdid;
    int have_ids;
    int returning;                  /* the session's record says: the automatic return had begun ("returning = 1") */
    bs_values v;
} rec;

/* the record's text -> r. 0 = every line known and well formed; -1 = not (why) */
static int rec_parse(char *buf, rec *r, char *why, size_t wn)
{
    char *line, *save = NULL;
    memset(r, 0, sizeof *r);
    r->uid = -1;
    r->v.vo = r->v.sclk = r->v.mclk = r->v.cap_w = BC_NONE;
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char k[24], val[80], *e;
        long x;
        if (line[0] == '#' || !line[0]) continue;
        if (sscanf(line, "%23s = %79s", k, val) != 2) { snprintf(why, wn, "a line is not \"name = value\""); return -1; }
        if (!strcmp(k, "boot")) snprintf(r->boot, sizeof r->boot, "%s", val);
        else if (!strcmp(k, "returning")) {
            if (strcmp(val, "1")) { snprintf(why, wn, "the line returning is not 1"); return -1; }
            r->returning = 1;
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
        } else {
            int *dst = !strcmp(k, "uid") ? NULL : !strcmp(k, "voltage_offset_mv") ? &r->v.vo : !strcmp(k, "sclk_offset_mhz") ? &r->v.sclk :
                       !strcmp(k, "mclk_max_mhz") ? &r->v.mclk : !strcmp(k, "power_limit_w") ? &r->v.cap_w : (int *)-1;
            if (dst == (int *)-1) { snprintf(why, wn, "the line %.23s is not known", k); return -1; }
            errno = 0;
            x = strtol(val, &e, 10);
            if (errno || *e || e == val || x < -100000 || x > 2147483647L) { snprintf(why, wn, "the value of %.23s is not a whole number", k); return -1; }
            if (dst) *dst = (int)x;
            else r->uid = x;
        }
    }
    if (!r->boot[0] || !r->pci[0] || !r->have_ids) { snprintf(why, wn, "the boot, the card or its ids are missing"); return -1; }
    return 0;
}

static size_t rec_text(char *b, size_t n, const char *head, const char *token, long uid, const char *pci, const char *card,
                       unsigned vid, unsigned did, unsigned svid, unsigned sdid, const bs_values *v)
{
    size_t l = (size_t)snprintf(b, n, "# %s\n# Written by srs-burnerd; root's only. A new boot makes it stale. See man 8 srs-burnerd.\nboot = %s\n", head, C.boot);
#define ADD(...) do { if (l < n) l += (size_t)snprintf(b + l, n - l, __VA_ARGS__); } while (0)
    if (token) ADD("token = %s\nuid = %ld\n", token, uid);
    ADD("pci = %s\n", pci);
    if (card && card[0]) ADD("card = %s\n", card);
    ADD("ids = %04x:%04x:%04x:%04x\n", vid & 0xffff, did & 0xffff, svid & 0xffff, sdid & 0xffff);
    if (v->vo != BC_NONE) ADD("voltage_offset_mv = %d\n", v->vo);
    if (v->sclk != BC_NONE) ADD("sclk_offset_mhz = %d\n", v->sclk);
    if (v->mclk != BC_NONE) ADD("mclk_max_mhz = %d\n", v->mclk);
    if (v->cap_w != BC_NONE) ADD("power_limit_w = %d\n", v->cap_w);
#undef ADD
    return l;
}

/* the session's record (slk held). returning = 1: written (and synced) right BEFORE the automatic return writes anything,
   so a service that dies during the return (a write that hangs, the watchdog) does not try it again after its restart:
   one attempt (bs_load) */
static void session_save(int returning)
{
    char path[300], body[1200];
    size_t l;
    if (!C.disk || !C.boot[0]) return;
    file_name(path, sizeof path, "session", NULL);
    l = rec_text(body, sizeof body, "srs-burnerd tuning session: the card's values when the session began (its automatic return)",
                 S.token, (long)S.uid, S.pci, S.card, S.vid, S.did, S.svid, S.sdid, &S.start);
    if (returning && l < sizeof body) l += (size_t)snprintf(body + l, sizeof body - l, "returning = 1\n");
    if (l >= sizeof body || put_file(path, body, l)) slog(3, "the tuning session could not be written to %s (%s): a restart of the service "
                                                          "would forget it", path, strerror(errno));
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
    if (g < 0 || rec_parse(buf, &r, why, sizeof why) || !r.token[0] || r.uid < 0) {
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
    if (r.returning) {   /* the service stopped DURING the automatic return: one attempt only, never a second one */
        char st[200];
        vtext(&r.v, st, sizeof st);
        pthread_mutex_lock(&slk);
        memset(&last, 0, sizeof last);
        last.have = 1;
        last.ok = 0;
        snprintf(last.pci, sizeof last.pci, "%s", r.pci);
        snprintf(last.token, sizeof last.token, "%s", r.token);
        snprintf(last.msg, sizeof last.msg, "the start values (%s) were NOT put back for sure: srs-burnerd stopped while it was putting them back "
                 "(a write that hung, or a restart). It does not try again; check the card", st);
        last.mono_ms = mono_ms();
        pthread_mutex_unlock(&slk);
        slog(3, "TUNING SESSION OF USER ID %ld ON THE CARD AT PCI %s: srs-burnerd stopped while it was putting the start values (%s) back; "
                "it does not try again. Check the card (burner status)", r.uid, r.pci, st);
        drop_file(path);
        return;
    }
    pthread_mutex_lock(&slk);
    memset(&S, 0, sizeof S);
    S.state = BS_ACTIVE;
    snprintf(S.token, sizeof S.token, "%s", r.token);
    S.uid = (unsigned)r.uid;
    snprintf(S.pci, sizeof S.pci, "%s", r.pci);
    snprintf(S.card, sizeof S.card, "%s", r.card);
    S.vid = r.vid; S.did = r.did; S.svid = r.svid; S.sdid = r.sdid;
    S.start = r.v;
    S.begun_ms = S.last_hb_ms = mono_ms();
    pthread_mutex_unlock(&slk);
    slog(4, "a tuning session of user id %ld on the card at PCI %s was open when srs-burnerd stopped. It goes on: if its client does not "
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

/* ------------------------------------------------------------------ the gate for changes */
static long long left_s(long long ms) { return ms > 0 ? (ms + 999) / 1000 : 0; }

static void returning_words(char *msg, size_t n)   /* (slk held) */
{
    long long now = mono_ms(), due = S.state == BS_ORPHANED ? S.gone_ms + C.quiet_ms : now, q = rw_quiet_left_ms(S.pci);
    if (svc_start_ms + C.quiet_ms > due) due = svc_start_ms + C.quiet_ms;
    if (now + q > due) due = now + q;
    if (S.state == BS_RETURNING) snprintf(msg, n, "the GPU service is putting the start values of the tuning session on the card at PCI %s back now (%s)", S.pci, S.why_return);
    else snprintf(msg, n, "the tuning session on the card at PCI %s is being given up (%s): the GPU service puts its start values back after the quiet "
                          "wait, in about %lld s. Nothing else is written to that card until then", S.pci, S.why_return, left_s(due - now));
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
        else S.last_hb_ms = mono_ms();   /* a change that names the session counts as its heartbeat */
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

/* one attempt to put s's start values back on its card, as the service's own change through every check (no "test
   anyway"). The result goes into `last` (slk NOT held here). attended: its client asked for it (tuning_session_end) */
static int do_return(const bs_session *s, char *out, size_t on, const char **code_out)
{
    bc_card cards[BC_MAXGPU], *g = NULL;
    bd_request rq;
    bd_ctx ctx;
    bd_buf o = { 0 };
    bs_values now;
    char vt[200], st[200], code[32] = "", msg[1300];
    int n, i, ok = 0, diff = 0;
    static const char *const left = " The card was left as it is";
    *code_out = NULL;
    n = bc_cards(C.root, cards, BC_MAXGPU, 0);   /* never woken */
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, s->pci)) g = &cards[i];
    vtext(&s->start, st, sizeof st);
#define FAILR(c, ...) do { char _m[700]; snprintf(_m, sizeof _m, __VA_ARGS__); snprintf(out, on, "the start values (%s) were NOT put back: %s.%s", st, _m, left); \
                           *code_out = c; return -1; } while (0)
    if (!g) FAILR("no-card", "the card at PCI %s is not found any more", s->pci);
    if (g->vendor_id != s->vid || g->device_id != s->did || g->sub_vendor != s->svid || g->sub_device != s->sdid)
        FAILR("wrong-card", "the card at PCI %s is not the card the session began on", s->pci);
    if (g->asleep) FAILR("asleep", "the card is asleep (powered down by the kernel), and the GPU service does not wake a card to change it");
    if (strcmp(g->vendor, "amd") || g->od != BC_OD_OFFSETS) FAILR("not-supported", "the card's OverDrive table cannot be read now");
    values_of(g, &now);
    memset(&rq, 0, sizeof rq);
#define D(start, cur, has, field, what) do { if ((start) != BC_NONE) { \
        if ((cur) == BC_NONE) FAILR("read-back", "its %s cannot be read now", what); \
        if ((start) != (cur)) { rq.want.has = 1; rq.want.field = (start); diff = 1; } } } while (0)
    D(s->start.mclk, now.mclk, has_mclk, mclk_max_mhz, "memory clock");
    D(s->start.sclk, now.sclk, has_sclk, sclk_off_mhz, "core clock offset");
    D(s->start.vo, now.vo, has_vo, vo_mv, "voltage offset");
    D(s->start.cap_w, now.cap_w, has_power, power_w, "power limit");
#undef D
    if (!diff) { snprintf(out, on, "the card already had the start values (%s); nothing was written", st); return 0; }
    rq.method = BDM_APPLY_SETTINGS;
    snprintf(rq.pci, sizeof rq.pci, "%s", s->pci);
    rq.has_pci = 1;
    rq.vendor_id = s->vid; rq.device_id = s->did; rq.sub_vendor = s->svid; rq.sub_device = s->sdid;
    /* values the card had at the start: the two typed confirmations are implied (the service's own follow-up, design 7.z
       item 5); "test anyway" (override_lact) never is - nobody is there to confirm it */
    rq.want.past_suggested_cap = rq.want.above_factory_power = 1;
    rq.want.override_lact = 0;
    memset(&ctx, 0, sizeof ctx);
    ctx.root = C.root;
    ctx.test_build = C.test;
    ctx.uid = 0;
    ctx.internal = 1;
    ctx.gates = C.gates;
    bd_write(&ctx, &rq, &o);
    ans_fields(o.b, &ok, code, sizeof code, msg, sizeof msg);
    bd_buf_free(&o);
    if (ctx.log[0]) slog(ok ? 5 : 3, "%s", ctx.log);
    vtext(&now, vt, sizeof vt);
    if (!ok) {
        snprintf(out, on, "the start values (%s) were NOT put back: the GPU service's own checks refused it, or it failed (%s): %s. Nothing more is "
                          "tried (the card read %s before the attempt)", st, code[0] ? code : "?", msg, vt);
        *code_out = code[0] ? (!strcmp(code, "lact-running") ? "lact-running" : !strcmp(code, "foreign-value") ? "foreign-value" : "return-failed") : "return-failed";
        return -1;
    }
    snprintf(out, on, "the start values were put back: %s (the card read %s before)", st, vt);
    return 0;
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
        int due = 0;
        bs_session copy;
        pthread_mutex_lock(&slk);
        if (S.state == BS_ACTIVE && now - S.last_hb_ms > C.hb_ms) {
            S.state = BS_ORPHANED;
            S.gone_ms = now;
            snprintf(S.why_return, sizeof S.why_return, "its client sent no heartbeat for %d s", C.hb_ms / 1000);
            slog(4, "the client of the tuning session on the card at PCI %s (user id %u) stopped answering (no heartbeat for %d s): the start "
                    "values are put back after the quiet wait", S.pci, S.uid, C.hb_ms / 1000);
        }
        if ((S.state == BS_ORPHANED && now >= S.gone_ms + C.quiet_ms) || S.state == BS_RETURN_DUE)
            due = now >= svc_start_ms + C.quiet_ms && rw_quiet_left_ms(S.pci) <= 0;
        if (due) { S.state = BS_RETURNING; copy = S; session_save(1); }
        pthread_mutex_unlock(&slk);
        if (due) {
            char text[1500];
            const char *code;
            int rc = do_return(&copy, text, sizeof text, &code);
            finish(&copy, rc == 0, text);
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
static void new_token(char *t, int *ok)
{
    unsigned char r[BD_TOKEN_LEN / 2];
    size_t got = 0;
    int i;
    *ok = 0;
    while (got < sizeof r) {
        ssize_t k = getrandom(r + got, sizeof r - got, 0);
        if (k < 0) { if (errno == EINTR) continue; return; }
        got += (size_t)k;
    }
    for (i = 0; i < (int)sizeof r; i++) snprintf(t + 2 * i, 3, "%02x", r[i]);
    *ok = 1;
}

static void a_begin(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_gates gt;
    bc_card cards[BC_MAXGPU], *g = NULL;
    const char *code;
    char msg[700], st[200];
    int n, i, tok;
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
    if (strcmp(g->vendor, "amd") || strcmp(g->driver, "amdgpu") || g->od != BC_OD_OFFSETS) {
        bd_error(o, "not-supported", "a tuning session needs an AMD card whose OverDrive table SRS can read (RDNA 3 / RDNA 4, amdgpu)");
        goto out;
    }
    memset(&S, 0, sizeof S);
    new_token(S.token, &tok);
    if (!tok) { memset(&S, 0, sizeof S); bd_error(o, "busy", "the service could not make a session name (no random numbers); try again"); goto out; }
    S.state = BS_ACTIVE;
    S.uid = ctx->uid;
    snprintf(S.pci, sizeof S.pci, "%s", g->pci);
    snprintf(S.card, sizeof S.card, "%s", g->card);
    S.vid = g->vendor_id; S.did = g->device_id; S.svid = g->sub_vendor; S.sdid = g->sub_device;
    values_of(g, &S.start);
    S.begun_ms = S.last_hb_ms = mono_ms();
    session_save(0);
    vtext(&S.start, st, sizeof st);
    bd_puts(o, "{\"ok\":true,\"result\":{\"session\":");
    bd_jstr(o, S.token);
    bd_puts(o, ",\"pci\":");
    bd_jstr(o, S.pci);
    bd_puts(o, ",\"card\":");
    bd_jstr(o, S.card);
    vjson(o, "start", &S.start);
    bd_putf(o, ",\"heartbeat_every_s\":%d,\"heartbeat_timeout_s\":%d,\"quiet_wait_s\":%d,\"lact_running\":%s,\"kept_on_disk\":%s,\"note\":",
            BS_HEARTBEAT_EVERY_MS / 1000, C.hb_ms / 1000, C.quiet_ms / 1000, bc_lact_running(ctx->root) ? "true" : "false", C.disk && C.boot[0] ? "true" : "false");
    snprintf(msg, sizeof msg, "while this session is open, only requests that name it may change this card. If no heartbeat comes for %d s, the "
                              "GPU service gives the session up and, after the quiet wait (%d s, and %d s after a GPU reset), puts the start values "
                              "back (%s) - through all its checks, never while LACT runs", C.hb_ms / 1000, C.quiet_ms / 1000, C.quiet_ms / 1000, st);
    bd_jstr(o, msg);
    bd_puts(o, "}}\n");
    snprintf(ctx->log, sizeof ctx->log, "user %u: tuning session begun on %s (PCI %s); start values: %s", ctx->uid, S.card, S.pci, st);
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
        S.last_hb_ms = mono_ms();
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
    int rc;
    pthread_mutex_lock(&slk);
    if (mine(ctx, rq, o)) { pthread_mutex_unlock(&slk); return; }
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
    wait = rw_quiet_left_ms(S.pci);
    if (svc_start_ms + C.quiet_ms - now > wait) wait = svc_start_ms + C.quiet_ms - now;
    if (wait > 0) {   /* a reset was reported a moment ago (or the service has just started): the return waits for quiet */
        S.state = BS_RETURN_DUE;
        S.gone_ms = now;
        bd_puts(o, "{\"ok\":true,\"result\":{\"restore\":\"start\",\"pending\":true,\"pci\":");
        bd_jstr(o, S.pci);
        bd_putf(o, ",\"in_s\":%lld,\"note\":", left_s(wait));
        snprintf(text, sizeof text, "the kernel reported a GPU reset of this card a moment ago (or the service has just started): the GPU service puts the "
                                    "start values back by itself after the quiet wait, in about %lld s. Ask status for the outcome", left_s(wait));
        bd_jstr(o, text);
        bd_puts(o, "}}\n");
        pthread_mutex_unlock(&slk);
        return;
    }
    S.state = BS_RETURNING;
    copy = S;
    session_save(1);
    pthread_mutex_unlock(&slk);
    rc = do_return(&copy, text, sizeof text, &code);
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
        long long due = S.state == BS_ORPHANED ? S.gone_ms + C.quiet_ms : now, q = rw_quiet_left_ms(S.pci);
        if (svc_start_ms + C.quiet_ms > due) due = svc_start_ms + C.quiet_ms;
        if (now + q > due) due = now + q;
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
        vjson(o, "start", &S.start);
        bd_puts(o, "}");
    }
    if (!last.have) bd_puts(o, ",\"last_return\":null");
    else {
        bd_putf(o, ",\"last_return\":{\"ok\":%s,\"pci\":", last.ok ? "true" : "false");
        bd_jstr(o, last.pci);
        bd_putf(o, ",\"ago_s\":%lld,\"message\":", (now - last.mono_ms) / 1000);
        bd_jstr(o, last.msg);
        bd_puts(o, "}");
    }
    pthread_mutex_unlock(&slk);
}

void bs_card_json(bd_buf *o, const bc_card *g, unsigned uid)
{
    int k;
    pthread_mutex_lock(&slk);
    k = g->pci[0] ? start_find(g) : -1;
    if (k < 0) bd_puts(o, ",\"start_values\":null");
    else vjson(o, "start_values", &starts[k].v);
    bd_puts(o, ",\"session\":");
    bd_jstr(o, S.state == BS_NONE || strcmp(S.pci, g->pci) ? "none" : S.state != BS_ACTIVE ? "returning" : S.uid == uid ? "yours" : "other");
    pthread_mutex_unlock(&slk);
}
