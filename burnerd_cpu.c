/* burnerd_cpu.c - srs-burnerd's CPU CO session (see burnerd_cpu.h).
 *
 * Every write: the checks (session, core, value, SMU tools, the other tools' SMU locks), the record (phase "writing", synced;
 * nothing is sent if it cannot be written), cs_smu_set, then EVERY core read back (cs_smu_read) and compared as a whole with
 * the expected vector (cs_vec_diff). A mismatch, an unreliable read-back or a set error ends the session and puts the start
 * values back at once (ret_start). The status of a set proves nothing (cpu_smu.h): only the read-back counts.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_cpu.h"
#include "burnerd_session.h"
#include "burner_plan.h"
#include "cpu_smu.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>

#define REC_NAME "cpu-co-session"
#define PREV_NAME "cpu-co-prev"     /* (Task 8) the record of an earlier boot: the crash evidence */
#define BAD_NAME "cpu-co-bad"       /* (Task 8) an earlier boot's record that could not be trusted, moved aside */
#define REC_MAX 8192
#define HB_SAVE_MS 60000            /* the last heartbeat's time goes to disk at most this often (as the GPU session's) */
#define V3_NOTE "core 0 reads 0, which an unanswered read also gives (SRS cannot read the SMU's reply register); not confirmed"

enum { CP_NONE, CP_OPEN, CP_RETURNING };

static struct {
    char root[200];
    int configured;
    long owner;
    int hb_ms, test;
    void (*gates)(bd_cpu_gates *g);
    long lock_owner;                /* who owns another tool's real lock file (root; the test build: the test's stand-in) */
    void (*progress)(void);         /* "still working" for the service's watchdog, during a return */
    int rec_fail_after, rec_count;  /* the test build only: record writes after this many fail (0 = never) */
    int retry_ms;                   /* (Task 8) a failed return is tried again this often */
} C;

/* cpu_mu: one CPU request at a time. mu_mine: this thread holds it (bcp_return_now from ext->dispatch must not lock again) */
static pthread_mutex_t cpu_mu = PTHREAD_MUTEX_INITIALIZER;
/* (fix round 1, I2) a return of this boot ended without its start values confirmed back: no new session until the PC restarts
   (Task 8: or until a retry of that return succeeds) */
static int ret_failed;
/* (Task 8) the service is stopping (bcp_stop_thread): every CPU request is refused, so nothing is sent to the SMU while it exits.
   stop_req (atomic) is set first, before the thread is joined: a set that is still waiting for another tool's lock then sends
   nothing; a return already at work finishes */
static int stopping, stop_req;
/* (Task 8) the watchdog's thread runs (th_running); asked to stop (th_stop, atomic) */
static int th_running, th_stop;
/* (Task 8 fix round 1) the latch was set because a record could not be trusted (begin's words say "remove it by hand") */
static int latch_untrusted;
/* (fix round 2, N1) cpu-co-prev could not be read for want of memory (begin reads it again or refuses); it was unusable and could
   not be moved aside (begin treats it as a damaged record) */
static int prev_oom, prev_stuck;
static void load_prev(void);
static _Thread_local int mu_mine;
static void mu_lock(void) { pthread_mutex_lock(&cpu_mu); mu_mine = 1; }
static void mu_unlock(void) { mu_mine = 0; pthread_mutex_unlock(&cpu_mu); }

typedef struct {
    int state;                      /* CP_* */
    char token[BD_TOKEN_LEN + 1], pub[BS_PUB_LEN + 1];
    unsigned uid;
    int floor, cap;                 /* the session's limits: cpu.conf's floor made stricter by the request's co_floor; cap 0 */
    int n;                          /* the cores, in cs_read order ("Core N"), their start values (the reading at begin) and */
    int core[CT_MAX_CORES], start[CT_MAX_CORES], cur[CT_MAX_CORES];   /* what SRS has put on them (read back) */
    char phase[12];                 /* open | writing | applied | returning */
    int write_core, write_co;       /* the last write (-1 = none yet) */
    long long last_hb_ms, hb_boot_ms, saved_hb_boot_ms;
    char tools[96];                 /* SMU programs the user chose to carry on with ("" = none) */
    int co_touched;                 /* a cpu_co_set reached the "writing" step (Task 8, M8: or the record names a write) */
    int core0_moved;                /* (round 2, owner ruling 2026-12-07) Core 0 was written or attempted at a value other than its start value
                                       (a set that timed out or got no answer counts: the service may have written it) */
    long long next_try_ms;          /* (Task 8) CP_RETURNING after a failed return: when the thread tries it again (CLOCK_MONOTONIC) */
    long long retry_until_ms;       /* ... and until when (0 = not failed yet) */
} cpu_session;
static cpu_session S;

static struct {
    int have, ok, unconfirmed;
    int core0_unconf;               /* core 0 moved by the session, its start value 0, and the return read ambiguous: NOT confirmed back */
    char pub[BS_PUB_LEN + 1], why[1200];
    long long at_boot_s;
    char *kinds;                    /* "[...]" (only with an ext registered), malloc'd */
    int unsaved;                    /* (Task 8 fix round 1, R-A) "saved": false */
} last;

static const bcp_ext *ext;

typedef struct {
    char boot[64], token[BD_TOKEN_LEN + 1], pub[BS_PUB_LEN + 1], phase[12], tools[96];
    unsigned uid;
    int floor, cap, n, nc, write_core, write_co;
    int core[CT_MAX_CORES], start[CT_MAX_CORES], ccore[CT_MAX_CORES], cur[CT_MAX_CORES];
    long long hb_boot_ms;
} cpu_rec;

/* (Task 8) the record of an earlier boot (cpu-co-prev), shown as "earlier_boot" (cpu_mu) */
typedef struct {
    int have;
    cpu_rec r;
    char time[32];                  /* its last change, UTC ("" = not known) */
    char *text;                     /* its whole text (for chain D's ext->earlier), malloc'd */
    unsigned ack[8];                /* (fix round 2) users (not its owner, not root) who chose accept_current over it in this run: */
    int nack;                       /*   not warned again; the record stays the owner's evidence */
} prev_rec;
static prev_rec prev;

/* (fix round 1, I5) what status shows, copied under cpu_mu at every change and read under snap_mu alone: status never waits
   for a CPU request or a return */
static pthread_mutex_t snap_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int state, n, floor, cap;
    unsigned uid;
    char pub[BS_PUB_LEN + 1];
    int core[CT_MAX_CORES], start[CT_MAX_CORES], cur[CT_MAX_CORES];
    int have, ok, unconfirmed, unsaved, core0_unconf;
    char lpub[BS_PUB_LEN + 1], why[1200];
    long long at_boot_s;
    char *kinds;
    prev_rec prev;                  /* (Task 8) a copy of prev (its text strdup'd) */
} snap;
static void snap_publish(void)   /* (cpu_mu held) */
{
    pthread_mutex_lock(&snap_mu);
    snap.state = S.state;
    snap.n = S.n;
    snap.floor = S.floor;
    snap.cap = S.cap;
    snap.uid = S.uid;
    memcpy(snap.pub, S.pub, sizeof snap.pub);
    memcpy(snap.core, S.core, sizeof snap.core);
    memcpy(snap.start, S.start, sizeof snap.start);
    memcpy(snap.cur, S.cur, sizeof snap.cur);
    snap.have = last.have;
    snap.ok = last.ok;
    snap.unconfirmed = last.unconfirmed;
    snap.core0_unconf = last.core0_unconf;
    snap.unsaved = last.unsaved;
    memcpy(snap.lpub, last.pub, sizeof snap.lpub);
    memcpy(snap.why, last.why, sizeof snap.why);
    snap.at_boot_s = last.at_boot_s;
    free(snap.kinds);
    snap.kinds = last.kinds ? strdup(last.kinds) : NULL;
    free(snap.prev.text);
    snap.prev = prev;
    snap.prev.text = prev.text ? strdup(prev.text) : NULL;
    pthread_mutex_unlock(&snap_mu);
}

static long long clk_ms(clockid_t id)
{
    struct timespec ts;
    clock_gettime(id, &ts);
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

/* "0:-10,1:-10" */
static void vec_text(char *b, size_t n, const int *core, const int *v, int cnt)
{
    size_t l = 0;
    int k;
    b[0] = 0;
    for (k = 0; k < cnt && l < n; k++) l += (size_t)snprintf(b + l, n - l, "%s%d:%d", k ? "," : "", core[k], v[k]);
}

static int core_idx(int core)
{
    int k;
    for (k = 0; k < S.n; k++) if (S.core[k] == core) return k;
    return -1;
}

/* ------------------------------------------------------------------ set-up */
void bcp_configure(const bcp_conf *c)
{
    memset(&C, 0, sizeof C);
    if (!c || !c->root) return;   /* not configured: every CPU request is refused */
    snprintf(C.root, sizeof C.root, "%s", c->root);
    C.owner = c->owner_uid;
    C.hb_ms = c->heartbeat_ms > 0 ? c->heartbeat_ms : BS_HEARTBEAT_TIMEOUT_MS;
    C.test = c->test_build;
    C.gates = c->gates;
    C.lock_owner = c->test_build ? c->lock_owner_uid : 0;   /* (the release build: always root) */
    C.progress = c->progress;
    C.rec_fail_after = c->test_build ? c->test_rec_fail_after : 0;
    C.retry_ms = c->test_build && c->test_retry_ms > 0 ? c->test_retry_ms : BCP_RETRY_EVERY_MS;
    C.configured = 1;
}

void bcp_register_ext(const bcp_ext *e) { ext = e; }

void bcp_forget_all(void)
{
    int locked = !mu_mine;
    if (locked) mu_lock();
    memset(&S, 0, sizeof S);
    free(last.kinds);
    memset(&last, 0, sizeof last);
    ret_failed = 0;
    free(prev.text);
    memset(&prev, 0, sizeof prev);
    stopping = 0;
    latch_untrusted = 0;
    prev_oom = prev_stuck = 0;
    __atomic_store_n(&stop_req, 0, __ATOMIC_SEQ_CST);
    snap_publish();
    if (locked) mu_unlock();
}

int bcp_co_touched(void) { return S.state != CP_NONE && S.co_touched; }

/* the CPU gates (cpu.conf); none configured = no agreement */
static void gates_get(bd_cpu_gates *g)
{
    memset(g, 0, sizeof *g);
    g->conf_ok = 1;
    g->floor = BP_CPU_FLOOR_DEFAULT;
    snprintf(g->floor_source, sizeof g->floor_source, "default");
    if (C.configured && C.gates) C.gates(g);
}

/* may CPU writes happen at all (cpu.conf trusted, the agreement of this build accepted)? 1 = yes; else the refusal is in o */
static int cpu_allowed(bd_cpu_gates *g, bd_buf *o)
{
    char why[400], msg[700];
    gates_get(g);
    if (!C.configured) { bd_error(o, "no-cpu-agreement", "the CPU part of srs-burnerd is not set up: no CPU change is made"); return 0; }
    if (!g->conf_ok) {
        snprintf(msg, sizeof msg, "the CPU file cannot be used: %s. No CPU change is made until it is fixed (srs-burnerd --limits shows it)", g->conf_why);
        bd_error(o, "cpu-conf-bad", msg);
        return 0;
    }
    if (!bd_cpu_agreement_ok(g->agreement, BD_CPU_AGREEMENT_VERSION, why, sizeof why)) {
        snprintf(msg, sizeof msg, "%s: srs-burnerd changes no CPU setting until an administrator accepts the CPU agreement (pkexec "
                                  "/usr/lib/srs/srs-burnerd --cpu-agreement shows it)", why);
        bd_error(o, "no-cpu-agreement", msg);
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ the record */
/* the record of the open session (cpu_mu held), written whole and synced. 0 = written; -1 = not (no state folder, no boot id,
   a write error: logged) */
static int rec_write(void)
{
    bd_buf b = { 0 };
    char *v = malloc(CT_MAX_CORES * 12 + 16);
    int rc = -1;
    if (!v) return -1;
    bd_puts(&b, "# srs-burnerd CPU CO session: each core's start value (the BIOS's, or a boot-time tool's) and what SRS has put on it.\n"
                "# Written by srs-burnerd before every SMU write; root's only. See man 8 srs-burnerd.\n");
    bd_putf(&b, "boot = %s\nuid = %u\ntoken = %s\npub = %s\nfloor = %d\ncap = %d\n", bs_boot_id(), S.uid, S.token, S.pub, S.floor, S.cap);
    vec_text(v, CT_MAX_CORES * 12 + 16, S.core, S.start, S.n);
    bd_putf(&b, "start = %s\n", v);
    vec_text(v, CT_MAX_CORES * 12 + 16, S.core, S.cur, S.n);
    bd_putf(&b, "cur = %s\nphase = %s\nwrite_core = %d\nwrite_co = %d\nhb_boot_ms = %lld\ntools = %s\n", v, S.phase, S.write_core, S.write_co,
            S.hb_boot_ms, S.tools[0] ? S.tools : "-");
    if (ext && ext->rec_put) ext->rec_put(&b);
    free(v);
    if (C.rec_fail_after > 0 && ++C.rec_count > C.rec_fail_after) errno = EIO;   /* (the test build only) */
    else if (b.b && !b.full && b.n < REC_MAX && bs_boot_id()[0]) rc = bs_state_put(REC_NAME, b.b);
    if (rc) slog(3, "the CPU CO session's record could not be written to the state folder (%s)", strerror(errno));
    else S.saved_hb_boot_ms = S.hb_boot_ms;
    bd_buf_free(&b);
    return rc;
}

/* a whole number lo .. hi: an optional '-', digits, no leading zero (but "0") */
static int whole(const char *s, long long lo, long long hi, long long *v)
{
    const char *p = s;
    long long x = 0;
    int neg = 0;
    if (*p == '-') { neg = 1; p++; }
    if (*p < '0' || *p > '9' || (p[0] == '0' && p[1]) || strlen(p) > 18) return 0;
    for (; *p; p++) { if (*p < '0' || *p > '9') return 0; x = x * 10 + (*p - '0'); }
    if (neg) { if (!x) return 0; x = -x; }
    if (x < lo || x > hi) return 0;
    *v = x;
    return 1;
}

/* "0:-10,1:-10": cores strictly increasing 0 .. 255, values CS_CO_MIN .. CS_CO_MAX, at least one */
static int vec_parse(char *s, int *core, int *v, int *n)
{
    char *tok, *sv = NULL;
    int cnt = 0;
    if (!*s || s[0] == ',' || s[strlen(s) - 1] == ',' || strstr(s, ",,")) return 0;   /* (strtok_r would skip them) */
    for (tok = strtok_r(s, ",", &sv); tok; tok = strtok_r(NULL, ",", &sv)) {
        char *colon = strchr(tok, ':');
        long long c, x;
        if (!colon || cnt >= CT_MAX_CORES) return 0;
        *colon = 0;
        if (!whole(tok, 0, 255, &c) || !whole(colon + 1, CS_CO_MIN, CS_CO_MAX, &x)) return 0;
        if (cnt && c <= core[cnt - 1]) return 0;
        core[cnt] = (int)c;
        v[cnt] = (int)x;
        cnt++;
    }
    *n = cnt;
    return cnt > 0;
}

static int hexword(const char *s, size_t len) { return strlen(s) == len && strspn(s, "0123456789abcdef") == len; }

/* the record's text -> r. 0 = trusted; -1 = not (why). ext->rec_key gets every key A does not know; ext->rec_final is called
   once at the end of EVERY check (an early refusal too), so D can reset what its rec_key kept */
static int rec_parse(const char *text, cpu_rec *r, char *why, size_t wn)
{
    static const char *const keys[] = { "boot", "uid", "token", "pub", "floor", "cap", "start", "cur", "phase", "write_core", "write_co",
                                        "hb_boot_ms", "tools" };
    enum { NK = sizeof keys / sizeof keys[0] };
    int seen[NK], rc = -1, k;
    char *buf, *line, *sv = NULL;
    long long x;
    size_t tl = text ? strlen(text) : 0;
    memset(r, 0, sizeof *r);
    memset(seen, 0, sizeof seen);
    if (wn) why[0] = 0;
    if (!text || tl >= REC_MAX) { snprintf(why, wn, "the record is missing or too long"); return -1; }
    if (!(buf = malloc(tl + 1))) { snprintf(why, wn, "out of memory"); return -1; }
    memcpy(buf, text, tl + 1);
#define BAD(...) do { snprintf(why, wn, __VA_ARGS__); goto out; } while (0)
    for (line = strtok_r(buf, "\n", &sv); line; line = strtok_r(NULL, "\n", &sv)) {
        char *eq, *key = line, *val;
        if (line[0] == '#') continue;
        if (!(eq = strstr(line, " = ")) || eq == line) BAD("a line of the record is not \"name = value\"");
        *eq = 0;
        val = eq + 3;
        if (strspn(key, "abcdefghijklmnopqrstuvwxyz_") != strlen(key)) BAD("a name in the record is not valid");
        for (k = 0; k < NK && strcmp(keys[k], key); k++) ;
        if (k == NK) {
            if (ext && ext->rec_key) { if (ext->rec_key(key, val, why, wn)) { if (!why[0]) snprintf(why, wn, "the line %.24s was refused", key); goto out; } continue; }
            BAD("the line %.24s is not known", key);
        }
        if (seen[k]++) BAD("the line %s appears twice", keys[k]);
        switch (k) {
        case 0:
            if (strlen(val) < 8 || strlen(val) >= sizeof r->boot || strspn(val, "0123456789abcdef-") != strlen(val)) BAD("the boot's id is not valid");
            snprintf(r->boot, sizeof r->boot, "%s", val);
            break;
        case 1: if (!whole(val, 0, 4294967294LL, &x)) BAD("the user id is not valid"); r->uid = (unsigned)x; break;
        case 2: if (!hexword(val, BD_TOKEN_LEN)) BAD("the session name is not valid"); snprintf(r->token, sizeof r->token, "%s", val); break;
        case 3: if (!hexword(val, BS_PUB_LEN)) BAD("the session's id is not valid"); snprintf(r->pub, sizeof r->pub, "%s", val); break;
        case 4: if (!whole(val, BP_CPU_FLOOR_LOWEST, 0, &x)) BAD("the floor is not valid"); r->floor = (int)x; break;
        case 5: if (!whole(val, BP_CPU_FLOOR_LOWEST, 0, &x)) BAD("the cap is not valid"); r->cap = (int)x; break;
        case 6: if (!vec_parse(val, r->core, r->start, &r->n)) BAD("the start values are not valid"); break;
        case 7: if (!vec_parse(val, r->ccore, r->cur, &r->nc)) BAD("the current values are not valid"); break;
        case 8:
            if (strcmp(val, "open") && strcmp(val, "writing") && strcmp(val, "applied") && strcmp(val, "returning")) BAD("the phase is not valid");
            snprintf(r->phase, sizeof r->phase, "%s", val);
            break;
        case 9: if (!whole(val, -1, 255, &x)) BAD("the last write's core is not valid"); r->write_core = (int)x; break;
        case 10: if (!whole(val, CS_CO_MIN, 0, &x)) BAD("the last write's value is not valid"); r->write_co = (int)x; break;
        case 11: if (!whole(val, 0, 999999999999999LL, &x)) BAD("the time of the last heartbeat is not valid"); r->hb_boot_ms = x; break;
        default:
            if (!strcmp(val, "-")) r->tools[0] = 0;
            else {
                size_t l = strlen(val);
                if (!l || l >= sizeof r->tools || val[0] == ' ' || val[l - 1] == ' ' ||
                    strspn(val, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ,_-") != l) BAD("the SMU programs line is not valid");
                snprintf(r->tools, sizeof r->tools, "%s", val);
            }
            break;
        }
    }
    for (k = 0; k < NK; k++) if (!seen[k]) BAD("the line %s is missing", keys[k]);
    if (r->cap < r->floor) BAD("the cap is below the floor");
    if (r->nc != r->n || memcmp(r->core, r->ccore, sizeof(int) * (size_t)r->n)) BAD("the current values do not name the same cores as the start values");
    for (k = 0; k < r->n; k++) {
        if (r->cur[k] == r->start[k]) continue;
        if (r->start[k] > 0 || r->cur[k] > 0 || r->cur[k] < r->floor || r->cur[k] > r->cap)
            BAD("core %d's current value %d is not one this service writes", r->core[k], r->cur[k]);
    }
    if (r->write_core >= 0) {
        for (k = 0; k < r->n && r->core[k] != r->write_core; k++) ;
        if (k == r->n) BAD("the last write's core is not one of the cores");
    }
    if (!strcmp(r->phase, "open") ? r->write_core != -1 : (strcmp(r->phase, "returning") && r->write_core < 0))
        BAD("the phase and the last write do not agree");
    if (r->write_core < 0 && r->write_co) BAD("a last write's value without its core");
    rc = 0;
out:
#undef BAD
    if (ext && ext->rec_final) {   /* D's all-or-none check - at EVERY end of a check, also an early refusal: D resets what its
                                      rec_key kept there (fix round 1, M2) */
        char w2[300] = "";
        if (ext->rec_final(w2, sizeof w2) && !rc) { snprintf(why, wn, "%s", w2[0] ? w2 : "the record's limits / boost part is not complete"); rc = -1; }
    }
    free(buf);
    return rc;
}

int bcp_record_ok(const char *text, char *why, size_t n)
{
    cpu_rec *r = malloc(sizeof *r);
    int rc;
    if (!r) { snprintf(why, n, "out of memory"); return -1; }
    rc = rec_parse(text, r, why, n);
    free(r);
    return rc;
}

/* ------------------------------------------------------------------ the other tools' SMU locks */
/* every tool lock of cs_tool_locks before end (CLOCK_MONOTONIC ms; one deadline shared by all of them - past it, each is tried
   once without waiting): 0 = taken (fds to let go), -1 = one stays held (why names the tool; none is kept). A path that is not
   a lock (cs_tool_lock 1: a FIFO, a folder, a link, another owner) is said once in the log and passed. for_return (fix round
   1b, fail-closed since fix round 2): the return passes a lock ONLY when every holder is positively identified as a live
   process whose real uid is not root (said once in the log); root, a dead pid, an unreadable or cut-short /proc/locks, any
   doubt: the lock counts, and a return that cannot write then fails honestly */
static int locks_take(int *fds, long long end, int for_return, char *why, size_t n)
{
    static int warned[8], bypassed[8];
    size_t i, j;
    if (cs_tool_nlocks > 8) { snprintf(why, n, "too many SMU tool locks"); return -1; }   /* (fds holds 8) */
    for (i = 0; i < cs_tool_nlocks; i++) fds[i] = -1;
    for (i = 0; i < cs_tool_nlocks; i++) {
        long long left = end - clk_ms(CLOCK_MONOTONIC);
        int r = 0;
        if (left < 0) left = 0;
        if (for_return && (r = cs_tool_lock(C.root, i, 0, C.lock_owner, &fds[i], why, n)) == -1) {
            long u = -1;
            int h = cs_tool_lock_holder(C.root, i, C.lock_owner, &u);
            if (h == 1) {   /* (fix round 2) ONLY a holder positively identified as not root is passed; any doubt: the lock counts */
                if (!bypassed[i]++) slog(4, "%s: lock held by a non-root process (uid %ld): ignored for safety (the return of the start values goes on)",
                                         cs_tool_locks[i].path, u);
                fds[i] = -1;
                why[0] = 0;
                continue;
            }
            left = end - clk_ms(CLOCK_MONOTONIC);   /* (Task 8 fix round 1, M6) after the holder check's own time */
            if (left < 0) left = 0;
            r = cs_tool_lock(C.root, i, (int)left, C.lock_owner, &fds[i], why, n);   /* root holds it, or not known: wait as before */
        } else if (!for_return) r = cs_tool_lock(C.root, i, (int)left, C.lock_owner, &fds[i], why, n);
        if (r == 1) {
            if (!warned[i]++) slog(4, "%s", why);
            why[0] = 0;
            continue;
        }
        if (r) {
            for (j = 0; j < i; j++) cs_tool_unlock(fds[j]);
            return -1;
        }
        if (C.progress) C.progress();
    }
    return 0;
}
static void locks_let_go(const int *fds)
{
    size_t i;
    for (i = 0; i < cs_tool_nlocks; i++) cs_tool_unlock(fds[i]);
}

/* ------------------------------------------------------------------ JSON pieces */
static void cores_json(bd_buf *o, const char *key, const cs_read *r)
{
    int i;
    bd_putf(o, ",\"%s\":[", key);
    for (i = 0; r && r->state == COS_OK && i < r->n; i++) bd_putf(o, "%s{\"core\":%d,\"co\":%d}", i ? "," : "", r->core[i], r->co[i]);
    bd_puts(o, "]");
}

/* ------------------------------------------------------------------ the return of the start values */
typedef struct {
    int returned;                   /* every core reads its start value again (and chain D's part, with an ext) */
    int unconf;                     /* core 0 (start 0) read 0: not confirmed (V3) */
    cs_read fin;                    /* the last reading (fin.state COS_OK when it could be read) */
    char why[900];                  /* the outcome in words */
    int unsaved;                    /* (Task 8 fix round 1, R-A) the state folder could not be written during the return */
} ret_res;

#define UNSAVED_WHY "state not saved (disk full?): the state folder could not be written during the return; the start values were written " \
                    "anyway (the record on disk still names the session, so a later start checks the cores and puts back what is not at its start value)"
#define UNREMOVED_WHY "the session's record could not be removed from the state folder after the start values were confirmed back: it stays, so " \
                      "a new session is refused (restart the PC) and the next start of the service takes it up and checks the cores again"
/* (fix round 2, N4) saved_why for the flags: 1 = a record write failed, 2 = the record could not be removed */
static const char *unsaved_why(int f)
{
    if (f == 2) return "state not saved (disk full?): " UNREMOVED_WHY;
    if (f & 2) return UNSAVED_WHY ". Also, " UNREMOVED_WHY;
    return UNSAVED_WHY;
}

/* the return (cpu_mu held, a session there). The session ends; last_return is set; the record is dropped when the start values
   are back, kept (phase "returning") when not - the evidence */
static void ret_start(const char *reason, ret_res *r)
{
    int fds[8], diff[CT_MAX_CORES], t, k, d = 0, done = 0, do_co, co_ok = 0, d_ok = 1, recfail = 0, tries = 0;
    long long t0 = clk_ms(CLOCK_MONOTONIC), lock_end = t0 + BCP_RETURN_LOCK_MS;   /* (I5) ONE lock deadline for the whole return */
    bd_buf kinds = { 0 };
    char sw[300], w[600];
    cs_read *rb = malloc(sizeof *rb);
    memset(r, 0, sizeof *r);
    r->fin.state = COS_UNREAD;
    S.state = CP_RETURNING;
    snprintf(S.phase, sizeof S.phase, "returning");
    snap_publish();
    do_co = !(ext && !S.co_touched);   /* with an ext: no CO pass when SRS wrote no CO (D's H1); without one: always */
    if (ext) bd_puts(&kinds, "[");
    if (!rb) { snprintf(r->why, sizeof r->why, "out of memory"); do_co = 0; co_ok = 0; goto after_co; }
    if (!do_co) {
        co_ok = 1;
        snprintf(r->why, sizeof r->why, "no CO was written in this session: nothing to put back");
        slog(5, "CPU CO return (%s): no CO was written in this session; nothing to put back", reason);
    }
    for (t = 1; do_co && t <= BCP_RETURN_TRIES && !done; t++) {
        int nw = 0, impossible = -1, reliable;
        if (t > 1 && clk_ms(CLOCK_MONOTONIC) - t0 > BCP_RETURN_MAX_MS) {   /* (Task 8) no try begins past the return's time */
            slog(4, "CPU CO return (%s): no more tries - the return has run for more than %d s", reason, BCP_RETURN_MAX_MS / 1000);
            break;
        }
        tries = t;
        if (C.progress) C.progress();   /* (I5) the watchdog sees a return at work */
        /* never a write while another tool's root-owned lock is held: past the deadline this try fails, honestly */
        if (locks_take(fds, lock_end, 1, w, sizeof w)) { snprintf(r->why, sizeof r->why, "%s", w); continue; }
        cs_smu_read(C.root, rb);
        if (C.progress) C.progress();
        reliable = rb->state == COS_OK;
        for (k = 0; k < S.n; k++) {
            int v = 0, have = reliable && cs_co_of(rb, S.core[k], &v), need;
            if (!reliable) {   /* (Task 8 fix round 1, I2) not read: EVERY core of the session goes back to its start value - the core
                                  whose set was in flight among them, on every try, retry and restart (writing a core already at its
                                  start value changes nothing). An excluded core (start value positive) is never written */
                if (S.start[k] > 0) continue;
                need = 1;
            } else need = !have || v != S.start[k] || (S.core[k] == 0 && S.start[k] == 0 && v == 0);   /* V3: an echo reads 0 too */
            if (!need) continue;
            if (S.start[k] > 0) { impossible = S.core[k]; continue; }   /* a positive CO is never sent */
            S.write_core = S.core[k];
            S.write_co = S.start[k];
            /* the record first, before every SMU write. (Task 8 fix round 1, R-A) If it cannot be written, the start value is written
               ANYWAY - the safe direction: the record already on disk (written whole, never half) still names this session, so a later
               start reads the cores and puts back whatever is not at its start value. Said loudly; status: "state not saved" */
            if (rec_write()) {
                if (!recfail) slog(3, "CPU CO return (%s), session %s: the state folder could not be written (disk full?): the start values are "
                                      "written anyway", reason, S.pub);
                recfail = 1;
            }
            if (C.progress) C.progress();   /* (fix round 2, N3) after every record write and every set: a slow driver times 8 of each */
            if (cs_smu_set(C.root, S.core[k], S.start[k], sw, sizeof sw) == CS_NOT_SENT) slog(3, "CPU CO return: Core %d was not sent: %s", S.core[k], sw);
            if (C.progress) C.progress();
            nw++;
        }
        if (nw || !reliable) cs_smu_read(C.root, &r->fin);
        else r->fin = *rb;
        locks_let_go(fds);
        if (C.progress) C.progress();
        d = cs_vec_diff(&r->fin, S.core, S.start, S.n, diff, &r->unconf);
        if (r->fin.state == COS_OK && !d && impossible < 0) { done = 1; co_ok = 1; break; }
        if (r->fin.state != COS_OK) snprintf(r->why, sizeof r->why, "the cores could not be read back reliably (%s)", r->fin.why[0] ? r->fin.why : cs_short(r->fin.state));
        else if (impossible >= 0 && !d) snprintf(r->why, sizeof r->why, "Core %d is not at its start value, which is positive: SRS never writes a positive CO", impossible);
        else {
            size_t l = (size_t)snprintf(r->why, sizeof r->why, "after the return ");
            for (k = 0; k < d && l < sizeof r->why; k++) {
                int v, want = S.start[core_idx(diff[k])];
                if (cs_co_of(&r->fin, diff[k], &v)) l += (size_t)snprintf(r->why + l, sizeof r->why - l, "%sCore %d reads %d (start %d)", k ? ", " : "", diff[k], v, want);
                else l += (size_t)snprintf(r->why + l, sizeof r->why - l, "%sCore %d was not read (start %d)", k ? ", " : "", diff[k], want);
            }
        }
    }
    if (do_co) {
        if (co_ok) snprintf(r->why, sizeof r->why, "the start values are back on every core (read back%s)%s", tries > 1 ? ", after more than one try" : "",
                            r->unconf ? "; " V3_NOTE : "");
        else {
            char tmp[900];
            snprintf(tmp, sizeof tmp, "%s", r->why);
            snprintf(r->why, sizeof r->why, "the start values could NOT be confirmed back (%s); restart the PC to get the BIOS values back", tmp);
        }
        slog(co_ok ? 5 : 3, "CPU CO return (%s), session %s: %s", reason, S.pub, r->why);
    }
after_co:
    if (ext) {
        bd_putf(&kinds, "{\"kind\":\"co\",\"ok\":%s,\"tries\":%d%s}", co_ok ? "true" : "false", tries, do_co ? "" : ",\"skipped\":true");
        if (ext->ret_after_co) d_ok = !ext->ret_after_co(reason, &kinds);
        bd_puts(&kinds, "]");
    }
    r->returned = co_ok && d_ok;
    if (do_co && !co_ok) r->returned = 0;
    if (co_ok && !d_ok) {
        char tmp[900];
        snprintf(tmp, sizeof tmp, "%s", r->why);
        snprintf(r->why, sizeof r->why, "%s; the return of the limits, boost and highest clocks did NOT succeed (see the log); restart the PC to get the BIOS values back", tmp);
    }
    free(last.kinds);
    memset(&last, 0, sizeof last);
    last.have = 1;
    last.ok = r->returned;
    last.unconfirmed = r->unconf;
    last.core0_unconf = r->unconf && S.core0_moved;
    snprintf(last.pub, sizeof last.pub, "%s", S.pub);
    snprintf(last.why, sizeof last.why, "%s", r->why);
    last.at_boot_s = clk_ms(CLOCK_BOOTTIME) / 1000;
    last.unsaved = r->unsaved = recfail;
    if (ext && kinds.b && !kinds.full) last.kinds = strdup(kinds.b);
    bd_buf_free(&kinds);
    if (r->returned) {
        long long mt;
        bs_state_drop(REC_NAME);
        if (!bs_state_mtime(REC_NAME, &mt)) {   /* (fix round 2, N4) it could not be removed (a read-only folder): said, not hidden */
            last.unsaved = r->unsaved = r->unsaved | 2;
            slog(3, "CPU CO return (%s), session %s: %s", reason, S.pub, UNREMOVED_WHY);
        }
        if (ret_failed) slog(5, "CPU CO session %s: its start values are back now; a new session may begin", S.pub);
        ret_failed = 0;   /* (Task 8) the latch holds only until a return succeeds */
        memset(&S, 0, sizeof S);
    } else {
        long long now = clk_ms(CLOCK_MONOTONIC);
        rec_write();   /* the evidence stays: phase "returning" (it may fail again: said already) */
        ret_failed = 1;   /* (fix round 1, I2) no new session until a return succeeds (Task 8) or the PC restarts */
        if (!S.retry_until_ms) S.retry_until_ms = now + BCP_RETRY_FOR_MS;
        if (now < S.retry_until_ms) {   /* (Task 8) the thread tries it again; meanwhile the session takes no request */
            S.state = CP_RETURNING;
            S.next_try_ms = now + C.retry_ms;
            slog(4, "CPU CO session %s: its return is tried again in %d s (every %d s, for at most %lld min after it first failed)", S.pub,
                 (C.retry_ms + 999) / 1000, (C.retry_ms + 999) / 1000, BCP_RETRY_FOR_MS / 60000);
        } else {
            slog(3, "CPU CO SESSION %s: its return is NOT tried again (it failed for %lld min). Its record is kept; restart the PC to get the "
                    "BIOS values back", S.pub, BCP_RETRY_FOR_MS / 60000);
            memset(&S, 0, sizeof S);
        }
    }
    snap_publish();
    free(rb);
}

/* the return's outcome as answer members ("," first unless first): "returned":B,"cores":[...] (,"unconfirmed":[0],"note":...) */
static void ret_json(bd_buf *o, const ret_res *r, int first)
{
    bd_putf(o, "%s\"returned\":%s", first ? "" : ",", r->returned ? "true" : "false");
    cores_json(o, "cores", &r->fin);
    if (r->unconf) { bd_puts(o, ",\"unconfirmed\":[0],\"note\":"); bd_jstr(o, V3_NOTE); }
    if (r->unsaved) { bd_puts(o, ",\"saved\":false,\"saved_why\":"); bd_jstr(o, unsaved_why(r->unsaved)); }
    if (!r->returned) { bd_puts(o, ",\"why\":"); bd_jstr(o, r->why); }
}

/* ------------------------------------------------------------------ the requests */
int bcp_session_check(const bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    if (S.state == CP_NONE || !rq->has_session || strcmp(rq->session, S.token)) {
        bd_error(o, "no-session", "no CPU CO session of that name is open (it ended, or the service or the PC has restarted since)");
        return -1;
    }
    if (ctx->uid != S.uid && ctx->uid != 0) { bd_error(o, "not-yours", "this CPU CO session belongs to another user"); return -1; }
    if (S.state != CP_OPEN) { bd_error(o, "cpu-session-returning", "this CPU CO session is putting the start values back; it takes no more requests"); return -1; }
    S.last_hb_ms = clk_ms(CLOCK_MONOTONIC);   /* a request naming the session counts as its heartbeat */
    S.hb_boot_ms = clk_ms(CLOCK_BOOTTIME);
    return 0;
}

/* (fix round 2) the cores still at the earlier session's test values, as words: "3 (-28), 4 (-24)" or "none" */
static void evidence_text(const int *c, const int *v, int n, char *b, size_t bn)
{
    size_t l = 0;
    int k;
    b[0] = 0;
    if (!n) { snprintf(b, bn, "none"); return; }
    for (k = 0; k < n && l < bn; k++) l += (size_t)snprintf(b + l, bn - l, "%s%d (%d)", k ? ", " : "", c[k], v[k]);
}
/* (fix round 2) the earlier boot's record in full words, before any clear and on every accept_current (cpu_mu held, prev.have) */
static void prev_evidence_log(const char *cores, const char *action)
{
    char lw[60];
    if (prev.r.write_core >= 0) snprintf(lw, sizeof lw, "last write Core %d at %d", prev.r.write_core, prev.r.write_co);
    else snprintf(lw, sizeof lw, "no write named");
    slog(4, "the earlier boot's CPU CO evidence (cpu-co-prev): user id %u, session %s, phase %s, %s; cores still at test values: %s; %s",
         prev.r.uid, prev.r.pub, prev.r.phase, lw, cores, action);
}

static void a_begin(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_cpu_gates g;
    cs_read *st;
    char why[600], msg[900], busy[96], *v;
    int k, tok, overridden = 0, bad = 0, prev_hit = 0, nhit = 0, hitc[CT_MAX_CORES], hitv[CT_MAX_CORES];
    if (!cpu_allowed(&g, o)) return;   /* the agreement and cpu.conf: before anything touches the SMU */
    if (prev_oom) load_prev();   /* (fix round 2, N1) not read for want of memory at the start: read it now ... */
    if (prev_oom) {   /* ... or refuse: it is never taken as "no record" */
        bd_error(o, "busy", "the service could not read the earlier boot's CPU CO record (out of memory); try again");
        return;
    }
    if (!__atomic_load_n(&th_running, __ATOMIC_SEQ_CST)) {   /* (Task 8 fix round 1, M1) fail closed: nothing could time a session out or put its start values back */
        bd_error(o, "busy", "the CPU CO session's watchdog is not running (its thread did not start), so no session begins: nothing could put the "
                            "start values back if the client stopped answering. Restart srs-burnerd");
        return;
    }
    if (ret_failed) {   /* (Task 8: first - a failed return's session stays "returning" while it is tried again) */
        bd_error(o, "cpu-return-failed",
                 latch_untrusted ? "the CPU CO session record in the service's state folder cannot be trusted (its start values are not known), so no "
                                   "new session begins: restart the PC to get the BIOS values back; if the record stays after the restart, remove "
                                   REC_NAME " from the state folder by hand"
                 : S.state == CP_RETURNING ? "the start values of the last CPU CO session are not confirmed back yet: its return is still being tried "
                                             "(status cpu.last_return), so no new session begins; if it does not succeed, restart the PC to get the "
                                             "BIOS values back, then begin again"
                 : "the start values of the last CPU CO session could not be confirmed back in this boot (its record is kept in the state folder), "
                   "so no new session begins: restart the PC to get the BIOS values back, then begin again");
        return;
    }
    if (S.state != CP_NONE) {
        snprintf(msg, sizeof msg, "a CPU CO session is %s (user id %u%s): only one at a time", S.state == CP_OPEN ? "open" : "putting its start values back",
                 S.uid, S.uid == ctx->uid ? ", this user" : "");
        bd_error(o, S.state == CP_OPEN ? "cpu-session-active" : "cpu-session-returning", msg);
        return;
    }
    {   /* (fix round 1, I2) after a return that failed in this boot - or with a record already there - no new session: its "start"
           values would be the left-over ones, and the kept record (the evidence) is never overwritten */
        char *rb = malloc(REC_MAX), rw[300];
        int had = rb ? bs_state_get(REC_NAME, rb, REC_MAX, rw, sizeof rw) : -1;
        free(rb);
        if (had) {
            bd_error(o, "cpu-return-failed", "a CPU CO session's record is still in the service's state folder (its start values may not be back): no "
                                             "new session begins over it: restart the PC to get the BIOS values back, then begin again (if it stays "
                                             "after the restart, remove " REC_NAME " from the state folder by hand)");
            return;
        }
    }
    cs_busy_program(C.root, busy, sizeof busy);   /* Fable N4 of 3.2.0: the service checks by itself, not only the window */
    if (busy[0] && !rq->ignore_smu_tool) {
        snprintf(msg, sizeof msg, "another program that sends SMU commands is running: %s. The driver's command buffer (smu_args) has no lock "
                                  "between programs, so a command of each could mix and change a wrong value. Close it, or begin again with "
                                  "\"ignore_smu_tool\": true if the user chooses to carry on", busy);
        bd_error(o, "smu-tool-running", msg);
        return;
    }
    if (!(st = malloc(sizeof *st))) { bd_error(o, "busy", "out of memory"); return; }
    {
        int reason = CS_WG_READ_ONLY;
        if (!cs_write_gate_r(C.root, st, &reason, why, sizeof why)) {
            /* read-only CPUs fail before any SMU command; a CPU that may be written but whose CO could not be read is
               CS_WG_UNREADABLE (Task 8: a typed reason, no longer the sentence's first words) */
            snprintf(msg, sizeof msg, "%s", why[0] ? why : "this CPU's CO cannot be written");
            bd_error(o, reason == CS_WG_UNREADABLE ? "co-unreadable" : "cpu-read-only", msg);
            free(st);
            return;
        }
    }
    {   /* (Task 8 fix round 1, I1: kexec) a record of an earlier boot proves nothing by itself: a kexec gives a new boot id without
           resetting the CPU. With the reading just taken (no extra SMU command), every core that record had moved off its start value -
           cur, and write_co of a set in flight (phase writing) - must no longer read that test value; for ANY user's begin. Without the
           user's choice (accept_current: warn, don't refuse) begin is refused cpu-co-not-reset and the evidence stays. A damaged record
           moved aside (cpu-co-bad) leaves nothing to compare: it needs the choice too */
        int nr = 0, nrc[CT_MAX_CORES], nrv[CT_MAX_CORES];
        long long bt;
        if (prev.have) {
            const cpu_rec *pr = &prev.r;
            for (k = 0; k < pr->n; k++) {
                /* (fix round 2, N2) write_co in ANY phase: a return only ever records start values, so a write_co that differs
                   from start is a test value - also in phase "returning" when the return wrote nothing */
                int x, t1 = pr->cur[k] != pr->start[k], t2 = pr->write_core == pr->core[k] && pr->write_co != pr->start[k];
                if ((!t1 && !t2) || !cs_co_of(st, pr->core[k], &x)) continue;
                if ((t1 && x == pr->cur[k]) || (t2 && x == pr->write_co)) { nrc[nr] = pr->core[k]; nrv[nr] = x; nr++; }
            }
        }
        bad = !bs_state_mtime(BAD_NAME, &bt) || prev_stuck;
        if (nr && prev.have) {   /* (fix round 2) a user other than the owner who chose accept_current over it in this run */
            int a;
            for (a = 0; a < prev.nack && prev.ack[a] != ctx->uid; a++) ;
            if (a < prev.nack) {
                slog(5, "user id %u: the earlier boot's CPU CO record (session %s) was acknowledged by this user in this run (accept_current): "
                        "not asked again", ctx->uid, prev.r.pub);
                nr = 0;
            }
        }
        if ((nr || bad) && !rq->accept_current) {
            size_t l = 0;
            msg[0] = 0;
            if (nr) {
                l = (size_t)snprintf(msg, sizeof msg, "the CPU still has the last session's test CO values on cores ");
                for (k = 0; k < nr && l < sizeof msg; k++) l += (size_t)snprintf(msg + l, sizeof msg - l, "%s%d", k ? ", " : "", nrc[k]);
                if (l < sizeof msg) l += (size_t)snprintf(msg + l, sizeof msg - l, " - normally a restart puts the BIOS values back; if you copied these "
                                                          "values into the BIOS yourself, choose Continue to keep them as the start values");
            }
            if (bad && l < sizeof msg) l += (size_t)snprintf(msg + l, sizeof msg - l, "%sthe last session's record was damaged, so SRS cannot check the CO "
                                                             "was reset; choose Continue to keep the current values as the start values", nr ? ". Also, " : "");
            if (l < sizeof msg) snprintf(msg + l, sizeof msg - l, " (begin again with \"accept_current\": true)");
            bd_puts(o, "{\"ok\":false,\"error\":");
            bd_jstr(o, msg);
            bd_puts(o, ",\"code\":\"cpu-co-not-reset\",\"not_reset\":[");
            for (k = 0; k < nr; k++) bd_putf(o, "%s{\"core\":%d,\"co\":%d}", k ? "," : "", nrc[k], nrv[k]);
            bd_putf(o, "],\"record_damaged\":%s}\n", bad ? "true" : "false");
            evidence_text(nrc, nrv, nr, why, sizeof why);
            snprintf(ctx->log, sizeof ctx->log, "user %u: CPU CO session not begun (cpu-co-not-reset): %s%s", ctx->uid, why,
                     bad ? "; the earlier record was damaged" : "");
            free(st);
            return;
        }
        if (nr || bad) {
            overridden = 1;
            prev_hit = nr > 0;
            nhit = nr;
            for (k = 0; k < nr; k++) { hitc[k] = nrc[k]; hitv[k] = nrv[k]; }
            slog(4, "user id %u chose to keep the current CO values as the start values (accept_current): %d core(s) read the earlier session's "
                    "test values%s", ctx->uid, nr, bad ? "; the earlier record was damaged, so nothing could be checked" : "");
        }
    }
    memset(&S, 0, sizeof S);
    bs_new_hex(S.token, BD_TOKEN_LEN / 2, &tok);
    if (tok) bs_new_hex(S.pub, BS_PUB_LEN / 2, &tok);
    if (!tok) { memset(&S, 0, sizeof S); free(st); bd_error(o, "busy", "the service could not make a session name (no random numbers); try again"); return; }
    S.state = CP_OPEN;
    S.uid = ctx->uid;
    S.floor = g.floor;
    if (rq->has_co_floor && rq->co_floor > S.floor) S.floor = rq->co_floor;   /* a request can only make it stricter */
    S.cap = 0;
    S.n = st->n;
    for (k = 0; k < st->n; k++) { S.core[k] = st->core[k]; S.start[k] = S.cur[k] = st->co[k]; }
    snprintf(S.phase, sizeof S.phase, "open");
    S.write_core = -1;
    S.core0_moved = 0;
    S.last_hb_ms = clk_ms(CLOCK_MONOTONIC);
    S.hb_boot_ms = clk_ms(CLOCK_BOOTTIME);
    snprintf(S.tools, sizeof S.tools, "%s", busy);
    if (rec_write()) {
        memset(&S, 0, sizeof S);
        free(st);
        bd_error(o, "state-unwritable", "the CPU CO session's record could not be written to the service's state folder; without it no CO "
                                        "is written (a restart could not put the start values back). Nothing was changed");
        return;
    }
    if (prev.have) {   /* (fix round 2, the ruled rule) the evidence is logged in full before any clear and on every accept_current.
                          The owner's begin clears it (with accept_current when cores still read test values); root's accept_current
                          clears it; another user's accept_current begins but KEEPS it (the owner's evidence), acknowledged in memory */
        char ev[300], act[120];
        int clear = 0;
        evidence_text(hitc, hitv, prev_hit ? nhit : 0, ev, sizeof ev);
        if (prev_hit && (prev.r.uid == ctx->uid || ctx->uid == 0)) {
            clear = 1;
            snprintf(act, sizeof act, "cleared: user id %u chose accept_current", ctx->uid);
        } else if (prev_hit) {
            if (prev.nack < 8) prev.ack[prev.nack++] = ctx->uid;
            snprintf(act, sizeof act, "kept: user id %u chose accept_current (the record stays its owner's evidence)", ctx->uid);
        } else if (prev.r.uid == ctx->uid) {
            clear = 1;
            snprintf(act, sizeof act, "cleared: user id %u has begun a new session", ctx->uid);
        }
        if (prev_hit || clear) prev_evidence_log(ev, act);
        if (clear) {
            bs_state_drop(PREV_NAME);
            free(prev.text);
            memset(&prev, 0, sizeof prev);
        }
    }
    if (overridden && bad) {   /* (fix round 1) the damaged record's choice is made */
        bs_state_drop(BAD_NAME);
        if (prev_stuck) { bs_state_drop(PREV_NAME); prev_stuck = 0; }   /* (fix round 2, N1) the unusable cpu-co-prev that could not move */
    }
    bd_puts(o, "{\"ok\":true,\"result\":{\"session\":");
    bd_jstr(o, S.token);
    bd_puts(o, ",\"id\":");
    bd_jstr(o, S.pub);
    bd_putf(o, ",\"floor\":%d,\"cap\":%d,\"start\":[", S.floor, S.cap);
    for (k = 0; k < S.n; k++) bd_putf(o, "%s{\"core\":%d,\"co\":%d}", k ? "," : "", S.core[k], S.start[k]);
    bd_puts(o, "],\"smu_tools\":");
    if (S.tools[0]) bd_jstr(o, S.tools); else bd_puts(o, "null");
    snap_publish();
    bd_puts(o, ",\"kept_on_disk\":true");
    if (ext && ext->begin) ext->begin(ctx, rq, o);
    bd_puts(o, "}}\n");
    if ((v = malloc(CT_MAX_CORES * 12 + 16))) {
        vec_text(v, CT_MAX_CORES * 12 + 16, S.core, S.start, S.n);
        snprintf(ctx->log, sizeof ctx->log, "user %u: CPU CO session begun (id %s): floor %d, cap %d, start values %.400s; SMU programs running: %s",
                 ctx->uid, S.pub, S.floor, S.cap, v, S.tools[0] ? S.tools : "none");
        if (S.tools[0]) snprintf(ctx->log + strlen(ctx->log), sizeof ctx->log - strlen(ctx->log), " (the user chose to carry on)");
        free(v);
    }
    free(st);
}

/* names in now that are not in had ("ZenTune, RyzenAdj"): the new ones, in out */
static void new_tools(const char *now, const char *had, char *out, size_t n)
{
    char b[96], *tok, *sv = NULL;
    out[0] = 0;
    snprintf(b, sizeof b, "%s", now);
    for (tok = strtok_r(b, ",", &sv); tok; tok = strtok_r(NULL, ",", &sv)) {
        const char *p = had;
        size_t l;
        int found = 0;
        while (*tok == ' ') tok++;
        l = strlen(tok);
        while (p && *p) {   /* an exact name of the list had */
            while (*p == ' ' || *p == ',') p++;
            if (!strncmp(p, tok, l) && (p[l] == 0 || p[l] == ',')) { found = 1; break; }
            p = strchr(p, ',');
        }
        if (!found && strlen(out) + l + 3 < n) snprintf(out + strlen(out), n - strlen(out), "%s%s", out[0] ? ", " : "", tok);
    }
}

static void a_set(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_cpu_gates g;
    cs_read *rb;
    ret_res *rr;
    int fds[8], diff[CT_MAX_CORES], want[CT_MAX_CORES], k, fl, co = rq->co_value, core = rq->co_core, rc, d = 0, unconf = 0, old_wc, old_wv;
    char msg[1600], why[600], sw[300], busy[96], newp[96], old_phase[12];
    const char *code;
    if (bcp_session_check(ctx, rq, o)) return;
    if (!cpu_allowed(&g, o)) return;   /* the agreement may have been taken back since begin */
    if ((k = core_idx(core)) < 0) {
        snprintf(msg, sizeof msg, "this CPU has no Core %d in this session (Core %d to %d)", core, S.core[0], S.core[S.n - 1]);
        bd_error(o, "no-such-core", msg);
        return;
    }
    fl = S.floor > g.floor ? S.floor : g.floor;   /* cpu.conf made stricter since begin: that counts too */
    if (S.start[k] > 0) {
        snprintf(msg, sizeof msg, "Core %d's start value is +%d (positive): such a core is excluded - SRS never writes it", core, S.start[k]);
        bd_error(o, "outside-limits", msg);
        return;
    }
    if (co > 0) { snprintf(msg, sizeof msg, "CO %+d: a positive CO is never written", co); bd_error(o, "outside-limits", msg); return; }
    if (co != S.start[k] && (co < fl || co > S.cap)) {
        snprintf(msg, sizeof msg, "CO %d for Core %d is outside this session's limits (%d to %d); only the core's start value (%d) may be written "
                                  "outside them", co, core, fl, S.cap, S.start[k]);
        bd_error(o, "outside-limits", msg);
        return;
    }
    cs_busy_program(C.root, busy, sizeof busy);
    new_tools(busy, S.tools, newp, sizeof newp);
    if (newp[0]) {
        if (!rq->ignore_smu_tool) {
            snprintf(msg, sizeof msg, "another program that sends SMU commands has started since the session began: %s. The driver's command "
                                      "buffer (smu_args) has no lock between programs, so a command of each could mix and change a wrong value. "
                                      "Close it, or send the set again with \"ignore_smu_tool\": true if the user chooses to carry on", newp);
            bd_error(o, "smu-tool-new", msg);
            return;
        }
        if (strlen(S.tools) + strlen(newp) + 3 < sizeof S.tools)
            snprintf(S.tools + strlen(S.tools), sizeof S.tools - strlen(S.tools), "%s%s", S.tools[0] ? ", " : "", newp);
        slog(4, "CPU CO session %s: %s started; the user chose to carry on", S.pub, newp);
    }
    if (!(rb = malloc(sizeof *rb))) { bd_error(o, "busy", "out of memory"); return; }
    if (locks_take(fds, clk_ms(CLOCK_MONOTONIC) + BCP_TOOL_WAIT_MS, 0, why, sizeof why)) {
        snprintf(msg, sizeof msg, "%s. Try again when it has finished", why);
        bd_error(o, "smu-tool-locked", msg);
        free(rb);
        return;
    }
    if (__atomic_load_n(&stop_req, __ATOMIC_SEQ_CST)) {   /* (Task 8) the service began to stop while this set waited: nothing is sent */
        locks_let_go(fds);
        free(rb);
        bd_error(o, "busy", "srs-burnerd is stopping: nothing was sent; the CPU CO session and its record stay as they are");
        return;
    }
    snprintf(old_phase, sizeof old_phase, "%s", S.phase);
    old_wc = S.write_core;
    old_wv = S.write_co;
    snprintf(S.phase, sizeof S.phase, "writing");
    S.write_core = core;
    S.write_co = co;
    if (rec_write()) {   /* the record first: if it cannot be written, nothing is sent */
        snprintf(S.phase, sizeof S.phase, "%s", old_phase);
        S.write_core = old_wc;
        S.write_co = old_wv;
        locks_let_go(fds);
        free(rb);
        bd_error(o, "state-unwritable", "the CPU CO session's record could not be written to the service's state folder; without it no CO is "
                                        "written. Nothing was sent");
        return;
    }
    S.co_touched = 1;
    if (core == 0 && co != S.start[core_idx(0)]) S.core0_moved = 1;   /* before the send: a set that gets no answer may have been written */
    rc = cs_smu_set(C.root, core, co, sw, sizeof sw);
    rb->state = COS_UNREAD;
    if (rc != CS_NOT_SENT) cs_smu_read(C.root, rb);   /* after anything but "not sent": read EVERY core back */
    locks_let_go(fds);
    for (k = 0; k < S.n; k++) want[k] = S.core[k] == core ? co : S.cur[k];
    if (rc != CS_NOT_SENT) d = cs_vec_diff(rb, S.core, want, S.n, diff, &unconf);
    if (!rc && rb->state == COS_OK && !d) {   /* a match (core 0 at 0 read as 0 is neither: "not confirmed") */
        S.cur[core_idx(core)] = co;
        snprintf(S.phase, sizeof S.phase, "applied");
        snap_publish();
        if (rec_write()) slog(3, "CPU CO session %s: Core %d is at %d, but the record could not say so (a restart would see phase \"writing\")", S.pub, core, co);
        bd_putf(o, "{\"ok\":true,\"result\":{\"core\":%d,\"co\":%d", core, co);
        cores_json(o, "readback", rb);
        if (unconf) { bd_puts(o, ",\"unconfirmed\":[0],\"note\":"); bd_jstr(o, V3_NOTE); }
        bd_puts(o, "}}\n");
        snprintf(ctx->log, sizeof ctx->log, "user %u: CPU CO Core %d set to %d; every core read back as expected%s", ctx->uid, core, co,
                 unconf ? " (core 0 reads 0: not confirmed)" : "");
        free(rb);
        return;
    }
    /* a safety stop: the session ends and the start values go back at once */
    if (rc) {
        code = "write-failed";
        snprintf(msg, sizeof msg, "the set of Core %d to %d failed: %s", core, co, sw[0] ? sw : "an error");
    } else if (rb->state != COS_OK) {
        code = "readback-mismatch";
        snprintf(msg, sizeof msg, "after the set of Core %d to %d the cores could not be read back reliably (%s)", core, co, rb->why[0] ? rb->why : cs_short(rb->state));
    } else {
        size_t l;
        code = "readback-mismatch";
        l = (size_t)snprintf(msg, sizeof msg, "after the set of Core %d to %d the read-back does not match:", core, co);
        for (k = 0; k < d && l < sizeof msg; k++) {
            int v = 0;
            cs_co_of(rb, diff[k], &v);
            l += (size_t)snprintf(msg + l, sizeof msg - l, "%s Core %d reads %d (want %d)", k ? "," : "", diff[k], v, want[core_idx(diff[k])]);
        }
    }
    if (!(rr = malloc(sizeof *rr))) { bd_error(o, code, msg); free(rb); return; }
    {
        int dcore[CT_MAX_CORES], dwant[CT_MAX_CORES], dgot[CT_MAX_CORES], dhave[CT_MAX_CORES], nd = 0, i;
        char tail[1100];
        if (rc == CS_NOT_SENT) d = 0;   /* nothing reached the SMU: no core is named as differing */
        for (i = 0; i < d; i++) {
            dcore[nd] = diff[i];
            dwant[nd] = want[core_idx(diff[i])];
            dhave[nd] = cs_co_of(rb, diff[i], &dgot[nd]);
            nd++;
        }
        ret_start(code, rr);
        snprintf(tail, sizeof tail, ". The CPU CO session has ended. %s", rr->returned ? "The start values are back on every core (read back)" : rr->why);
        if (strlen(msg) + strlen(tail) < sizeof msg) strcat(msg, tail);
        o->n = 0;
        o->full = 0;
        bd_puts(o, "{\"ok\":false,\"error\":");
        bd_jstr(o, msg);
        bd_puts(o, ",\"code\":");
        bd_jstr(o, code);
        ret_json(o, rr, 0);
        bd_puts(o, ",\"differs\":[");
        for (i = 0; i < nd; i++) {
            bd_putf(o, "%s{\"core\":%d,\"want\":%d,\"got\":", i ? "," : "", dcore[i], dwant[i]);
            if (dhave[i]) bd_putf(o, "%d}", dgot[i]); else bd_puts(o, "null}");
        }
        bd_puts(o, "]}\n");
        snprintf(ctx->log, sizeof ctx->log, "user %u: CPU CO Core %d to %d: %s; the session ended, the start values %s", ctx->uid, core, co, code,
                 rr->returned ? "are back" : "are NOT confirmed back (restart the PC)");
    }
    free(rr);
    free(rb);
}

static void a_heartbeat(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    if (bcp_session_check(ctx, rq, o)) return;
    if (S.hb_boot_ms - S.saved_hb_boot_ms >= HB_SAVE_MS) rec_write();   /* on disk at most every minute */
    bd_puts(o, "{\"ok\":true,\"result\":{\"state\":\"open\"}}\n");
}

static void a_end(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    ret_res *rr;
    char pub[BS_PUB_LEN + 1];
    if (bcp_session_check(ctx, rq, o)) return;
    if (!(rr = malloc(sizeof *rr))) { bd_error(o, "busy", "out of memory"); return; }
    snprintf(pub, sizeof pub, "%s", S.pub);
    ret_start("its client ended the session", rr);
    bd_puts(o, "{\"ok\":true,\"result\":{");
    ret_json(o, rr, 1);
    bd_puts(o, "}}\n");
    snprintf(ctx->log, sizeof ctx->log, "user %u: CPU CO session %s ended by its client: %.500s", ctx->uid, pub, rr->why);
    free(rr);
}

/* (Task 8) a request naming the open session counts as its heartbeat when it ENDS too (cpu_mu held): a set may wait 5 s for
   another tool's lock, longer than a short heartbeat time - the watchdog must not take that wait for a silent client */
static void hb_at_end(const bd_ctx *ctx, const bd_request *rq)
{
    if (S.state != CP_OPEN || !rq->has_session || strcmp(rq->session, S.token) || (ctx->uid != S.uid && ctx->uid != 0)) return;
    S.last_hb_ms = clk_ms(CLOCK_MONOTONIC);
    S.hb_boot_ms = clk_ms(CLOCK_BOOTTIME);
}

void bcp_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    mu_lock();
    if (stopping || __atomic_load_n(&stop_req, __ATOMIC_SEQ_CST))
        bd_error(o, "busy", "srs-burnerd is stopping; the CPU CO session and its record stay as they are (ask again when it has started)");
    else if (rq->method == BDM_CPU_SESSION_BEGIN) a_begin(ctx, rq, o);
    else if (rq->method == BDM_CPU_SET) a_set(ctx, rq, o);
    else if (rq->method == BDM_CPU_HEARTBEAT) a_heartbeat(ctx, rq, o);
    else a_end(ctx, rq, o);
    hb_at_end(ctx, rq);
    mu_unlock();
}

void bcp_dispatch_ext(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    mu_lock();
    if (stopping || __atomic_load_n(&stop_req, __ATOMIC_SEQ_CST))
        bd_error(o, "busy", "srs-burnerd is stopping; the CPU CO session and its record stay as they are (ask again when it has started)");
    else if (!bcp_session_check(ctx, rq, o)) {
        if (ext && ext->dispatch) ext->dispatch(ctx, rq, o);
        else bd_error(o, "not-supported", "this srs-burnerd has no handler for that CPU request");
        hb_at_end(ctx, rq);
    }
    mu_unlock();
}

void bcp_return_now(const char *reason)
{
    int locked = !mu_mine;
    if (locked) mu_lock();
    if (S.state == CP_OPEN && !stopping) {   /* (Task 8: while the service exits, the session and its record stay for the next start) */
        ret_res *rr = malloc(sizeof *rr);
        if (rr) { ret_start(reason ? reason : "a safety stop", rr); free(rr); }
        else slog(3, "CPU CO return (%s): out of memory; the start values were NOT put back", reason ? reason : "a safety stop");
    }
    if (locked) mu_unlock();
}

/* ------------------------------------------------------------------ (Task 8) the start: the records of the state folder */
/* prev from a trusted record (r) and its text; the time from the record's last change (rename keeps it) */
static void prev_set(const cpu_rec *r, const char *text)
{
    long long mt;
    struct tm tm;
    time_t t;
    free(prev.text);
    memset(&prev, 0, sizeof prev);
    prev.have = 1;
    prev.r = *r;
    prev.text = strdup(text);
    if (!bs_state_mtime(PREV_NAME, &mt) && (t = (time_t)mt) > 0 && gmtime_r(&t, &tm))
        strftime(prev.time, sizeof prev.time, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

/* an earlier boot's record already kept as cpu-co-prev (an earlier start of the service in this boot moved it) */
/* (fix round 2, N1) never "no record" when it is not known: an unusable cpu-co-prev (owner, mode, NUL, too long, a refused line) is
   moved to cpu-co-bad, which begin gates with accept_current; when it cannot be moved it gates begin the same way (prev_stuck);
   out of memory leaves prev_oom, and begin reads it again or refuses "try again" */
static void load_prev(void)
{
    char *buf = malloc(REC_MAX), why[300] = "";
    cpu_rec *r = malloc(sizeof *r);
    int g;
    prev_oom = 0;
    if (!buf || !r) {
        prev_oom = 1;
        slog(3, "out of memory reading the earlier boot's CPU CO record %s: no CPU CO session begins until it is read", PREV_NAME);
    } else if ((g = bs_state_get(PREV_NAME, buf, REC_MAX, why, sizeof why)) < 0 || (g > 0 && rec_parse(buf, r, why, sizeof why))) {
        if (bs_state_rename(PREV_NAME, BAD_NAME)) {
            prev_stuck = 1;
            slog(3, "the earlier boot's CPU CO record %s cannot be used (%s), and it could not be moved to %s (%s): the next begin needs the "
                    "user's choice (accept_current)", PREV_NAME, why, BAD_NAME, strerror(errno));
        } else
            slog(4, "the earlier boot's CPU CO record %s cannot be used (%s): it is moved aside to %s; the next begin needs the user's choice "
                    "(accept_current), since nothing can be compared", PREV_NAME, why, BAD_NAME);
    } else if (g > 0) prev_set(r, buf);
    free(buf);
    free(r);
}

/* the boot's id on a record's "boot = " line, read loosely from a record that is not trusted as a whole: 1 = found (b) */
static int loose_boot(const char *text, char *b, size_t n)
{
    const char *p = !strncmp(text, "boot = ", 7) ? text : strstr(text, "\nboot = ");
    size_t l;
    if (!p) return 0;
    p += *p == '\n' ? 8 : 7;
    l = strcspn(p, "\n");
    if (l < 8 || l >= n || strspn(p, "0123456789abcdef-") < l) return 0;
    memcpy(b, p, l);
    b[l] = 0;
    return 1;
}

/* a record that cannot be trusted (text NULL: not even read). Never a session, never dropped while it may be this boot's */
static void load_untrusted(const char *text, const char *why)
{
    char b[64];
    if (text && loose_boot(text, b, sizeof b) && strcmp(b, bs_boot_id())) {   /* its boot line names an earlier boot */
        if (bs_state_rename(REC_NAME, BAD_NAME))
            slog(3, "a CPU CO session record of an earlier boot cannot be trusted (%s), and it could not be moved aside (%s): it is left as it "
                    "is, so no CPU CO session begins until it is removed (the state folder, %s)", why, strerror(errno), REC_NAME);
        else
            slog(3, "a CPU CO session record of an earlier boot cannot be trusted (%s): it is moved aside to %s and not shown. Nothing is "
                    "written now; since SRS cannot check against it whether the CO was reset, the next begin needs the user's choice "
                    "(accept_current)", why, BAD_NAME);
        return;
    }
    ret_failed = 1;
    latch_untrusted = 1;
    {   /* (fix round 1, M2) said in status too: last_return, not ok, with the record's public id when it can be read loosely */
        const char *p = text ? (!strncmp(text, "pub = ", 6) ? text : strstr(text, "\npub = ")) : NULL;
        memset(&last, 0, sizeof last);
        last.have = 1;
        if (p && (p += *p == '\n' ? 7 : 6) && strspn(p, "0123456789abcdef") == BS_PUB_LEN && (p[BS_PUB_LEN] == '\n' || !p[BS_PUB_LEN]))
            memcpy(last.pub, p, BS_PUB_LEN);
        snprintf(last.why, sizeof last.why, "the CPU CO session record cannot be trusted (%s): its start values are not known and nothing is put back "
                 "from it. Restart the PC to get the BIOS values back; if the record stays after the restart, remove %s from the state folder "
                 "by hand", why, REC_NAME);
        last.at_boot_s = clk_ms(CLOCK_BOOTTIME) / 1000;
    }
    slog(3, "THE CPU CO SESSION RECORD cannot be trusted (%s), and it may be of this boot: it is left as it is, no start value is put back "
            "from it and no CPU CO session begins. Restart the PC to get the BIOS values back (if it stays after the restart, remove %s from "
            "the state folder by hand)", why, REC_NAME);
}

/* an earlier boot's record (trusted): the PC went down while SRS had changed a CO. Kept as cpu-co-prev - never a write; (fix round 1,
   I1) the next begin checks that the cores no longer read its test values (a kexec does not reset the CPU) */
static void load_earlier(const cpu_rec *r, const char *text)
{
    int had = prev.have;
    if (bs_state_rename(REC_NAME, PREV_NAME)) {
        slog(3, "a CPU CO session record of an earlier boot could not be moved to %s (%s): it is left as it is, so no CPU CO session begins "
                "until it is removed (the state folder, %s)", PREV_NAME, strerror(errno), REC_NAME);
        return;
    }
    prev_set(r, text);
    if (r->write_core >= 0)
        slog(4, "the PC went down while SRS had changed a CPU CO value: session %s of user id %u (an earlier boot), Core %d at %d (phase %s)%s. "
                "The PC restarted; SRS checks at the next begin that the values are back (nothing is written now). Kept as %s and shown in "
                "status (earlier_boot) until a new CPU CO session begins", r->pub, r->uid, r->write_core, r->write_co, r->phase, had ? "; it replaces the older one" : "",
             PREV_NAME);
    else
        slog(4, "a CPU CO session of user id %u (session %s) was open when the PC went down (an earlier boot); no CO had been written yet. "
                "Kept as %s and shown in status (earlier_boot); SRS checks at the next begin%s", r->uid, r->pub, PREV_NAME, had ? "; it replaces the older one" : "");
    if (ext && ext->load) ext->load(0);
}

/* this boot's record (trusted): the session goes on */
static void load_same(const cpu_rec *r)
{
    int k;
    memset(&S, 0, sizeof S);
    S.state = strcmp(r->phase, "returning") ? CP_OPEN : CP_RETURNING;
    snprintf(S.token, sizeof S.token, "%s", r->token);
    snprintf(S.pub, sizeof S.pub, "%s", r->pub);
    S.uid = r->uid;
    S.floor = r->floor;
    S.cap = r->cap;
    S.n = r->n;
    for (k = 0; k < r->n; k++) {
        S.core[k] = r->core[k];
        S.start[k] = r->start[k];
        S.cur[k] = r->cur[k];
        if (r->cur[k] != r->start[k]) S.co_touched = 1;
        if (r->core[k] == 0 && (r->cur[k] != r->start[k] || (r->write_core == 0 && r->write_co != r->start[k]))) S.core0_moved = 1;
    }
    if (r->write_core >= 0) S.co_touched = 1;   /* (M8) a write was named: the return's CO pass is never skipped */
    snprintf(S.phase, sizeof S.phase, "%s", r->phase);
    S.write_core = r->write_core;
    S.write_co = r->write_co;
    S.hb_boot_ms = S.saved_hb_boot_ms = r->hb_boot_ms;
    snprintf(S.tools, sizeof S.tools, "%s", r->tools);
    S.last_hb_ms = clk_ms(CLOCK_MONOTONIC);   /* its client has the heartbeat time to answer */
    if (S.state == CP_RETURNING) {
        ret_failed = 1;   /* until the return succeeds */
        S.next_try_ms = S.last_hb_ms;   /* at once (the thread) */
        slog(4, "a CPU CO session of user id %u (session %s) was putting its start values back when srs-burnerd stopped (or its return had "
                "failed): its return is tried again now", S.uid, S.pub);
    } else
        slog(4, "a CPU CO session of user id %u (session %s) was open when srs-burnerd stopped. It goes on: if its client does not answer within "
                "%d s, its start values are put back", S.uid, S.pub, C.hb_ms / 1000 > 0 ? C.hb_ms / 1000 : 1);
    if (ext && ext->load) ext->load(1);
}

void bcp_load(void)
{
    char *buf, why[300] = "";
    cpu_rec *r;
    int g;
    if (!C.configured) return;
    mu_lock();
    load_prev();
    buf = malloc(REC_MAX);
    r = malloc(sizeof *r);
    if (!buf || !r) {
        ret_failed = 1;   /* fail closed: what the record says is not known */
        slog(3, "out of memory at the start: the CPU CO session record is not read, and no CPU CO session begins");
    } else if ((g = bs_state_get(REC_NAME, buf, REC_MAX, why, sizeof why))) {
        if (!bs_boot_id()[0]) {   /* never taken for an earlier boot: it stays, and begin refuses over it */
            slog(3, "a CPU CO session record is in the state folder, but this boot's id cannot be read: it is left as it is, nothing is "
                    "written, and no CPU CO session begins");
        } else if (g < 0 || rec_parse(buf, r, why, sizeof why)) load_untrusted(g > 0 ? buf : NULL, why);
        else if (strcmp(r->boot, bs_boot_id())) load_earlier(r, buf);
        else load_same(r);
    }
    snap_publish();
    mu_unlock();
    free(buf);
    free(r);
}

/* ------------------------------------------------------------------ (release ruling 2026-12-10) --remove: a bounded return first */
int bcp_session_loaded(void)
{
    int r;
    if (!C.configured) return 0;
    mu_lock();
    r = S.state != CP_NONE;
    mu_unlock();
    return r;
}

int bcp_remove_return(int max_ms, char *why, size_t wn, int *flags)
{
    static ret_res rr;              /* (the removing process's only caller, under cpu_mu) */
    long long end = clk_ms(CLOCK_MONOTONIC) + (max_ms > 0 ? max_ms : 30000);
    int tries = 0, ok;
    if (wn) why[0] = 0;
    if (flags) *flags = 0;
    if (!C.configured) return 0;
    mu_lock();
    if (S.state == CP_NONE) { mu_unlock(); return 0; }   /* no session of this boot (an earlier boot's record is only evidence: never written) */
    for (;;) {
        /* a try under way always ends (it is never cut off half-way: each try is bounded by the return's own limits); no NEW try
           begins after the deadline */
        tries++;
        ret_start(tries == 1 ? "srs-burnerd --remove (the service is removed)" : "srs-burnerd --remove, tried again", &rr);
        if (S.state == CP_NONE || clk_ms(CLOCK_MONOTONIC) + 1000 >= end) break;
        mu_unlock();
        {
            struct timespec nap = { 1, 0 };
            nanosleep(&nap, NULL);
        }
        mu_lock();
        if (S.state == CP_NONE) break;
    }
    ok = S.state == CP_NONE && last.have && last.ok;
    if (flags) *flags = (ok && last.unconfirmed ? 1 : 0) | (ok && (last.unsaved & 2) ? 2 : 0);   /* (review M-c) core 0 not confirmed; record left */
    if (!ok && wn) snprintf(why, wn, "%s", last.why[0] ? last.why : rr.why[0] ? rr.why : "the start values could not be confirmed back");
    if (!ok && S.state != CP_NONE) memset(&S, 0, sizeof S);   /* (the record stays on disk as the evidence; --remove says what it does with it) */
    mu_unlock();
    return ok ? 1 : -1;
}

/* ------------------------------------------------------------------ (Task 8) the watchdog's thread */
static pthread_t th;
static const char *soon;            /* bcp_return_soon's reason (atomic) */

void bcp_return_soon(const char *reason) { __atomic_store_n(&soon, reason ? reason : "a safety stop", __ATOMIC_SEQ_CST); }

static void *cpu_main(void *arg)
{
    static ret_res rr;              /* (this thread's only, under cpu_mu: a return never fails for want of memory here) */
    (void)arg;
    while (!__atomic_load_n(&th_stop, __ATOMIC_SEQ_CST)) {
        struct timespec nap = { 0, 100 * 1000000L };
        const char *why_soon = __atomic_exchange_n(&soon, NULL, __ATOMIC_SEQ_CST);
        long long now;
        mu_lock();
        if (__atomic_load_n(&th_stop, __ATOMIC_SEQ_CST) || __atomic_load_n(&stop_req, __ATOMIC_SEQ_CST)) {   /* (fix round 1, M3) a
                stop came while this thread waited for cpu_mu: no new return begins during the stop */
            mu_unlock();
            break;
        }
        now = clk_ms(CLOCK_MONOTONIC);
        if (S.state == CP_OPEN && why_soon) ret_start(why_soon, &rr);
        else if (S.state == CP_OPEN && now - S.last_hb_ms > C.hb_ms) {
            char reason[80];
            int s = C.hb_ms / 1000 > 0 ? C.hb_ms / 1000 : 1;
            snprintf(reason, sizeof reason, "its client sent no heartbeat for %d s", s);
            slog(4, "the client of CPU CO session %s (user id %u) stopped answering (no heartbeat for %d s): its start values are put back now",
                 S.pub, S.uid, s);
            ret_start(reason, &rr);
        } else if (S.state == CP_RETURNING && now >= S.next_try_ms) {
            slog(5, "CPU CO session %s: its return is tried again now", S.pub);
            ret_start("the return tried again", &rr);
        }
        mu_unlock();
        nanosleep(&nap, NULL);
    }
    return NULL;
}

int bcp_start_thread(void)
{
    if (__atomic_load_n(&th_running, __ATOMIC_SEQ_CST)) return 0;
    __atomic_store_n(&th_stop, 0, __ATOMIC_SEQ_CST);
    if (pthread_create(&th, NULL, cpu_main, NULL)) return -1;
    __atomic_store_n(&th_running, 1, __ATOMIC_SEQ_CST);
    return 0;
}

void bcp_stop_thread(void)
{
    __atomic_store_n(&stop_req, 1, __ATOMIC_SEQ_CST);   /* first: a set still waiting for a tool's lock sends nothing */
    if (__atomic_load_n(&th_running, __ATOMIC_SEQ_CST)) {
        __atomic_store_n(&th_stop, 1, __ATOMIC_SEQ_CST);
        pthread_join(th, NULL);   /* (never with cpu_mu held: a return that runs now ends first) */
        __atomic_store_n(&th_running, 0, __ATOMIC_SEQ_CST);
    }
    /* then a CPU request that a connection's thread runs now (a set, a return) ends too - it is never cut off half-way by the
       exit - and every later one is refused (cpu_mu is taken only after the join) */
    mu_lock();
    stopping = 1;
    mu_unlock();
}

/* ------------------------------------------------------------------ status */
static void vec_json(bd_buf *o, const char *key, const int *core, const int *v, int n)
{
    int k;
    bd_putf(o, ",\"%s\":[", key);
    for (k = 0; k < n; k++) bd_putf(o, "%s{\"core\":%d,\"co\":%d}", k ? "," : "", core[k], v[k]);
    bd_puts(o, "]");
}

void bcp_status_json(bd_buf *o, unsigned uid)
{
    bd_cpu_gates g;
    char wwhy[400] = "";
    char *ptext = NULL;
    int k, wok = 0, phave;
    gates_get(&g);
    /* (Task 8) the CPU's write gate WITHOUT the reading: no SMU command (not configured: read-only, nothing is read) */
    if (C.configured) wok = cs_write_static(C.root, wwhy, sizeof wwhy);
    else snprintf(wwhy, sizeof wwhy, "the CPU part of srs-burnerd is not set up");
    pthread_mutex_lock(&snap_mu);   /* (fix round 1, I5) the snapshot only: never cpu_mu, so status never waits for a return */
    bd_putf(o, ",\"cpu\":{\"agreement\":%d,\"floor\":%d,\"floor_source\":", g.agreement, g.floor);
    bd_jstr(o, g.floor_source);
    bd_puts(o, ",\"write\":");
    bd_jstr(o, wok ? "ok" : "read-only");
    bd_puts(o, ",\"write_why\":");
    bd_jstr(o, wok ? "" : wwhy);
    if (snap.state == CP_NONE) bd_puts(o, ",\"session\":null");
    else {
        bd_puts(o, ",\"session\":{\"state\":");
        bd_jstr(o, snap.state == CP_OPEN ? "open" : "returning");
        bd_putf(o, ",\"uid\":%u,\"id\":", snap.uid);
        bd_jstr(o, snap.pub);
        bd_putf(o, ",\"floor\":%d,\"cap\":%d,\"cores\":[", snap.floor, snap.cap);
        for (k = 0; k < snap.n; k++) bd_putf(o, "%s{\"core\":%d,\"start\":%d,\"cur\":%d}", k ? "," : "", snap.core[k], snap.start[k], snap.cur[k]);
        bd_puts(o, "]}");
    }
    if (!snap.have) bd_puts(o, ",\"last_return\":null");
    else {
        bd_puts(o, ",\"last_return\":{\"id\":");
        bd_jstr(o, snap.lpub);
        bd_putf(o, ",\"ok\":%s,\"why\":", snap.ok ? "true" : "false");
        bd_jstr(o, snap.why);
        bd_putf(o, ",\"at_boot_s\":%lld", snap.at_boot_s);
        if (snap.unconfirmed) { bd_puts(o, ",\"unconfirmed\":[0],\"note\":"); bd_jstr(o, V3_NOTE); }
        bd_putf(o, ",\"core0_unconfirmed\":%s", snap.core0_unconf ? "true" : "false");   /* additive (protocol minor unchanged) */
        if (snap.unsaved) { bd_puts(o, ",\"saved\":false,\"saved_why\":"); bd_jstr(o, unsaved_why(snap.unsaved)); }
        if (snap.kinds) { bd_puts(o, ",\"kinds\":"); bd_puts(o, snap.kinds); }
        bd_puts(o, "}");
    }
    if (!(phave = snap.prev.have)) bd_puts(o, ",\"earlier_boot\":null");
    else {   /* (Task 8) the crash evidence: an earlier boot's record */
        const cpu_rec *r = &snap.prev.r;
        bd_puts(o, ",\"earlier_boot\":{\"boot\":");
        bd_jstr(o, r->boot);
        bd_putf(o, ",\"uid\":%u,\"id\":", r->uid);
        bd_jstr(o, r->pub);
        if (r->write_core >= 0) bd_putf(o, ",\"core\":%d,\"co\":%d", r->write_core, r->write_co);
        else bd_puts(o, ",\"core\":null,\"co\":null");
        bd_puts(o, ",\"phase\":");
        bd_jstr(o, r->phase);
        vec_json(o, "start", r->core, r->start, r->n);
        vec_json(o, "cur", r->core, r->cur, r->n);
        bd_puts(o, ",\"time\":");
        if (snap.prev.time[0]) bd_jstr(o, snap.prev.time); else bd_puts(o, "null");
        if (ext && ext->earlier && snap.prev.text) ptext = strdup(snap.prev.text);
    }
    pthread_mutex_unlock(&snap_mu);
    if (phave) {   /* chain D's members (never under snap_mu), then the object's end */
        if (ptext) ext->earlier(o, ptext);
        bd_puts(o, "}");
    }
    free(ptext);
    if (ext && ext->status) ext->status(o, uid);   /* (f) D's members inside "cpu", after A's */
    bd_puts(o, "}");
}

/* ==================================================================== chain D (4.0 CPU writes) Task 6
 * Boost / EPP / highest clock in the SAME CPU session (burnerd_cpu.h, the chain D part). Appended to A's file and registered
 * through A's bcp_ext (IR-2); no line of A's is changed. Every hook runs with cpu_mu held (A's callers); D takes no lock of its
 * own and no SMU lock (the cpufreq files have none). D's writes go only through cpu_pstate_w.c: cpw_ps_set_* for a new change,
 * cpw_ps_return_* (the START RECORD, never a free value) for every write back. */
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include "cpw_limits.h"

#define D_ALL_KINDS (CPW_K_BOOST | CPW_K_EPP | CPW_K_MAX)
#define D_TOL CPW_MAX_TOL_KHZ
#define D_KHZ_LO 100000L            /* the record's clocks: 100 MHz .. 10 GHz */
#define D_KHZ_HI 10000000L
#define D_NPOL (CPW_MAX_POLICY + 1)
#define D_SETTLE_MS 1000            /* (fix round 2) the settle after the boost return write: at most this long ... */
#define D_SETTLE_STEP_MS 20         /* ... a read this often ... */
#define D_SETTLE_EQ_MS 60           /* ... and two equal whole-state reads at least this far apart */

static const char *const d_w4[] = { "performance", "balance_performance", "balance_power", "power" };

/* the boost tier: the START RECORD of boost, EPP (per policy) and each core's highest clock, what the kernel shows now, and what SRS
   touched (the record's D lines; all or none) */
typedef struct {
    int have;
    int boost_start, boost_cur;                 /* 0 / 1 */
    int ne, ecpu[D_NPOL];                       /* the policies (cpu numbers, increasing) */
    signed char estart[D_NPOL], ecur[D_NPOL];   /* 0..3 = d_w4; -1 = a word SRS cannot put back ("-") */
    int nm;                                     /* the cores (cpu_topo index 0 .. nm-1) */
    long mstart[CT_MAX_CORES], mcur[CT_MAX_CORES];
    unsigned touched;                           /* CPW_K_* */
    char wkind[8], wwhat[48];                   /* the last D write ("-" = none) */
    char pstools[96];                           /* the kernel-power programs the user carried on with ("" = none) */
    /* (Task 11) the limits tier (all or none, only beside the boost tier): PPT W, TDC A, EDC A, Tctl C - whole numbers, CS_LIM_* order */
    int lhave;
    int lstart[CS_LIM_N], lcur[CS_LIM_N];
    int ltouched;                               /* (fix round 1, I-1) lim_touched: SRS wrote a limit in this session */
    char lwrite[24];                            /* lim_write: the last limit write ("ppt:120"; "" = none) */
} d_tier;

/* the live tier (its session: pub = A's S.pub), the highest clocks SRS asked for in this run (0 = none), D writes made */
static struct { char pub[BS_PUB_LEN + 1]; d_tier t; long req[CT_MAX_CORES]; int nwrites; char why[400]; int lwrites, lcn; } DS;   /* (lwrites, lcn: Task 11 fix round 1 - limit writes made, the codename cached at begin) */
/* the record check's scratch (rec_key / rec_final), the last trusted record's tier (RL_ok: set by every trusted check), and an
   earlier boot's tier kept as evidence for the next begin (load(0)) */
static d_tier RP, RL, DPREV;
static unsigned dprev_uid, dprev_ack[8];      /* DPREV's owner; users (not it, not root) who chose accept_current over it in this run */
static int dprev_nack;
static unsigned RP_seen, RP_lseen;            /* (RP_lseen, Task 11: the limits tier's lines seen) */
static int RP_nec, RP_ecpu_cur[D_NPOL], RP_nmc, RL_ok;

static const char *const d_keys[] = { "boost_start", "boost_cur", "epp_start", "epp_cur", "max_start", "max_cur", "touched", "write_kind", "write_what", "pstools" };
enum { DK_N = sizeof d_keys / sizeof d_keys[0] };

static long d_mhz(long khz) { return (khz + 500) / 1000; }
static int d_live(void) { return DS.t.have && S.state != CP_NONE && DS.pub[0] && !strcmp(DS.pub, S.pub); }
/* (Task 11 fix round 1, I-1) the session has a limits part (with or without a boost part) */
static int d_llive(void) { return DS.t.lhave && S.state != CP_NONE && DS.pub[0] && !strcmp(DS.pub, S.pub); }
static void d_lim_put(bd_buf *rec, const d_tier *t);/* (Task 11) the limits part, at the end of D's block */
static int d_lim_parse(const char *val, int *v);
static int d_lim_what(const char *v);
static void d_lim_begin(bd_buf *o, const bd_ctx *ctx, const bd_request *rq);
static int d_codename(void);
static void d_lprev_keep(void);
static void d_limits_set(bd_ctx *ctx, const bd_request *rq, bd_buf *o);
static int d_lim_ret(const char *reason, bd_buf *kinds);
static void d_lim_status(bd_buf *o, int live, const d_tier *t);
static void d_lim_earlier(bd_buf *o, const char *rec_text);

/* ------------------------------------------------------------------ touched kinds */
int cpw_touched_parse(const char *s, unsigned *kinds)
{
    static const struct { const char *w; unsigned k; } K[] = { { "co", CPW_K_CO }, { "lim", CPW_K_LIM }, { "boost", CPW_K_BOOST }, { "epp", CPW_K_EPP }, { "max", CPW_K_MAX } };
    char b[64], *tok, *sv = NULL;
    unsigned k = 0;
    size_t i;
    *kinds = 0;
    if (!s || !*s || strlen(s) >= sizeof b) return -1;
    if (!strcmp(s, "-")) return 0;
    if (s[0] == ',' || s[strlen(s) - 1] == ',' || strstr(s, ",,")) return -1;
    snprintf(b, sizeof b, "%s", s);
    for (tok = strtok_r(b, ",", &sv); tok; tok = strtok_r(NULL, ",", &sv)) {
        for (i = 0; i < sizeof K / sizeof K[0] && strcmp(tok, K[i].w); i++) ;
        if (i == sizeof K / sizeof K[0] || (k & K[i].k)) return -1;   /* an unknown kind, or twice */
        k |= K[i].k;
    }
    *kinds = k;
    return 0;
}
void cpw_touched_text(unsigned kinds, char *b, size_t n)
{
    snprintf(b, n, "%s%s%s%s%s", kinds & CPW_K_CO ? ",co" : "", kinds & CPW_K_LIM ? ",lim" : "", kinds & CPW_K_BOOST ? ",boost" : "", kinds & CPW_K_EPP ? ",epp" : "",
             kinds & CPW_K_MAX ? ",max" : "");
    if (!b[0]) snprintf(b, n, "-");
    else memmove(b, b + 1, strlen(b));
}

/* ------------------------------------------------------------------ the record's boost tier */
static void d_epp_list(char *b, size_t n, const d_tier *t, const signed char *code)
{
    size_t l = 0;
    int k;
    b[0] = 0;
    for (k = 0; k < t->ne && l < n; k++) l += (size_t)snprintf(b + l, n - l, "%s%d:%s", k ? "," : "", t->ecpu[k], code[k] >= 0 && code[k] <= 3 ? d_w4[(int)code[k]] : "-");
}
static void d_max_list(char *b, size_t n, const long *v, int cnt)
{
    size_t l = 0;
    int k;
    b[0] = 0;
    for (k = 0; k < cnt && l < n; k++) l += (size_t)snprintf(b + l, n - l, "%s%d:%ld", k ? "," : "", k, v[k]);
}
static void d_tier_put(bd_buf *rec, const d_tier *t);
static void d_rec_put(bd_buf *rec)
{
    /* a tier of another (ended) session is never written into this one's record */
    if (d_live()) {
        if (S.co_touched) DS.t.touched |= CPW_K_CO;
        d_tier_put(rec, &DS.t);
    }
    if (d_llive()) d_lim_put(rec, &DS.t);   /* (Task 11 fix round 1, I-1) the limits tier, on its own */
}
static void d_tier_put(bd_buf *rec, const d_tier *t)
{
    char b[CT_MAX_CORES * 14 + 32], tw[48];
    bd_putf(rec, "boost_start = %d\nboost_cur = %d\n", t->boost_start, t->boost_cur);
    /* (the lists with bd_puts: bd_putf formats into a short buffer) */
    d_epp_list(b, sizeof b, t, t->estart);
    bd_puts(rec, "epp_start = "); bd_puts(rec, b); bd_puts(rec, "\n");
    d_epp_list(b, sizeof b, t, t->ecur);
    bd_puts(rec, "epp_cur = "); bd_puts(rec, b); bd_puts(rec, "\n");
    d_max_list(b, sizeof b, t->mstart, t->nm);
    bd_puts(rec, "max_start = "); bd_puts(rec, b); bd_puts(rec, "\n");
    d_max_list(b, sizeof b, t->mcur, t->nm);
    bd_puts(rec, "max_cur = "); bd_puts(rec, b); bd_puts(rec, "\n");
    cpw_touched_text(t->touched, tw, sizeof tw);
    bd_putf(rec, "touched = %s\nwrite_kind = %s\nwrite_what = %s\npstools = %s\n", tw, t->wkind[0] ? t->wkind : "-", t->wwhat[0] ? t->wwhat : "-",
            t->pstools[0] ? t->pstools : "-");
}

static int d_w4_code(const char *w)
{
    int i;
    for (i = 0; i < 4; i++) if (!strcmp(w, d_w4[i])) return i;
    return -1;
}
/* "0:power,8:power": cpus 0..15 strictly increasing, each word one of d_w4 or "-" */
static int d_parse_epp(const char *val, int *cpu, signed char *code, int *cnt)
{
    char b[D_NPOL * 28 + 8], *tok, *sv = NULL;
    int c = 0;
    if (!*val || strlen(val) >= sizeof b || val[0] == ',' || val[strlen(val) - 1] == ',' || strstr(val, ",,")) return 0;
    snprintf(b, sizeof b, "%s", val);
    for (tok = strtok_r(b, ",", &sv); tok; tok = strtok_r(NULL, ",", &sv)) {
        char *colon = strchr(tok, ':');
        long long x;
        if (!colon || c >= D_NPOL) return 0;
        *colon = 0;
        if (!whole(tok, 0, CPW_MAX_POLICY, &x) || (c && x <= cpu[c - 1])) return 0;
        cpu[c] = (int)x;
        if (!strcmp(colon + 1, "-")) code[c] = -1;
        else if ((code[c] = (signed char)d_w4_code(colon + 1)) < 0) return 0;
        c++;
    }
    *cnt = c;
    return c > 0;
}
/* "0:5053000,1:5053000": core indexes 0, 1, 2 ... in order, kHz D_KHZ_LO .. D_KHZ_HI */
static int d_parse_max(const char *val, long *v, int *cnt)
{
    char *b, *tok, *sv = NULL;
    int c = 0, okk = 1;
    if (!*val || val[0] == ',' || val[strlen(val) - 1] == ',' || strstr(val, ",,") || !(b = strdup(val))) return 0;
    for (tok = strtok_r(b, ",", &sv); tok && okk; tok = strtok_r(NULL, ",", &sv)) {
        char *colon = strchr(tok, ':');
        long long i, x;
        if (!colon || c >= CT_MAX_CORES) { okk = 0; break; }
        *colon = 0;
        if (!whole(tok, 0, CT_MAX_CORES - 1, &i) || i != c || !whole(colon + 1, D_KHZ_LO, D_KHZ_HI, &x)) { okk = 0; break; }
        v[c++] = (long)x;
    }
    free(b);
    *cnt = c;
    return okk && c > 0;
}
static int d_names_ok(const char *v, size_t cap)
{
    size_t l = strlen(v);
    return l && l < cap && v[0] != ' ' && v[l - 1] != ' ' && strspn(v, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ,_-") == l;
}
/* write_what: "boost:0|1", "epp:WORD", "max:CORE:KHZ", (Task 11) "ppt|tdc|edc|tctl:VALUE"; its kind into k */
static int d_parse_what(const char *v, char *k, size_t kn)
{
    long long x, y;
    if (d_lim_what(v) >= 0) { snprintf(k, kn, "lim"); return 1; }
    if (!strncmp(v, "boost:", 6)) { snprintf(k, kn, "boost"); return !strcmp(v + 6, "0") || !strcmp(v + 6, "1"); }
    if (!strncmp(v, "epp:", 4)) { snprintf(k, kn, "epp"); return d_w4_code(v + 4) >= 0; }
    if (!strncmp(v, "max:", 4)) {
        char b[40], *c2;
        snprintf(k, kn, "max");
        if (strlen(v + 4) >= sizeof b) return 0;
        snprintf(b, sizeof b, "%s", v + 4);
        if (!(c2 = strchr(b, ':'))) return 0;
        *c2 = 0;
        return whole(b, 0, CT_MAX_CORES - 1, &x) && whole(c2 + 1, D_KHZ_LO, D_KHZ_HI, &y);
    }
    return 0;
}
static int d_rec_key(const char *key, const char *val, char *why, size_t n)
{
    int k;
    unsigned u;
    for (k = 0; k < DK_N && strcmp(d_keys[k], key); k++) ;
    if (k == DK_N && (!strcmp(key, "lim_start") || !strcmp(key, "lim_cur") || !strcmp(key, "lim_touched") || !strcmp(key, "lim_write"))) {   /* (Task 11) the limits tier */
        unsigned bit = !strcmp(key, "lim_start") ? 1u : !strcmp(key, "lim_cur") ? 2u : !strcmp(key, "lim_touched") ? 4u : 8u;
        if (RP_lseen & bit) { snprintf(why, n, "the line %s appears twice", key); return -1; }
        RP_lseen |= bit;
        if (bit <= 2u && !d_lim_parse(val, bit == 1u ? RP.lstart : RP.lcur)) { snprintf(why, n, "the line %s is not four limits (PPT, TDC, EDC, Tctl) SRS writes", key); return -1; }
        if (bit == 4u) {
            if (strcmp(val, "0") && strcmp(val, "1")) { snprintf(why, n, "the line lim_touched is not 0 or 1"); return -1; }
            RP.ltouched = val[0] - '0';
        }
        if (bit == 8u) {
            if (strcmp(val, "-") && (strlen(val) >= sizeof RP.lwrite || d_lim_what(val) < 0)) { snprintf(why, n, "the line lim_write is not a limit SRS writes"); return -1; }
            snprintf(RP.lwrite, sizeof RP.lwrite, "%s", val);
        }
        return 0;
    }
    if (k == DK_N) { snprintf(why, n, "the line %.24s is not known", key); return -1; }
    if (RP_seen & (1u << k)) { snprintf(why, n, "the line %s appears twice", d_keys[k]); return -1; }
    RP_seen |= 1u << k;
#define DBAD(...) do { snprintf(why, n, __VA_ARGS__); return -1; } while (0)
    switch (k) {
    case 0: case 1:
        if (strcmp(val, "0") && strcmp(val, "1")) DBAD("the line %s is not 0 or 1", d_keys[k]);
        *(k ? &RP.boost_cur : &RP.boost_start) = val[0] - '0';
        break;
    case 2: if (!d_parse_epp(val, RP.ecpu, RP.estart, &RP.ne)) DBAD("the start EPP line is not valid"); break;
    case 3: if (!d_parse_epp(val, RP_ecpu_cur, RP.ecur, &RP_nec)) DBAD("the current EPP line is not valid"); break;
    case 4: if (!d_parse_max(val, RP.mstart, &RP.nm)) DBAD("the start highest clocks are not valid"); break;
    case 5: if (!d_parse_max(val, RP.mcur, &RP_nmc)) DBAD("the current highest clocks are not valid"); break;
    case 6: if (cpw_touched_parse(val, &u)) DBAD("the touched line names a kind this build does not know"); RP.touched = u; break;
    case 7:
        if (strcmp(val, "-") && strcmp(val, "boost") && strcmp(val, "epp") && strcmp(val, "max") && strcmp(val, "lim")) DBAD("the last boost write's kind is not valid");
        snprintf(RP.wkind, sizeof RP.wkind, "%s", val);
        break;
    case 8:
        if (strcmp(val, "-")) {
            char kk[8];
            if (strlen(val) >= sizeof RP.wwhat || !d_parse_what(val, kk, sizeof kk)) DBAD("the last boost write is not valid");
        }
        snprintf(RP.wwhat, sizeof RP.wwhat, "%s", val);
        break;
    default:
        if (strcmp(val, "-") && !d_names_ok(val, sizeof RP.pstools)) DBAD("the kernel-power programs line is not valid");
        snprintf(RP.pstools, sizeof RP.pstools, "%s", strcmp(val, "-") ? val : "");
        break;
    }
#undef DBAD
    return 0;
}
static int d_rec_final(char *why, size_t n)
{
    int rc = 0, k;
    unsigned seen = RP_seen, ls = RP_lseen;
    RL_ok = 0;
    /* (Task 11 fix round 1, I-1) the limits tier is its own: none, or all four lines (lim_start, lim_cur, lim_touched, lim_write). A record of
       the first Task 11 build has only lim_start / lim_cur beside the boost tier, whose touched / write_kind / write_what then speak for them */
    if (ls && ls != 15u && ls != 3u) {
        static const char *const lk[] = { "lim_start", "lim_cur", "lim_touched", "lim_write" };
        for (k = 0; k < 4 && (ls & (1u << k)); k++) ;
        snprintf(why, n, "the record's limits lines are not complete: %s is missing", lk[k]);
        rc = -1;
    } else if (ls == 3u && seen != (1u << DK_N) - 1) {
        snprintf(why, n, "the limits lines (lim_start, lim_cur) are there without lim_touched / lim_write and without the boost lines");
        rc = -1;
    } else if (ls == 15u && RP.lwrite[0] && strcmp(RP.lwrite, "-") && !RP.ltouched) {
        snprintf(why, n, "the last limit write is there, but lim_touched says no limit was written");
        rc = -1;
    } else if (seen && seen != (1u << DK_N) - 1) {
        for (k = 0; k < DK_N && (seen & (1u << k)); k++) ;
        snprintf(why, n, "the record's boost lines are not complete: %s is missing", d_keys[k]);
        rc = -1;
    } else if (seen && (RP_nec != RP.ne || memcmp(RP_ecpu_cur, RP.ecpu, sizeof(int) * (size_t)RP.ne))) {
        snprintf(why, n, "the current EPP line does not name the same policies as the start EPP line");
        rc = -1;
    } else if (seen && RP_nmc != RP.nm) {
        snprintf(why, n, "the current highest clocks do not name the same cores as the start ones");
        rc = -1;
    } else {
        char kk[8] = "-";
        unsigned wk = 0;
        if (seen) {
            if (strcmp(RP.wwhat, "-")) d_parse_what(RP.wwhat, kk, sizeof kk);
            wk = !strcmp(kk, "boost") ? CPW_K_BOOST : !strcmp(kk, "epp") ? CPW_K_EPP : !strcmp(kk, "max") ? CPW_K_MAX : !strcmp(kk, "lim") ? CPW_K_LIM : 0;
        }
        if (seen && strcmp(kk, RP.wkind)) { snprintf(why, n, "the last boost write's kind and value do not agree"); rc = -1; }
        else if (seen && wk && !(RP.touched & wk)) { snprintf(why, n, "the last boost write's kind is not among the touched kinds"); rc = -1; }   /* (fix round 1, M-6) */
        else if (seen && (RP.touched & CPW_K_LIM) && ls != 3u) { snprintf(why, n, "the boost lines' touched names lim, but the limits lines of that format are not there"); rc = -1; }
        else if (seen && wk == CPW_K_LIM && ls != 3u) { snprintf(why, n, "the boost lines name a limit write, but the limits lines of that format are not there"); rc = -1; }
        else {
            d_tier lp = RP;
            if (!seen) memset(&RL, 0, sizeof RL);   /* no boost tier (A's format, or a session whose boost part was null) */
            else {
                RL = RP;
                RL.have = 1;
                if (!strcmp(RL.wkind, "-")) RL.wkind[0] = 0;
                if (!strcmp(RL.wwhat, "-")) RL.wwhat[0] = 0;
            }
            RL.lhave = ls != 0;
            RL.ltouched = 0;
            RL.lwrite[0] = 0;
            if (ls) {
                memcpy(RL.lstart, lp.lstart, sizeof RL.lstart);
                memcpy(RL.lcur, lp.lcur, sizeof RL.lcur);
                if (ls == 15u) {
                    RL.ltouched = lp.ltouched;
                    if (strcmp(lp.lwrite, "-")) snprintf(RL.lwrite, sizeof RL.lwrite, "%s", lp.lwrite);
                } else {   /* the first Task 11 format: the boost lines speak for the limits; the live tier holds them in the limits' own fields */
                    RL.ltouched = (lp.touched & CPW_K_LIM) != 0;
                    if (!strcmp(lp.wkind, "lim")) { snprintf(RL.lwrite, sizeof RL.lwrite, "%s", lp.wwhat); RL.wkind[0] = RL.wwhat[0] = 0; }
                    RL.touched &= ~(unsigned)CPW_K_LIM;
                }
            }
            RL_ok = 1;
        }
    }
    memset(&RP, 0, sizeof RP);   /* nothing of this check is kept for the next one */
    RP_seen = RP_lseen = 0;
    RP_nec = RP_nmc = 0;
    return rc;
}

int cpw_record_touched(const char *text, unsigned *kinds, char *why, size_t n)
{
    int rc = bcp_record_ok(text, why, n);
    *kinds = 0;
    if (!rc) {
        *kinds = ext == &cpw_bcp_ext && RL_ok && RL.have ? RL.touched : CPW_K_CO;
        if (ext == &cpw_bcp_ext && RL_ok && RL.lhave && RL.ltouched) *kinds |= CPW_K_LIM;   /* (Task 11 fix round 1) the limits tier's own marker */
    }
    return rc;
}

/* ------------------------------------------------------------------ the power state */
static int d_in_grant(const cpw_ps_state *s)
{
    int i, j;
    for (i = 0; i < s->n; i++) for (j = 0; j < s->ncpu[i]; j++) if (s->cpu[i][j] < 0 || s->cpu[i][j] > CPW_MAX_POLICY) return 0;
    return 1;
}
/* the policies of s with their EPP codes, cpu numbers increasing */
static void d_tier_from(d_tier *t, const cpw_ps_state *s)
{
    int i, j, a, b;
    memset(t, 0, sizeof *t);
    t->have = 1;
    t->boost_start = t->boost_cur = s->boost;
    for (i = 0; i < s->n; i++) for (j = 0; j < s->ncpu[i] && t->ne < D_NPOL; j++) { t->ecpu[t->ne] = s->cpu[i][j]; t->estart[t->ne] = s->epp_code[i][j]; t->ne++; }
    for (a = 1; a < t->ne; a++) for (b = a; b > 0 && t->ecpu[b - 1] > t->ecpu[b]; b--) {
        int c = t->ecpu[b]; signed char e = t->estart[b];
        t->ecpu[b] = t->ecpu[b - 1]; t->estart[b] = t->estart[b - 1]; t->ecpu[b - 1] = c; t->estart[b - 1] = e;
    }
    memcpy(t->ecur, t->estart, sizeof t->ecur);
    t->nm = s->n;
    for (i = 0; i < s->n; i++) t->mstart[i] = t->mcur[i] = s->max_khz[i];
}
static int d_ecode_of(const cpw_ps_state *s, int cpu)
{
    int i, j;
    for (i = 0; i < s->n; i++) for (j = 0; j < s->ncpu[i]; j++) if (s->cpu[i][j] == cpu) return s->epp_code[i][j];
    return -2;
}
/* what the kernel shows now -> the tier's "cur" values */
static void d_cur_from(const cpw_ps_state *s)
{
    int k, i;
    DS.t.boost_cur = s->boost == 1 ? 1 : 0;
    for (k = 0; k < DS.t.ne; k++) { int c = d_ecode_of(s, DS.t.ecpu[k]); DS.t.ecur[k] = (signed char)(c >= 0 ? c : -1); }
    for (i = 0; i < DS.t.nm && i < s->n; i++) if (s->max_khz[i] >= D_KHZ_LO && s->max_khz[i] <= D_KHZ_HI) DS.t.mcur[i] = s->max_khz[i];
}
static void d_state_json(bd_buf *o, const cpw_ps_state *s)
{
    int i;
    bd_puts(o, "{\"boost\":");
    if (s->boost < 0) bd_puts(o, "null"); else bd_putf(o, "%d", s->boost);
    bd_puts(o, ",\"epp\":");
    bd_jstr(o, s->epp);
    bd_putf(o, ",\"epp_locked\":%s,\"epp_why\":", s->epp_locked ? "true" : "false");
    bd_jstr(o, s->epp_locked ? s->epp_why : "");
    bd_puts(o, ",\"cores\":[");
    for (i = 0; i < s->n; i++)
        bd_putf(o, "%s{\"core\":%d,\"max_mhz\":%ld,\"min_mhz\":%ld,\"top_mhz\":%ld}", i ? "," : "", i, d_mhz(s->max_khz[i]), d_mhz(s->min_khz[i]), d_mhz(s->top_khz[i]));
    bd_puts(o, "]}");
}
/* the top a core had at the session's start (boost on: amd_pstate_max_freq; off: the nominal clock) */
static long d_start_top(const cpw_ps_state *now, int i)
{
    if (DS.t.boost_start == 1 && now->pmax_khz[i] > 0) return now->pmax_khz[i];
    if (DS.t.boost_start == 0 && now->nominal_khz > 0) return now->nominal_khz;
    return now->top_khz[i];
}
/* does core i's highest clock differ from its start, under the top in effect now? A core shown AT its top at the start has a request
   SRS cannot see (the kernel shows it clamped): anything from that top (or the lower top now) up to the top now is its start value */
static int d_max_differs(const cpw_ps_state *now, int i)
{
    long start = DS.t.mstart[i], stop = d_start_top(now, i), top = now->top_khz[i], exp;
    if (top <= 0 || now->max_khz[i] <= 0) return 1;   /* (fix round 2) a file that could not be read never reads as "at its start" */
    if (start >= stop - D_TOL) {
        long lo = (stop < top ? stop : top) - D_TOL;
        return now->max_khz[i] < lo || now->max_khz[i] > top + D_TOL;
    }
    exp = start < now->floor_khz[i] ? now->floor_khz[i] : start > top ? top : start;
    return labs(now->max_khz[i] - exp) > D_TOL;
}
static int d_epp_differs(const cpw_ps_state *now)
{
    int k;
    for (k = 0; k < DS.t.ne; k++) if (DS.t.estart[k] >= 0 && d_ecode_of(now, DS.t.ecpu[k]) != DS.t.estart[k]) return 1;
    return 0;
}

/* the START RECORD for cpw_ps_return_*: this PC's structure from a FRESH read, the start values from the tier, every field bound-
   checked against this PC (never stale data). Returns the kinds whose start values may be written; why says why another may not */
static unsigned d_start_record(const cpw_ps_state *now, cpw_ps_state *st, char *why, size_t n)
{
    unsigned okk = 0;
    int i, j, first = 1, mixed = 0, c0 = -1;
    *st = *now;
    why[0] = 0;
    if (!d_in_grant(now)) { snprintf(why, n, "a CPU beyond policy%d: nothing is written", CPW_MAX_POLICY); return 0; }
    if (DS.t.boost_start == 0 || DS.t.boost_start == 1) { st->boost = DS.t.boost_start; st->boost_mixed = 0; okk |= CPW_K_BOOST; }
    else snprintf(why, n, "the start record has no boost value");
    okk |= CPW_K_EPP;
    for (i = 0; i < now->n; i++)
        for (j = 0; j < now->ncpu[i]; j++) {
            int k, c = -2;
            for (k = 0; k < DS.t.ne; k++) if (DS.t.ecpu[k] == now->cpu[i][j]) c = DS.t.estart[k];
            if (c < -1 || c > 3) { okk &= ~(unsigned)CPW_K_EPP; snprintf(why, n, "policy%d is not in the start record's EPP line", now->cpu[i][j]); c = -1; }
            st->epp_code[i][j] = (signed char)c;
            if (first) { c0 = c; first = 0; } else if (c != c0) mixed = 1;
        }
    st->epp_mixed = mixed;
    snprintf(st->epp, sizeof st->epp, "%s", c0 >= 0 ? d_w4[c0] : "");
    if (DS.t.nm != now->n) snprintf(why, n, "the start record names %d cores, this PC has %d", DS.t.nm, now->n);
    else {
        okk |= CPW_K_MAX;
        for (i = 0; i < now->n; i++) {
            long k = DS.t.mstart[i], hi = now->pmax_khz[i] > 0 ? now->pmax_khz[i] : now->top_khz[i];
            if (k < D_KHZ_LO || k > D_KHZ_HI || (now->floor_khz[i] > 0 && k < now->floor_khz[i] - D_TOL) || (hi > 0 && k > hi + D_TOL)) {
                okk &= ~(unsigned)CPW_K_MAX;
                snprintf(why, n, "Core %d's start highest clock %ld kHz is outside this PC's range", i, k);
                continue;
            }
            st->max_khz[i] = st->req_max_khz[i] = k;
            st->req_min_khz[i] = 0;   /* (cpw_ps_return_* then take the minimum shown now: SRS never writes it) */
        }
    }
    return okk;
}

/* ------------------------------------------------------------------ kernel-power programs (research B.4) */
/* (4.0 Task 8) the scan itself lives in cpu_pstate.c (cpw_pstate_programs), shared with the client's ctune_programs */
void bcp_pstate_programs(const char *root, char *b, size_t n) { cpw_pstate_programs(root, b, n); }

/* ------------------------------------------------------------------ begin (A's checks passed, the session is open, its record written) */
/* an earlier boot's tier (DPREV): does the reading still show one of its test values? (A kexec starts a new kernel, whose cpufreq
   state is its own defaults - but SRS does not rely on that: fail-closed, as A's cpu-co-not-reset) */
static int d_prev_hit(const cpw_ps_state *s, char *b, size_t n)
{
    size_t l = 0;
    int k, i, hit = 0;
    b[0] = 0;
    if (DPREV.boost_cur != DPREV.boost_start && s->boost == DPREV.boost_cur) { l += (size_t)snprintf(b + l, n - l, "boost reads %d", s->boost); hit = 1; }
    for (k = 0; k < DPREV.ne && l < n; k++)
        if (DPREV.ecur[k] != DPREV.estart[k] && DPREV.ecur[k] >= 0 && d_ecode_of(s, DPREV.ecpu[k]) == DPREV.ecur[k]) {
            l += (size_t)snprintf(b + l, n - l, "%sEPP reads %s", hit ? ", " : "", d_w4[(int)DPREV.ecur[k]]);
            hit = 1;
            break;
        }
    for (i = 0; i < DPREV.nm && i < s->n && l < n; i++)
        if (labs(DPREV.mcur[i] - DPREV.mstart[i]) > D_TOL && labs(s->max_khz[i] - DPREV.mcur[i]) <= D_TOL) {
            l += (size_t)snprintf(b + l, n - l, "%sCore %d's highest clock reads %ld MHz", hit ? ", " : "", i, d_mhz(s->max_khz[i]));
            hit = 1;
            break;
        }
    if (DPREV.wwhat[0] && l < n) {   /* a write in flight when the PC went down */
        char kk[8];
        long long x = 0;
        const char *v = DPREV.wwhat;
        d_parse_what(v, kk, sizeof kk);
        if (!strcmp(kk, "boost") && (v[6] - '0') != DPREV.boost_start && s->boost == v[6] - '0') { l += (size_t)snprintf(b + l, n - l, "%sboost reads %c (the last write)", hit ? ", " : "", v[6]); hit = 1; }
        if (!strcmp(kk, "epp")) {   /* (fix round 1, I-1 c) an EPP write in flight: a policy whose start word differs reads the written word */
            int code = d_w4_code(v + 4), k;
            for (k = 0; k < DPREV.ne && l < n; k++)
                if (DPREV.estart[k] != code && d_ecode_of(s, DPREV.ecpu[k]) == code) {
                    l += (size_t)snprintf(b + l, n - l, "%sEPP reads %s (the last write)", hit ? ", " : "", v + 4);
                    hit = 1;
                    break;
                }
        }
        if (!strcmp(kk, "max")) {
            const char *c2 = strchr(v + 4, ':');
            int core = atoi(v + 4);
            if (c2) x = atoll(c2 + 1);
            if (core >= 0 && core < s->n && core < DPREV.nm && labs((long)x - DPREV.mstart[core]) > D_TOL && labs(s->max_khz[core] - (long)x) <= D_TOL) {
                snprintf(b + l, n - l, "%sCore %d's highest clock reads the last write", hit ? ", " : "", core);
                hit = 1;
            }
        }
    }
    return hit;
}
static int d_acked(unsigned uid)
{
    int a;
    for (a = 0; a < dprev_nack; a++) if (dprev_ack[a] == uid) return 1;
    return 0;
}
/* (fix round 1, I-1) the evidence lives in D's own state file beside A's records (bs_state_put: whole, synced, 0600, root's only, no
   link followed), bound to the boot it was kept in and to its owner, so a second start of the service in the same boot - or a
   begin whose reading could not be compared - never loses it. It is dropped only after a real comparison showed no test value,
   or by its owner's / root's accept_current */
#define D_PREV_NAME "cpu-boost-prev"
static int dprev_damaged;           /* a cpu-boost-prev that cannot be trusted: nothing can be compared (accept_current) */
static void d_prev_save(void)
{
    bd_buf b = { 0 };
    bd_puts(&b, "# srs-burnerd: an earlier boot's CPU session had changed boost / EPP / the highest clock (the evidence). Root's only.\n");
    bd_putf(&b, "boot = %s\nuid = %u\n", bs_boot_id(), dprev_uid);
    d_tier_put(&b, &DPREV);
    if (!b.b || b.full || !bs_boot_id()[0] || bs_state_put(D_PREV_NAME, b.b))
        slog(3, "the earlier boot's boost evidence could not be written to the state folder (%s): it is kept in memory for this run only", strerror(errno));
    bd_buf_free(&b);
}
static void d_prev_clear(const char *why)
{
    if (DPREV.have || dprev_damaged) slog(4, "the earlier boot's boost evidence (%s) is cleared: %s", D_PREV_NAME, why);
    memset(&DPREV, 0, sizeof DPREV);
    dprev_damaged = 0;
    dprev_nack = 0;
    bs_state_drop(D_PREV_NAME);
}
/* read cpu-boost-prev when the memory holds none (a later start of the service in the same boot) */
static void d_prev_load(void)
{
    char *buf, *line, *sv = NULL, why[300] = "";
    d_tier keep_rl = RL;
    int g, keep_ok = RL_ok, bad = 0, have_boot = 0, have_uid = 0;
    long long u = 0;
    if (DPREV.have || dprev_damaged || !(buf = malloc(REC_MAX))) return;
    g = bs_state_get(D_PREV_NAME, buf, REC_MAX, why, sizeof why);
    if (g == 0) { free(buf); return; }
    if (g < 0) bad = 1;
    else {
        memset(&RP, 0, sizeof RP);
        RP_seen = RP_lseen = 0;
        for (line = strtok_r(buf, "\n", &sv); line && !bad; line = strtok_r(NULL, "\n", &sv)) {
            char *eq = strstr(line, " = ");
            if (line[0] == '#') continue;
            if (!eq) { bad = 1; break; }
            *eq = 0;
            if (!strcmp(line, "boot")) { size_t l = strlen(eq + 3); bad = have_boot++ || l < 8 || l >= 64 || strspn(eq + 3, "0123456789abcdef-") != l; }
            else if (!strcmp(line, "uid")) bad = have_uid++ || !whole(eq + 3, 0, 4294967294LL, &u);
            else bad = d_rec_key(line, eq + 3, why, sizeof why) != 0;
        }
        if (d_rec_final(why, sizeof why) || !RL_ok || !RL.have || !have_boot || !have_uid) bad = 1;
        if (!bad) { DPREV = RL; dprev_uid = (unsigned)u; }
    }
    if (bad) { dprev_damaged = 1; slog(3, "the earlier boot's boost evidence %s cannot be trusted (%s): the next begin needs accept_current", D_PREV_NAME, why[0] ? why : "not valid"); }
    RL = keep_rl;
    RL_ok = keep_ok;
    free(buf);
}
static void d_begin(const bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    cpw_ps_state *s = malloc(sizeof *s);
    char why[600] = "", hit[300] = "";
    const char *code = "boost-read-only";
    int okb = 0, was_hit = 0, checked = 0, comparable = 0, pending, acked, bacc;
    memset(&DS, 0, sizeof DS);
    d_prev_load();
    pending = DPREV.have || dprev_damaged;
    acked = d_acked(ctx->uid);
    /* (final review M-3) the boost evidence's own answer: a record that can be read is still answered by accept_current (the clients ask its question
       first), but a DAMAGED one only by accept_current_boost - the CO question's answer never clears a record whose values nobody has seen */
    bacc = dprev_damaged ? rq->accept_current_boost : (rq->accept_current || rq->accept_current_boost);
    if (s && cpw_ps_read(C.root, s) >= 0 && s->usable && s->ok && d_in_grant(s) && s->boost >= 0) comparable = 1;
    if (pending && comparable && !dprev_damaged) { checked = 1; was_hit = d_prev_hit(s, hit, sizeof hit); }
    if (!s) snprintf(why, sizeof why, "out of memory");
    else if (!comparable) {
        if (!s->usable || !s->ok) snprintf(why, sizeof why, "%s", s->why[0] ? s->why : "the CPU's power files could not be read");
        else if (!d_in_grant(s)) snprintf(why, sizeof why, "this PC has a CPU beyond policy%d, the last power file srs-burnerd may write", CPW_MAX_POLICY);
        else snprintf(why, sizeof why, "this PC has no boost switch (cpufreq/boost)");
        if (pending && !bacc && !acked) {
            size_t l = strlen(why);
            snprintf(why + l, sizeof why - l, "; also, an earlier boot's CPU session had changed these settings and they cannot be compared now: the evidence is kept");
            code = "cpu-boost-not-reset";
        }
    } else if (pending && (dprev_damaged || was_hit) && !bacc && !acked) {
        code = "cpu-boost-not-reset";
        if (dprev_damaged)
            snprintf(why, sizeof why, "cpu-boost-not-reset: the earlier boot's boost record (%s) cannot be trusted, so SRS cannot check that the kernel's power "
                                      "settings were reset. Begin again with \"accept_current_boost\": true to keep the current values as the start values", D_PREV_NAME);
        else
            snprintf(why, sizeof why, "cpu-boost-not-reset: the CPU's power settings still read the last session's test values (%s) - normally a restart puts "
                                      "the kernel's own values back. Begin again with \"accept_current\": true to keep the current values as the start values", hit);
    } else okb = 1;
    if (okb) {
        d_tier_from(&DS.t, s);
        snprintf(DS.pub, sizeof DS.pub, "%s", S.pub);
        if (rec_write()) {   /* the tier must be on disk before any boost write; without it the session is CO only */
            memset(&DS, 0, sizeof DS);
            okb = 0;
            code = "state-unwritable";
            snprintf(why, sizeof why, "the session's record could not be written with the boost part (the state folder); boost, EPP and the highest "
                                      "clock are not changed in this session");
        } else if (C.progress) C.progress();
    }
    /* the evidence, as A's rule for cpu-co-prev: cleared only after a REAL comparison showed no test value, or when its owner or root keeps
       the current values (accept_current); another user's accept_current begins but KEEPS it (acknowledged for that user in this run) */
    if (pending) {
        if (checked && !was_hit) d_prev_clear("the kernel no longer shows its test values");
        else if (bacc && comparable && (ctx->uid == dprev_uid || ctx->uid == 0 || dprev_damaged)) {   /* (final review M-2) cleared only when the power files WERE compared */
            slog(4, "user id %u chose to keep the current power settings as the start values (accept_current)%s%s", ctx->uid, hit[0] ? ": " : "", hit);
            d_prev_clear("its owner or root chose accept_current");
        } else if (bacc || acked) {
            if (!acked && comparable && dprev_nack < 8) dprev_ack[dprev_nack++] = ctx->uid;   /* (M-2) nothing was compared: no acknowledgement either */
            slog(4, "user id %u chose to keep the current values over the earlier boot's boost evidence%s%s: it stays its owner's (user id %u)", ctx->uid, hit[0] ? ": " : "", hit, dprev_uid);
        } else slog(4, "user id %u: CPU session begun without its boost part: %s", ctx->uid, checked ? hit : "the reading could not be compared");
    }
    snprintf(DS.why, sizeof DS.why, "%s", okb ? "" : why);
    bd_puts(o, ",\"boost\":");
    if (okb) d_state_json(o, s); else bd_puts(o, "null");
    bd_puts(o, ",\"boost_why\":");
    bd_jstr(o, okb ? "" : why);
    bd_puts(o, ",\"boost_code\":");   /* (fix round 1, M-7) a machine word for the client */
    if (okb) bd_puts(o, "null"); else bd_jstr(o, code);
    d_lim_begin(o, ctx, rq);   /* (Task 11; fix round 1, I-1: whatever the boost part says) */
    free(s);
}

/* ------------------------------------------------------------------ cpu_boost_set */
enum { DI_BOOST, DI_EPP, DI_MAX };
/* the requests the kernel keeps, as far as SRS knows them: its own writes, else the start values it could see (not one shown at the top) */
static void d_fill_req(cpw_ps_state *b)
{
    int i;
    for (i = 0; i < b->n && i < DS.t.nm; i++) {
        if (DS.req[i] > 0) b->req_max_khz[i] = DS.req[i];
        else if (DS.t.mstart[i] < d_start_top(b, i) - D_TOL) b->req_max_khz[i] = DS.t.mstart[i];
        else b->req_max_khz[i] = 0;
    }
}
/* (Task 7, carried Minor) two clocks (kHz) are the same only when both were READ (a value of 0 or less is a file that could not be
   read: never "equal", also not 0 against 0) and are within the tolerance */
int cpw_khz_differs(long want, long got)
{
    return want <= 0 || got <= 0 || labs(got - want) > D_TOL;
}
/* got vs expect, item by item, into o as ,"differs":[...] */
static void d_differs_json(bd_buf *o, const cpw_ps_state *got, int got_ok, const cpw_ps_state *ex)
{
    int i, j, first = 1;
    bd_puts(o, ",\"differs\":[");
    if (got_ok) {
        if (got->boost != ex->boost || got->boost < 0 || ex->boost < 0) { bd_putf(o, "{\"item\":\"boost\",\"want\":%d,\"got\":%d}", ex->boost, got->boost); first = 0; }
        for (i = 0; i < got->n && i < ex->n; i++)
            for (j = 0; j < got->ncpu[i]; j++)
                if (got->epp_code[i][j] != ex->epp_code[i][j]) {
                    int w = ex->epp_code[i][j], g = got->epp_code[i][j];
                    bd_putf(o, "%s{\"item\":\"epp\",\"policy\":%d,\"want\":", first ? "" : ",", got->cpu[i][j]);
                    bd_jstr(o, w >= 0 && w <= 3 ? d_w4[w] : "-");
                    bd_puts(o, ",\"got\":");
                    bd_jstr(o, g >= 0 && g <= 3 ? d_w4[g] : "-");
                    bd_puts(o, "}");
                    first = 0;
                }
        for (i = 0; i < got->n && i < ex->n; i++)
            if (cpw_khz_differs(ex->max_khz[i], got->max_khz[i])) {
                bd_putf(o, "%s{\"item\":\"max\",\"core\":%d,\"want\":%ld,\"got\":%ld}", first ? "" : ",", i, ex->max_khz[i], got->max_khz[i]);
                first = 0;
            }
    }
    bd_puts(o, "]");
}
/* one item (cpu_mu held). 0 = applied; 1 = refused, the session stays (answer in o); -1 = a safety stop, the session ended (answer in o) */
static int d_item(bd_ctx *ctx, int what, int on, const char *word, int core, long khz, cpw_ps_state *before, cpw_ps_state *ex, cpw_ps_state *got, cpw_ps_state *st, bd_buf *o)
{
    char wy[400], diff[300], msg[1200], old_wk[8], old_ww[48], wname[64];
    unsigned old_t = DS.t.touched, add = 0;
    int rc, got_ok, same = 0, i, use_ret = 0;
    int relax[CT_MAX_CORES];
    if (what == DI_BOOST) snprintf(wname, sizeof wname, "boost %s", on ? "on" : "off");
    else if (what == DI_EPP) snprintf(wname, sizeof wname, "EPP %s", word);
    else snprintf(wname, sizeof wname, "Core %d's highest clock %ld MHz", core, d_mhz(khz));
    if (cpw_ps_read(C.root, before) < 0 || !before->usable) { bd_error(o, "boost-read-only", before->why[0] ? before->why : "the CPU's power files could not be read"); return 1; }
    d_fill_req(before);
    if (what == DI_MAX && khz == DS.t.mstart[core]) use_ret = 1;   /* the core's own start value: the return writer, which writes only the record's value */
    cpw_ps_expect(before, what == DI_BOOST ? CPW_W_BOOST : what == DI_EPP ? CPW_W_EPP : CPW_W_MAX, on, word, core, khz, ex);
    for (i = 0; i < before->n; i++)   /* a boost-on: a core shown at the top with a request SRS cannot see may come back anywhere up to the top */
        relax[i] = what == DI_BOOST && on && before->req_max_khz[i] <= 0 && before->max_khz[i] >= before->top_khz[i] - D_TOL;
    add = what == DI_BOOST ? CPW_K_BOOST : what == DI_EPP ? CPW_K_EPP : CPW_K_MAX;
    for (i = 0; i < before->n; i++) if (labs(ex->max_khz[i] - before->max_khz[i]) > D_TOL || relax[i]) add |= CPW_K_MAX;   /* (H1) the boost write moves the highest clocks */
    /* the kind marked touched and the record synced BEFORE the write: a crash in between still returns it */
    snprintf(old_wk, sizeof old_wk, "%s", DS.t.wkind);
    snprintf(old_ww, sizeof old_ww, "%s", DS.t.wwhat);
    DS.t.touched |= add;
    snprintf(DS.t.wkind, sizeof DS.t.wkind, "%s", what == DI_BOOST ? "boost" : what == DI_EPP ? "epp" : "max");
    if (what == DI_BOOST) snprintf(DS.t.wwhat, sizeof DS.t.wwhat, "boost:%d", on ? 1 : 0);
    else if (what == DI_EPP) snprintf(DS.t.wwhat, sizeof DS.t.wwhat, "epp:%s", word);
    else snprintf(DS.t.wwhat, sizeof DS.t.wwhat, "max:%d:%ld", core, khz);
    if (__atomic_load_n(&stop_req, __ATOMIC_SEQ_CST)) {
        DS.t.touched = old_t;
        snprintf(DS.t.wkind, sizeof DS.t.wkind, "%s", old_wk);
        snprintf(DS.t.wwhat, sizeof DS.t.wwhat, "%s", old_ww);
        bd_error(o, "busy", "srs-burnerd is stopping: nothing was written; the CPU session and its record stay as they are");
        return 1;
    }
    if (rec_write()) {
        DS.t.touched = old_t;
        snprintf(DS.t.wkind, sizeof DS.t.wkind, "%s", old_wk);
        snprintf(DS.t.wwhat, sizeof DS.t.wwhat, "%s", old_ww);
        bd_error(o, "state-unwritable", "the CPU session's record could not be written to the service's state folder; without it nothing is written "
                                        "(a restart could not put the start values back). Nothing was written");
        return 1;
    }
    if (C.progress) C.progress();
    if (what == DI_BOOST) rc = cpw_ps_set_boost(C.root, on, wy, sizeof wy);
    else if (what == DI_EPP) rc = cpw_ps_set_epp(C.root, word, wy, sizeof wy);
    else if (use_ret) {
        char sw[300];
        if (!(d_start_record(before, st, sw, sizeof sw) & CPW_K_MAX)) { rc = CPW_PS_IOERR; snprintf(wy, sizeof wy, "%s", sw); }
        else rc = cpw_ps_return_max(C.root, st, core, wy, sizeof wy);
    } else rc = cpw_ps_set_max(C.root, core, khz, wy, sizeof wy);
    DS.nwrites++;
    if (C.progress) C.progress();
    got_ok = cpw_ps_read(C.root, got) >= 0;
    if (got_ok) {
        for (i = 0; i < got->n && i < ex->n; i++)
            if (relax[i] && got->max_khz[i] >= ex->max_khz[i] - D_TOL && got->max_khz[i] <= got->top_khz[i]) {
                ex->max_khz[i] = got->max_khz[i];
                if (got->smin_khz[i] >= ex->smin_khz[i] && got->smin_khz[i] <= got->max_khz[i]) ex->smin_khz[i] = got->smin_khz[i];
            }
        same = cpw_ps_same(got, ex, diff, sizeof diff);
    } else snprintf(diff, sizeof diff, "the power files could not be read back");
    if (rc == CPW_PS_REFUSED && got_ok && cpw_ps_equal(got, before)) {   /* the kernel said no and nothing changed: a refusal, not a stop */
        DS.t.touched = old_t;
        snprintf(DS.t.wkind, sizeof DS.t.wkind, "%s", old_wk);
        snprintf(DS.t.wwhat, sizeof DS.t.wwhat, "%s", old_ww);
        if (rec_write()) slog(3, "CPU session %s: the record could not be written after a refused %s (it names that write; nothing changed)", S.pub, wname);
        snprintf(msg, sizeof msg, "the kernel refused %s: %s. The CPU session stays open", wname, wy[0] ? wy : "an error");
        bd_error(o, "sysfs-refused", msg);
        snprintf(ctx->log, sizeof ctx->log, "user %u: CPU %s refused by the kernel (%s); nothing changed", ctx->uid, wname, wy);
        return 1;
    }
    if ((rc == CPW_PS_OK || (use_ret && rc == CPW_PS_MISMATCH)) && same) {   /* (a return writer's MISMATCH means "state not clean": D's own whole-state
                                                                                 comparison decides) */
        if (what == DI_MAX) DS.req[core] = khz;
        d_cur_from(got);
        if (rec_write()) slog(3, "CPU session %s: %s is applied, but the record could not say so", S.pub, wname);
        return 0;
    }
    {   /* a safety stop: every kind that changed is marked, then the whole return at once (A's CO first, then D's clocks) */
        const char *code = rc == CPW_PS_IOERR ? "write-failed" : "readback-mismatch";
        if (got_ok) {
            if (got->boost != before->boost || got->boost_mixed) DS.t.touched |= CPW_K_BOOST;
            for (i = 0; i < got->n && i < before->n; i++) {
                int j;
                if (labs(got->max_khz[i] - before->max_khz[i]) > D_TOL) DS.t.touched |= CPW_K_MAX;
                for (j = 0; j < got->ncpu[i]; j++) if (got->epp_code[i][j] != before->epp_code[i][j]) DS.t.touched |= CPW_K_EPP;
            }
            d_cur_from(got);
        } else DS.t.touched |= add;
        snprintf(msg, sizeof msg, "after %s the power files do not read as the kernel should show them (%s%s%s). The CPU session has ended and its start "
                                  "values are put back", wname, rc != CPW_PS_OK && wy[0] ? wy : "", rc != CPW_PS_OK && wy[0] && !same ? "; " : "", !same ? diff : "");
        slog(4, "CPU session %s: %s: %s", S.pub, code, msg);
        bcp_return_now(code);
        bd_puts(o, "{\"ok\":false,\"error\":");
        if (!last.ok) { size_t l = strlen(msg); snprintf(msg + l, sizeof msg - l, ". %s", last.why); }
        bd_jstr(o, msg);
        bd_puts(o, ",\"code\":");
        bd_jstr(o, code);
        bd_putf(o, ",\"returned\":%s", last.ok ? "true" : "false");
        if (last.unsaved) { bd_puts(o, ",\"saved\":false,\"saved_why\":"); bd_jstr(o, unsaved_why(last.unsaved)); }
        if (!last.ok) { bd_puts(o, ",\"why\":"); bd_jstr(o, last.why); }
        if (last.kinds) { bd_puts(o, ",\"kinds\":"); bd_puts(o, last.kinds); }
        d_differs_json(o, got, got_ok, ex);
        bd_puts(o, "}\n");
        snprintf(ctx->log, sizeof ctx->log, "user %u: CPU %s: %s; the session ended, the start values %s", ctx->uid, wname, code,
                 last.ok ? "are back" : "are NOT confirmed back (restart the PC)");
        return -1;
    }
}

static void d_boost_set(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_cpu_gates g;
    cpw_ps_state *now = malloc(sizeof *now), *b = malloc(sizeof *b), *ex = malloc(sizeof *ex), *got = malloc(sizeof *got), *st = malloc(sizeof *st);
    char msg[1200], why[400], busy[200], newp[200];
    int i, c0, c1, r = 0;
    long khz = rq->has_max ? (long)rq->max_mhz * 1000 : 0;
    if (!now || !b || !ex || !got || !st) { bd_error(o, "busy", "out of memory"); goto out; }
    if (!cpu_allowed(&g, o)) goto out;   /* the agreement may have been taken back since begin */
    if (!d_live()) {
        snprintf(msg, sizeof msg, "this CPU session has no boost part, so boost, EPP and the highest clock are not changed in it%s%s", DS.why[0] ? ": " : "", DS.why);
        bd_error(o, "boost-read-only", msg);
        goto out;
    }
    if (cpw_ps_read(C.root, now) < 0 || !now->ok || !d_in_grant(now)) {
        bd_error(o, "boost-read-only", now->why[0] ? now->why : "the CPU's power files could not be read (or a CPU is beyond the files srs-burnerd may write)");
        goto out;
    }
    if (now->n != DS.t.nm) { bd_error(o, "boost-read-only", "the CPU's cores are not the ones of the session's start (a CPU went offline?)"); goto out; }
    if (rq->epp[0]) {
        int k, start_locked = 0;
        for (k = 0; k < DS.t.ne; k++) if (DS.t.estart[k] < 0) start_locked = 1;
        if (start_locked) {
            bd_error(o, "epp-locked", "this PC's EPP at the session's start is not one SRS can put back (performance, balance_performance, balance_power or "
                                      "power on every policy): SRS does not change it");
            goto out;
        }
        if (now->epp_locked && !(now->epp_lock_gov && !strcmp(rq->epp, "performance"))) { bd_error(o, "epp-locked", now->epp_why); goto out; }
        if (d_w4_code(rq->epp) < 0) {
            snprintf(msg, sizeof msg, "'%s' is not an EPP setting SRS uses (performance, balance_performance, balance_power, power)", rq->epp);
            bd_error(o, "epp-unknown", msg);
            goto out;
        }
        {
            char lst[sizeof now->epp_avail + 2], tok[CPW_EPP_MAX + 2];
            snprintf(lst, sizeof lst, " %s ", now->epp_avail);
            snprintf(tok, sizeof tok, " %s ", rq->epp);
            if (now->epp_avail[0] && !strstr(lst, tok)) {
                snprintf(msg, sizeof msg, "'%s' is not one of this kernel's EPP settings (%s)", rq->epp, now->epp_avail);
                bd_error(o, "epp-unknown", msg);
                goto out;
            }
        }
    }
    c0 = 0; c1 = now->n - 1;
    if (rq->has_max) {
        if (rq->has_core) {
            if (rq->co_core >= now->n) {
                snprintf(msg, sizeof msg, "this CPU has no Core %d (Core 0 to %d)", rq->co_core, now->n - 1);
                bd_error(o, "no-such-core", msg);
                goto out;
            }
            c0 = c1 = rq->co_core;
        }
        const cpw_ps_state *lim = now;
        if (DS.t.boost_start == 0) {   /* (fix round 1, I-2, ruled) the start request is hidden under the boost-off top */
            bd_error(o, "max-start-unknown", "the highest clock can't be put back exactly while boost was off at the start (the kernel shows each core's "
                                             "highest clock clamped to the boost-off top and keeps the request it would go back to hidden). Turn boost on "
                                             "before the session begins to change the highest clock; boost and EPP can still be changed");
            goto out;
        }
        if (rq->has_boost) { cpw_ps_expect(now, CPW_W_BOOST, rq->boost, NULL, 0, 0, ex); lim = ex; }   /* (fix round 1, I-4) the top AFTER the boost item */
        for (i = c0; i <= c1; i++) {   /* L14: between the lowest clock and the top in effect when it is written, except the core's own start value */
            long want = d_mhz(DS.t.mstart[i]) == rq->max_mhz ? DS.t.mstart[i] : khz;
            if (!cpw_ps_max_allowed(lim, i, want, DS.t.mstart[i], why, sizeof why)) {
                snprintf(msg, sizeof msg, "Core %d: %d MHz is outside %ld MHz .. %ld MHz (its lowest clock and the top in effect %s%s); only its start value "
                                          "(%ld MHz) may be set outside them. Nothing was written", i, rq->max_mhz, d_mhz(lim->min_khz[i]), d_mhz(lim->top_khz[i]),
                         rq->has_boost ? "after the boost change" : "now", lim->boost == 0 ? ", boost is off" : "", d_mhz(DS.t.mstart[i]));
                bd_error(o, "outside-limits", msg);
                goto out;
            }
        }
    }
    bcp_pstate_programs(C.root, busy, sizeof busy);   /* R-12: named before the first write, as A's SMU programs */
    new_tools(busy, DS.t.pstools, newp, sizeof newp);
    if (newp[0]) {
        if (!rq->ignore_pstate_tool) {
            snprintf(msg, sizeof msg, "another program that changes the kernel's power settings %s: %s. It may set boost, EPP or the highest clock "
                                      "back while SRS tunes them (SRS then stops the session and puts its start values back). Close it, or send the "
                                      "request again with \"ignore_pstate_tool\": true if the user chooses to carry on",
                     DS.nwrites ? "has started since the first change" : "is running", newp);
            bd_error(o, DS.nwrites ? "pstate-tool-new" : "pstate-tool-running", msg);
            goto out;
        }
        if (strlen(DS.t.pstools) + strlen(newp) + 3 < sizeof DS.t.pstools)
            snprintf(DS.t.pstools + strlen(DS.t.pstools), sizeof DS.t.pstools - strlen(DS.t.pstools), "%s%s", DS.t.pstools[0] ? ", " : "", newp);
        slog(4, "CPU session %s: %s changes the kernel's power settings; the user chose to carry on", S.pub, newp);
    }
    /* the items, one at a time: boost, EPP, the highest clock(s) */
    if (rq->has_boost && (r = d_item(ctx, DI_BOOST, rq->boost, NULL, 0, 0, b, ex, got, st, o))) goto out;
    if (rq->epp[0] && (r = d_item(ctx, DI_EPP, 0, rq->epp, 0, 0, b, ex, got, st, o))) goto out;
    for (i = c0; rq->has_max && i <= c1; i++) {
        long want = d_mhz(DS.t.mstart[i]) == rq->max_mhz ? DS.t.mstart[i] : khz;
        if ((r = d_item(ctx, DI_MAX, 0, NULL, i, want, b, ex, got, st, o))) goto out;
    }
    if (cpw_ps_read(C.root, got) < 0) { bd_error(o, "boost-read-only", "the power files could not be read after the change"); goto out; }
    bd_puts(o, "{\"ok\":true,\"result\":{\"boost\":");
    d_state_json(o, got);
    bd_puts(o, "}}\n");
    snprintf(ctx->log, sizeof ctx->log, "user %u: CPU session %s: %s%s%s%s%s; the whole state read back as expected", ctx->uid, S.pub,
             rq->has_boost ? (rq->boost ? "boost on " : "boost off ") : "", rq->epp[0] ? "EPP " : "", rq->epp[0] ? rq->epp : "", rq->has_max ? " highest clock " : "",
             rq->has_max ? (rq->has_core ? "of one core" : "of every core") : "");
out:
    (void)r;
    free(now); free(b); free(ex); free(got); free(st);
}

static void d_dispatch(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    if (rq->method == BDM_CPU_LIMITS_SET) { d_limits_set(ctx, rq, o); return; }   /* (Task 11) */
    if (rq->method == BDM_CPU_BOOST_SET) { d_boost_set(ctx, rq, o); return; }
    bd_error(o, "not-supported", "this srs-burnerd has no handler for that CPU request");
}

/* ------------------------------------------------------------------ the return (after A's CO pass; cpu_mu held). M2: highest clocks -> EPP ->
   boost -> once more the highest clocks still off start. Decided from a READ each pass; only cpw_ps_return_* with the START RECORD; the loop
   goes through EVERY item whatever an earlier one said (a return verdict MISMATCH = "written, state not clean"); the outcome is D's own
   comparison of the final read with the start values of every kind SRS touched */
static int d_ret_write(const char *reason, int what, int core, const cpw_ps_state *st, int *recfail)
{
    char wy[400];
    int rc;
    snprintf(DS.t.wkind, sizeof DS.t.wkind, "%s", what == DI_BOOST ? "boost" : what == DI_EPP ? "epp" : "max");
    if (what == DI_BOOST) snprintf(DS.t.wwhat, sizeof DS.t.wwhat, "boost:%d", st->boost);
    else if (what == DI_EPP) snprintf(DS.t.wwhat, sizeof DS.t.wwhat, "epp:%s", st->epp[0] ? st->epp : "power");
    else snprintf(DS.t.wwhat, sizeof DS.t.wwhat, "max:%d:%ld", core, st->req_max_khz[core]);
    if (what == DI_EPP && d_w4_code(st->epp) < 0) snprintf(DS.t.wwhat, sizeof DS.t.wwhat, "-"), DS.t.wkind[0] = 0;
    if (rec_write()) {   /* the start value is written ANYWAY (the safe direction), said loudly, as A's return does */
        if (!*recfail) slog(3, "CPU boost return (%s), session %s: the state folder could not be written (disk full?): the start values are written anyway", reason, S.pub);
        *recfail = 1;
    }
    if (C.progress) C.progress();
    rc = what == DI_BOOST ? cpw_ps_return_boost(C.root, st, wy, sizeof wy) : what == DI_EPP ? cpw_ps_return_epp(C.root, st, wy, sizeof wy)
                          : cpw_ps_return_max(C.root, st, core, wy, sizeof wy);
    if (C.progress) C.progress();
    if (rc != CPW_PS_OK) {
        char it[48];
        if (what == DI_MAX) snprintf(it, sizeof it, "the highest clock of Core %d", core);
        else snprintf(it, sizeof it, "%s", what == DI_BOOST ? "boost" : "EPP");
        slog(rc == CPW_PS_MISMATCH ? 5 : 4, "CPU boost return (%s): %s: %s (the return goes on)", reason, it, rc == CPW_PS_MISMATCH ? (wy[0] ? wy : "written, the state is not clean yet") : wy);
    }
    return rc;
}
static int d_ret_after_co(const char *reason, bd_buf *kinds)
{
    cpw_ps_state *now, *st;
    unsigned dk, okk = 0;
    int t, i, clean = 0, tries = 0, recfail = 0, writes = 0;
    long long t0 = clk_ms(CLOCK_MONOTONIC);
    char why[400] = "", tw[48];
    static unsigned char mx[CT_MAX_CORES], pre[CT_MAX_CORES];   /* (cpu_mu held) */
    static cpw_ps_state refbuf;                                   /* (cpu_mu held) the settle's reference read */
    cpw_ps_state *ref = &refbuf;
    int try_bad = 0, nom_seen = 0;   /* nom_seen (fix round 1, M-3): the nominal clock could not be read in an earlier try of this return */
    char try_why[200] = "";
    if (!d_live()) return 0;   /* this session has no boost tier: nothing of D's to put back */
    dk = DS.t.touched & D_ALL_KINDS;
    cpw_touched_text(dk, tw, sizeof tw);
    if (!dk) {
        bd_puts(kinds, ",{\"kind\":\"boost\",\"ok\":true,\"tries\":0,\"skipped\":true}");
        slog(5, "CPU boost return (%s), session %s: SRS changed no boost, EPP or highest clock: nothing to put back", reason, S.pub);
        return 0;
    }
    now = malloc(sizeof *now);
    st = malloc(sizeof *st);
    if (!now || !st) snprintf(why, sizeof why, "out of memory");
    memset(mx, (dk & CPW_K_MAX) ? 1 : 0, sizeof mx);   /* the cores whose highest clock this return checks: all when SRS touched max */
    for (t = 1; now && st && t <= BCP_RETURN_TRIES && !clean; t++) {
        if (t > 1 && clk_ms(CLOCK_MONOTONIC) - t0 > BCP_RETURN_MAX_MS) { snprintf(why + strlen(why), sizeof why - strlen(why), "; no more tries (time)"); break; }
        tries = t;
        try_bad = 0;
        try_why[0] = 0;
        if (C.progress) C.progress();
        if (cpw_ps_read(C.root, now) < 0) { snprintf(why, sizeof why, "the power files could not be read"); continue; }
        okk = d_start_record(now, st, why, sizeof why);
        /* 1. every highest clock that differs from its start (under the top in effect now) */
        for (i = 0; (dk & CPW_K_MAX) && (okk & CPW_K_MAX) && i < now->n; i++) if (mx[i] && d_max_differs(now, i)) { d_ret_write(reason, DI_MAX, i, st, &recfail); writes++; }
        /* 2. EPP */
        if ((dk & CPW_K_EPP) && (okk & CPW_K_EPP)) {
            if (cpw_ps_read(C.root, now) >= 0 && d_epp_differs(now)) { d_ret_write(reason, DI_EPP, 0, st, &recfail); writes++; }
        }
        /* 3. boost (cpw_ps_return_boost checks a boost-on exactly against the record's clocks) */
        if ((dk & CPW_K_BOOST) && (okk & CPW_K_BOOST)) {
            if (cpw_ps_read(C.root, now) >= 0 && (now->boost != DS.t.boost_start || now->boost_mixed)) {
                int rc, moved = 0, settled = 0, have_ref = 0, unread = 1, nom_bad = 0;
                long long ts0, t_ref = 0;
                for (i = 0; i < now->n; i++) pre[i] = (unsigned char)d_max_differs(now, i);
                writes++;
                rc = d_ret_write(reason, DI_BOOST, 0, st, &recfail);
                /* (fix round 2, N-1/N-2) the settle: the kernel raises the highest clocks of a boost-on LATER (a work item, no upper bound), so
                   read every D_SETTLE_STEP_MS (progress after each read) until BOTH (a) every core whose start highest clock is above the
                   boost-off top reads its start value - the positive sign that the raise ran - and (b) two whole-state reads at least
                   D_SETTLE_EQ_MS apart are equal; at most D_SETTLE_MS. A failed read never counts towards it. Not settled: this try is NOT
                   clean, and every core off its start (all of them when nothing could be read) joins the return */
                ts0 = clk_ms(CLOCK_MONOTONIC);
                while (clk_ms(CLOCK_MONOTONIC) - ts0 < D_SETTLE_MS) {
                    struct timespec nap = { 0, D_SETTLE_STEP_MS * 1000000L };
                    long long tn;
                    int r, a_ok = 1;
                    nanosleep(&nap, NULL);
                    r = cpw_ps_read(C.root, now);
                    if (C.progress) C.progress();
                    tn = clk_ms(CLOCK_MONOTONIC);
                    if (r < 0 || !now->usable) { have_ref = 0; unread = 1; continue; }
                    unread = 0;
                    if (DS.t.boost_start == 1) {
                        long off_top = now->nominal_khz;
                        /* (Task 7, carried Minor) no nominal clock = no boost-off top to tell "raised" from "not yet": (a) would hold for nothing,
                           so the settle fails closed - not clean, every core joins the return - and waiting longer cannot help */
                        if (off_top <= 0) { nom_bad = 1; unread = 1; break; }
                        for (i = 0; i < now->n && i < DS.t.nm; i++)
                            if (DS.t.mstart[i] > off_top + D_TOL && d_max_differs(now, i)) { a_ok = 0; break; }
                    }
                    if (!a_ok) { have_ref = 0; continue; }
                    if (!have_ref || !cpw_ps_equal(now, ref)) { *ref = *now; t_ref = tn; have_ref = 1; continue; }
                    if (tn - t_ref >= D_SETTLE_EQ_MS) { settled = 1; break; }
                }
                for (i = 0; i < now->n; i++)
                    if (!mx[i] && (unread || (!pre[i] && d_max_differs(now, i)))) { mx[i] = 1; moved++; }
                if (nom_bad) nom_seen = 1;
                if (!settled) {
                    try_bad = 1;
                    if (nom_bad) snprintf(try_why, sizeof try_why, "the CPU's nominal clock could not be read (acpi_cppc/nominal_freq), so SRS cannot tell that "
                                                                   "the highest clocks were raised again after the boost write");
                    else snprintf(try_why, sizeof try_why, "the power settings did not settle within %d ms after the boost write%s", D_SETTLE_MS,
                                  unread ? " (they could not be read)" : "");
                } else if (rc != CPW_PS_OK) {   /* (fix round 2, N-3) the writer's verdict counts for this try, also when nothing moved */
                    try_bad = 1;
                    snprintf(try_why, sizeof try_why, "the boost write did not read back as the record says");
                }
                if (rc != CPW_PS_OK || moved || !settled)
                    slog(4, "CPU boost return (%s), session %s: the boost write %s%s%s", reason, S.pub,
                         rc != CPW_PS_OK ? "did not read back as the record says" : "read back as the record says",
                         settled ? "" : nom_bad ? "; the nominal clock could not be read, so the settle cannot be shown (this try is not clean)" : "; the power settings did not settle (this try is not clean)",
                         moved ? "; it moved a highest clock: the highest clocks it moved are written back and checked too" : "");
                if (moved && !(DS.t.touched & CPW_K_MAX)) {
                    DS.t.touched |= CPW_K_MAX;
                    if (rec_write()) recfail = 1;
                    if (C.progress) C.progress();
                }
                if (moved) dk |= CPW_K_MAX;
            }
        }
        /* 4. a whole-state read; once more every highest clock still off its start (the boost-off ceiling clamped it, or boost 1 did not
           bring it back), then read again */
        if (cpw_ps_read(C.root, now) < 0) { snprintf(why, sizeof why, "the power files could not be read after the return"); continue; }
        for (i = 0; (dk & CPW_K_MAX) && (okk & CPW_K_MAX) && i < now->n; i++)
            if (mx[i] && d_max_differs(now, i)) { d_ret_write(reason, DI_MAX, i, st, &recfail); writes++; }
        if (cpw_ps_read(C.root, now) < 0) { snprintf(why, sizeof why, "the power files could not be read after the return"); continue; }
        d_cur_from(now);
        {   /* the outcome: every touched kind at its start value, read back */
            int bad_b = (dk & CPW_K_BOOST) && (now->boost != DS.t.boost_start || now->boost_mixed), bad_e = (dk & CPW_K_EPP) && d_epp_differs(now), bad_m = -1;
            for (i = 0; (dk & CPW_K_MAX) && i < now->n && bad_m < 0; i++) if (mx[i] && d_max_differs(now, i)) bad_m = i;
            if ((dk & ~okk) && !why[0]) snprintf(why, sizeof why, "the start record does not fit this PC");
            if (nom_seen && !bad_b && !bad_e && bad_m < 0 && !(dk & ~okk) && !try_bad) {
                /* (fix round 1, M-3) the settle's own rule, not one read in range: two equal whole-state reads at least D_SETTLE_EQ_MS apart (every
                   core is already at its start: that is the positive evidence) */
                struct timespec nap = { 0, (D_SETTLE_EQ_MS + 5) * 1000000L };
                slog(5, "CPU boost return (%s), session %s: the nominal clock could not be read earlier in this return, so this try is clean only with two equal whole-state reads %d ms apart", reason, S.pub, D_SETTLE_EQ_MS + 5);
                *ref = *now;
                nanosleep(&nap, NULL);
                if (C.progress) C.progress();
                if (cpw_ps_read(C.root, now) < 0 || !now->usable || !cpw_ps_equal(now, ref)) {
                    try_bad = 1;
                    snprintf(try_why, sizeof try_why, "the nominal clock could not be read and the power settings were not steady (two reads %d ms apart differ)", D_SETTLE_EQ_MS + 5);
                }
            }
            if (!bad_b && !bad_e && bad_m < 0 && !(dk & ~okk) && !try_bad) clean = 1;
            else if (!bad_b && !bad_e && bad_m < 0 && !(dk & ~okk)) snprintf(why, sizeof why, "%s", try_why);
            else if (!(dk & ~okk) || !why[0]) {
                size_t l = (size_t)snprintf(why, sizeof why, "after the return");
                if (bad_b) l += (size_t)snprintf(why + l, sizeof why - l, " boost reads %d (start %d)", now->boost, DS.t.boost_start);
                if (bad_e && l < sizeof why) l += (size_t)snprintf(why + l, sizeof why - l, "%s EPP differs from its start", bad_b ? "," : "");
                if (bad_m >= 0 && l < sizeof why)
                    snprintf(why + l, sizeof why - l, "%s Core %d's highest clock reads %ld MHz (start %ld MHz)", (bad_b || bad_e) ? "," : "", bad_m, d_mhz(now->max_khz[bad_m]), d_mhz(DS.t.mstart[bad_m]));
            }
        }
    }
    if (clean) { DS.t.wkind[0] = DS.t.wwhat[0] = 0; }
    cpw_touched_text(dk, tw, sizeof tw);
    bd_putf(kinds, ",{\"kind\":\"boost\",\"ok\":%s,\"tries\":%d,\"touched\":\"%s\"", clean ? "true" : "false", tries, tw);
    if (recfail) bd_puts(kinds, ",\"saved\":false");
    if (!clean) { bd_puts(kinds, ",\"why\":"); bd_jstr(kinds, why[0] ? why : "not confirmed"); }
    bd_puts(kinds, "}");
    if (clean) slog(5, "CPU boost return (%s), session %s: boost, EPP and the highest clocks are back at their start values (read back; %d write%s)", reason, S.pub, writes, writes == 1 ? "" : "s");
    else slog(3, "CPU boost return (%s), session %s: the start values could NOT be confirmed back (%s); restart the PC to get the kernel's own values back", reason, S.pub, why);
    free(now);
    free(st);
    return clean ? 0 : -1;
}

/* (Task 13) the earlier boot's record in the window's words: the same items and order as the client's ctune_earlier_items (cpu_tune.c) reads them from
   status earlier_boot - CO (A's record: every core whose value differs from its start), limits, boost, EPP, highest clocks - so the journal line that
   Problems and errors shows is the window's crash banner sentence. Reads only */
static const char *d_tier_epp(const d_tier *t, const signed char *code);
static void d_crash_sentence(char *b, size_t n)
{
    static const char *const ln[CS_LIM_N] = { "PPT", "TDC", "EDC", "Tctl" }, *const lu[CS_LIM_N] = { "W", "A", "A", "C" };
    char it[600] = "";
    size_t l = 0;
    int k = 0, i, top = 0;
#define IT(...) do { if (l < sizeof it) l += (size_t)snprintf(it + l, sizeof it - l, "%s", k ? ", " : ""); if (l < sizeof it) l += (size_t)snprintf(it + l, sizeof it - l, __VA_ARGS__); k++; } while (0)
    if (prev.have) for (i = 0; i < prev.r.n && i < CT_MAX_CORES; i++) if (prev.r.cur[i] != prev.r.start[i]) IT("core %d CO %d", prev.r.core[i], prev.r.cur[i]);
    if (RL_ok && RL.lhave && RL.ltouched) for (i = 0; i < CS_LIM_N; i++) if (RL.lcur[i] != RL.lstart[i]) IT("%s %d %s", ln[i], RL.lcur[i], lu[i]);
    if (RL_ok && RL.have) {
        const char *e0 = d_tier_epp(&RL, RL.estart), *e1 = d_tier_epp(&RL, RL.ecur);
        if ((RL.touched & CPW_K_BOOST) && RL.boost_cur != RL.boost_start) IT("boost %s", RL.boost_cur ? "on" : "off");
        if ((RL.touched & CPW_K_EPP) && strcmp(e0, e1)) IT("EPP %s", e1);
        if (RL.touched & CPW_K_MAX) {
            for (i = 0; i < RL.nm; i++) if (d_mhz(RL.mcur[i]) > top) top = (int)d_mhz(RL.mcur[i]);
            for (i = 0; i < RL.nm; i++)
                if (d_mhz(RL.mcur[i]) != d_mhz(RL.mstart[i]) && (RL.boost_start == RL.boost_cur || d_mhz(RL.mcur[i]) < top)) IT("core %d highest clock %ld MHz", i, d_mhz(RL.mcur[i]));
        }
    }
#undef IT
    if (k) snprintf(b, n, "The PC went down while SRS had set: %s. After a restart the BIOS values are back.", it);
    else snprintf(b, n, "The PC went down while a CPU session of SRS was open, before it had changed a value. After a restart the BIOS values are back.");
}
static char d_crash_said[700];   /* (Task 13) d_load(0): the sentence, until the first of D's two journal lines has said it */

/* ------------------------------------------------------------------ a restart: the tier comes back with the session (1), or an earlier
   boot's tier is kept as the next begin's evidence (0). Nothing is written here */
static void d_load(int same_boot)
{
    if (same_boot) {
        memset(&DS, 0, sizeof DS);
        if (RL_ok && (RL.have || RL.lhave)) {
            DS.t = RL;
            snprintf(DS.pub, sizeof DS.pub, "%s", S.pub);
            DS.nwrites = (DS.t.touched & D_ALL_KINDS) ? 1 : 0;   /* boost / EPP / highest-clock writes only (fix round 1, M-8) */
            DS.lwrites = DS.t.ltouched ? 1 : 0;
            if (RL.have)
                slog(4, "CPU session %s: its boost part comes back with it (boost %d at the start, touched: %s%s)", S.pub, DS.t.boost_start, DS.t.touched & CPW_K_BOOST ? "boost " : "",
                     DS.t.touched & (CPW_K_EPP | CPW_K_MAX) ? "EPP/highest clock" : "");
            if (RL.lhave) {
                DS.lcn = d_codename();   /* (M3) read once, here, for the restored session */
                slog(4, "CPU session %s: its limits part comes back with it (start PPT %d W, TDC %d A, EDC %d A, Tctl %d C; %s)", S.pub, DS.t.lstart[0], DS.t.lstart[1],
                     DS.t.lstart[2], DS.t.lstart[3], DS.t.ltouched ? "a limit was changed" : "no limit changed");
            }
        }
        return;
    }
    d_crash_sentence(d_crash_said, sizeof d_crash_said);   /* (Task 13) the first of D's two lines below starts with it */
    if (RL_ok && RL.lhave && RL.ltouched) d_lprev_keep();   /* (Task 11 fix round 1, I-2) the limits evidence, on its own */
    if (RL_ok && RL.have && (RL.touched & D_ALL_KINDS)) {   /* (fix round 1) else an older evidence stays as it is */
        DPREV = RL;
        DPREV.lhave = DPREV.ltouched = 0;   /* (Task 11) the boost evidence only: the limits keep their own (cpu-limits-prev) */
        DPREV.lwrite[0] = 0;
        DPREV.touched &= ~(unsigned)CPW_K_LIM;
        if (!strcmp(DPREV.wkind, "lim")) DPREV.wkind[0] = DPREV.wwhat[0] = 0;
        dprev_damaged = 0;
        dprev_nack = 0;
        dprev_uid = prev.have ? prev.r.uid : 0;   /* (A's prev_set ran just before: the record's owner) */
        d_prev_save();
        slog(4, "%s%sThe earlier boot's CPU session had changed boost / EPP / the highest clock (boost %d -> %d): nothing is written now; the next begin "
                "checks that the kernel no longer shows those test values", d_crash_said, d_crash_said[0] ? " " : "", RL.boost_start, RL.boost_cur);
        d_crash_said[0] = 0;
    }
}

/* ------------------------------------------------------------------ (Task 7) status "cpu"."boost", earlier_boot."boost"
   D's own snapshot, taken at the end of each of D's hooks (they all run under cpu_mu, so DS is stable there). The status hook never takes
   cpu_mu and never holds D's lock while it takes A's snap_mu (the two are taken one after the other, never nested) */
static pthread_mutex_t dsn_mu = PTHREAD_MUTEX_INITIALIZER;
static struct { int have; char pub[BS_PUB_LEN + 1]; d_tier t; } DSN;
/* the kernel's power files as status last read them (at most once a second): the write gate's reading and the EPP lock */
static struct { long long at; int reading; int comparable; char why[400]; int epp_locked; char epp_why[sizeof ((cpw_ps_state *)0)->epp_why]; } DSP;

static void d_snap(void)
{
    pthread_mutex_lock(&dsn_mu);
    DSN.have = d_live() || d_llive();   /* (Task 11 fix round 1) a session may have a limits part without a boost part */
    if (DSN.have) { DSN.t = DS.t; snprintf(DSN.pub, sizeof DSN.pub, "%s", DS.pub); }
    else memset(&DSN, 0, sizeof DSN);
    pthread_mutex_unlock(&dsn_mu);
}
static void d_begin_h(const bd_ctx *ctx, const bd_request *rq, bd_buf *o) { d_begin(ctx, rq, o); d_snap(); }
static void d_dispatch_h(bd_ctx *ctx, const bd_request *rq, bd_buf *o) { d_dispatch(ctx, rq, o); d_snap(); }
static int d_ret_after_co_h(const char *reason, bd_buf *kinds)   /* (Task 11) owner M2: after A's CO pass, the limits, then the clocks */
{
    int rl = d_lim_ret(reason, kinds), rc = d_ret_after_co(reason, kinds);
    d_snap();
    return rl || rc ? -1 : 0;
}
static void d_load_h(int same_boot) { d_load(same_boot); d_snap(); }

/* the EPP word of a tier's codes: one word when every policy has it, "mixed" when they differ, "other" when SRS cannot name one */
static const char *d_tier_epp(const d_tier *t, const signed char *code)
{
    int k;
    for (k = 0; k < t->ne; k++) if (code[k] < 0 || code[k] > 3) return "other";
    for (k = 1; k < t->ne; k++) if (code[k] != code[0]) return "mixed";
    return t->ne ? d_w4[(int)code[0]] : "other";
}
/* {"boost":B,"epp":"word","cores":[{"core":N,"max_mhz":M}...]} for a tier's start (cur = 0) or current (cur = 1) values */
static void d_tier_json(bd_buf *o, const d_tier *t, int cur)
{
    int i;
    bd_putf(o, "{\"boost\":%d,\"epp\":", cur ? t->boost_cur : t->boost_start);
    bd_jstr(o, d_tier_epp(t, cur ? t->ecur : t->estart));
    bd_puts(o, ",\"cores\":[");
    for (i = 0; i < t->nm; i++) bd_putf(o, "%s{\"core\":%d,\"max_mhz\":%ld}", i ? "," : "", i, d_mhz(cur ? t->mcur[i] : t->mstart[i]));
    bd_puts(o, "]}");
}
static void d_status(bd_buf *o, unsigned uid)
{
    bd_cpu_gates g;
    d_tier t;
    char pub[BS_PUB_LEN + 1], wwhy[400] = "", epp_why[sizeof DSP.epp_why] = "";
    int have, live = 0, wok = 0, epp_locked = 0, k;
    (void)uid;
    gates_get(&g);
    /* the write gate: the CO gate's static part (no SMU command), the agreement and cpu.conf, and a reading of the power files */
    if (!C.configured) snprintf(wwhy, sizeof wwhy, "the CPU part of srs-burnerd is not set up");
    else if (!cs_write_static(C.root, wwhy, sizeof wwhy)) { /* A's reason stands */ }
    else if (g.agreement != BD_CPU_AGREEMENT_VERSION) snprintf(wwhy, sizeof wwhy, "the CPU tuning agreement is not accepted (the file holds version %d; this build needs %d)", g.agreement, BD_CPU_AGREEMENT_VERSION);
    else if (!g.conf_ok) snprintf(wwhy, sizeof wwhy, "%s", g.conf_why[0] ? g.conf_why : "cpu.conf is not valid");
    else {
        /* (fix round 1, I-1) RULE: no sysfs read under dsn_mu (d_snap takes it on the return thread, under cpu_mu). dsn_mu is held only to test
           the cache and set DSP.reading, and again to store the result; the read itself runs unlocked. A read already in flight, or a cache
           younger than 1 s, is answered from the cache */
        long long now = clk_ms(CLOCK_MONOTONIC);
        int do_read = 0, cmp, el;
        char cwhy[400], cew[sizeof DSP.epp_why];
        pthread_mutex_lock(&dsn_mu);
        if (!DSP.reading && (!DSP.at || now - DSP.at > 1000 || now < DSP.at)) { DSP.reading = 1; do_read = 1; }
        pthread_mutex_unlock(&dsn_mu);
        if (do_read) {
            cpw_ps_state *s = malloc(sizeof *s);
            cmp = 0; el = 0; cwhy[0] = 0; cew[0] = 0;
            if (!s) snprintf(cwhy, sizeof cwhy, "out of memory");
            else if (cpw_ps_read(C.root, s) < 0 || !s->usable || !s->ok) snprintf(cwhy, sizeof cwhy, "%s", s->why[0] ? s->why : "the CPU's power files could not be read");
            else if (!d_in_grant(s)) snprintf(cwhy, sizeof cwhy, "this PC has a CPU beyond policy%d, the last power file srs-burnerd may write", CPW_MAX_POLICY);
            else if (s->boost < 0) snprintf(cwhy, sizeof cwhy, "this PC has no boost switch (cpufreq/boost)");
            else { cmp = 1; el = s->epp_locked; snprintf(cew, sizeof cew, "%s", s->epp_locked ? s->epp_why : ""); }
            free(s);
            pthread_mutex_lock(&dsn_mu);
            DSP.at = clk_ms(CLOCK_MONOTONIC);
            DSP.comparable = cmp; DSP.epp_locked = el;
            snprintf(DSP.why, sizeof DSP.why, "%s", cwhy);
            snprintf(DSP.epp_why, sizeof DSP.epp_why, "%s", cew);
            DSP.reading = 0;
            pthread_mutex_unlock(&dsn_mu);
        }
        pthread_mutex_lock(&dsn_mu);
        if (!DSP.at) snprintf(wwhy, sizeof wwhy, "the CPU's power files have not been read yet");
        else if (DSP.comparable) wok = 1;
        else snprintf(wwhy, sizeof wwhy, "%s", DSP.why);
        epp_locked = DSP.epp_locked;
        snprintf(epp_why, sizeof epp_why, "%s", DSP.epp_why);
        pthread_mutex_unlock(&dsn_mu);
    }
    pthread_mutex_lock(&dsn_mu);
    have = DSN.have;
    if (have) { t = DSN.t; snprintf(pub, sizeof pub, "%s", DSN.pub); }
    else { memset(&t, 0, sizeof t); pub[0] = 0; }
    pthread_mutex_unlock(&dsn_mu);
    if (have) {   /* the session this snapshot belongs to must still be A's open or returning one */
        pthread_mutex_lock(&snap_mu);
        live = snap.state != CP_NONE && !strcmp(snap.pub, pub);
        pthread_mutex_unlock(&snap_mu);
    }
    if (live && t.have) for (k = 0; k < t.ne; k++) if (t.estart[k] < 0 && !epp_locked) {
        epp_locked = 1;
        snprintf(epp_why, sizeof epp_why, "this PC's EPP at the session's start is not one SRS can put back");
    }
    bd_puts(o, ",\"boost\":{\"write\":");
    bd_jstr(o, wok ? "ok" : "read-only");
    bd_puts(o, ",\"why\":");
    bd_jstr(o, wok ? "" : wwhy);
    bd_puts(o, ",\"start\":");
    if (live && t.have) d_tier_json(o, &t, 0); else bd_puts(o, "null");
    bd_puts(o, ",\"cur\":");
    if (live && t.have) d_tier_json(o, &t, 1); else bd_puts(o, "null");
    bd_putf(o, ",\"epp_locked\":%s,\"epp_why\":", epp_locked ? "true" : "false");
    bd_jstr(o, epp_locked ? epp_why : "");
    bd_putf(o, "},\"agreement_needed\":%d", BD_CPU_AGREEMENT_VERSION);
    d_lim_status(o, live, &t);   /* (Task 11) */
}

/* earlier_boot's "boost": the earlier session's boost tier from cpu-co-prev's text (the record was trusted when it was moved there; a
   line that does not read here still leaves "boost":null - never a guess). A record without chain D's lines (A's format): null */
static int d_earlier_parse(const char *text, d_tier *t)
{
    char *b = strdup(text), *line, *sv = NULL;
    int ok = 1, seen = 0, k, nec = 0, nmc = 0, ecpu_cur[D_NPOL];
    memset(t, 0, sizeof *t);
    if (!b) return 0;
    for (line = strtok_r(b, "\n", &sv); line && ok; line = strtok_r(NULL, "\n", &sv)) {
        char *eq = strstr(line, " = "), *val;
        unsigned u;
        if (!eq) continue;
        *eq = 0;
        val = eq + 3;
        for (k = 0; k < DK_N && strcmp(d_keys[k], line); k++) ;
        if (k == DK_N) continue;
        seen |= 1 << k;
        switch (k) {
        case 0: case 1: if (strcmp(val, "0") && strcmp(val, "1")) ok = 0; else *(k ? &t->boost_cur : &t->boost_start) = val[0] - '0'; break;
        case 2: ok = d_parse_epp(val, t->ecpu, t->estart, &t->ne); break;
        case 3: ok = d_parse_epp(val, ecpu_cur, t->ecur, &nec); break;
        case 4: ok = d_parse_max(val, t->mstart, &t->nm); break;
        case 5: ok = d_parse_max(val, t->mcur, &nmc); break;
        case 6: ok = !cpw_touched_parse(val, &u); if (ok) t->touched = u; break;
        case 7: snprintf(t->wkind, sizeof t->wkind, "%s", val); break;
        case 8: snprintf(t->wwhat, sizeof t->wwhat, "%s", val); break;
        default: break;
        }
    }
    free(b);
    if (!ok || seen != (1 << DK_N) - 1 || nec != t->ne || nmc != t->nm) return 0;
    t->have = 1;
    return 1;
}
static void d_earlier(bd_buf *o, const char *rec_text)
{
    d_tier t;
    char tw[48], *tok, *sv = NULL;
    int first = 1;
    d_lim_earlier(o, rec_text);   /* (Task 11) "limits" first: the boost part below returns early */
    if (!rec_text || !d_earlier_parse(rec_text, &t)) { bd_puts(o, ",\"boost\":null"); return; }
    cpw_touched_text(t.touched & ~(unsigned)CPW_K_LIM, tw, sizeof tw);   /* (fix round 1, Minor 6) no limit data in the boost object */
    bd_puts(o, ",\"boost\":{\"touched\":[");
    if (strcmp(tw, "-")) for (tok = strtok_r(tw, ",", &sv); tok; tok = strtok_r(NULL, ",", &sv)) { bd_puts(o, first ? "\"" : ",\""); bd_puts(o, tok); bd_puts(o, "\""); first = 0; }
    bd_puts(o, "],\"start\":");
    d_tier_json(o, &t, 0);
    bd_puts(o, ",\"cur\":");
    d_tier_json(o, &t, 1);
    bd_puts(o, ",\"write\":");
    if (strcmp(t.wwhat, "-") && (!strcmp(t.wkind, "boost") || !strcmp(t.wkind, "epp") || !strcmp(t.wkind, "max"))) bd_jstr(o, t.wwhat); else bd_puts(o, "null");
    bd_puts(o, "}");
}

/* ==================================================================== chain D (4.0 CPU writes) Task 11
 * The PBO limits (PPT, TDC, EDC, Tctl) in the SAME CPU session (burnerd_cpu.h, the chain D part). The limits share the boost tier's
 * touched / write_kind / write_what lines, so a session has a limits part only when it has a boost part. Every limit write goes
 * through cs_smu_lim_set (A's one write function, under smu_mu); every read of them through cpw_pm_limits (chain C's reader under
 * cs_smu_lock, real reads only). The fused Tjmax is not mapped in the PM table (IR-16): tjmax is -1 and Tctl may only be lowered from
 * its start value (R-10). No SMU "get" message; no PM read outside a begin, a cpu_limits_set or a return. */
static const char *const d_lname[CS_LIM_N] = { "PPT", "TDC", "EDC", "Tctl" };
static const char *const d_lkey[CS_LIM_N] = { "ppt", "tdc", "edc", "tctl" };
static const char *const d_lunit[CS_LIM_N] = { "W", "A", "A", "C" };
static const int d_lhi[CS_LIM_N] = { 1000, 1000, 1000, 115 };   /* a limit SRS keeps: 1 .. these (C's PM ranges: above 0, the top included) */
#define D_LIM_POLL_MS 1000          /* after a limit write: read the four limits every D_LIM_POLL_STEP_MS for up to this long (at least one whole read) */
#define D_LIM_POLL_STEP_MS 50
static struct { char code[32], why[400]; } DL;   /* the begin's verdict on the limits part ("" = it has one) */
static int d_tj_begun;                          /* a begin ran in this service run: tjmax was "read" (none mapped): status says "none" */

/* "88,75,150,89": four whole numbers 1 .. d_lhi, no leading zero, no space */
static int d_lim_parse(const char *val, int *v)
{
    char b[64], *tok, *sv = NULL;
    int c = 0;
    long long x;
    if (!*val || strlen(val) >= sizeof b || val[0] == ',' || val[strlen(val) - 1] == ',' || strstr(val, ",,")) return 0;
    snprintf(b, sizeof b, "%s", val);
    for (tok = strtok_r(b, ",", &sv); tok; tok = strtok_r(NULL, ",", &sv)) {
        if (c >= CS_LIM_N || !whole(tok, 1, d_lhi[c], &x)) return 0;
        v[c++] = (int)x;
    }
    return c == CS_LIM_N;
}
/* write_what of a limit write, "ppt:120": the limit (CS_LIM_*), -1 = not one */
static int d_lim_what(const char *v)
{
    int i;
    long long x;
    for (i = 0; i < CS_LIM_N; i++) {
        size_t l = strlen(d_lkey[i]);
        if (!strncmp(v, d_lkey[i], l) && v[l] == ':') return whole(v + l + 1, 1, d_lhi[i], &x) ? i : -1;
    }
    return -1;
}
/* (release ruling 2026-12-10, owner-approved) the highest PPT / TDC / EDC this session may set: the administrator's maximum, or the session's
   start value when that is higher (a lowering from the BIOS start is always allowed; above the start value the window and the command warn
   first). Tctl keeps its own rule (only lower than its start value: R-10). mx <= 0 (no maximum in force) stays as it is: the callers fail closed */
static int d_lim_top(int i, int mx)
{
    if (i == CS_LIM_TCTL || mx <= 0 || !DS.t.lhave) return mx;
    return DS.t.lstart[i] > mx ? DS.t.lstart[i] : mx;
}
static void d_lim_obj(bd_buf *o, const int *v)
{
    bd_putf(o, "{\"ppt\":%d,\"tdc\":%d,\"edc\":%d,\"tctl\":%d}", v[0], v[1], v[2], v[3]);
}
/* the record's limits tier (fix round 1, I-1: its own touched marker and last write): lim_start, lim_cur, lim_touched, lim_write */
static void d_lim_put(bd_buf *rec, const d_tier *t)
{
    bd_putf(rec, "lim_start = %d,%d,%d,%d\nlim_cur = %d,%d,%d,%d\nlim_touched = %d\nlim_write = %s\n", t->lstart[0], t->lstart[1], t->lstart[2], t->lstart[3],
            t->lcur[0], t->lcur[1], t->lcur[2], t->lcur[3], t->ltouched ? 1 : 0, t->lwrite[0] ? t->lwrite : "-");
}
/* a refusal after nothing, or after part, of a request was written (fix round 1, M1): the sentence ends "Nothing was sent", or "Nothing more was
   sent" with "applied" (the four limits as read back after the limits already written) */
static void d_lim_refuse(bd_buf *o, const char *code, const char *base, int napplied)
{
    char msg[1200];
    if (!napplied) { snprintf(msg, sizeof msg, "%s. Nothing was sent", base); bd_error(o, code, msg); return; }
    snprintf(msg, sizeof msg, "%s. Nothing more was sent; the limit%s written before it in this request %s applied and read back (\"applied\")", base,
             napplied == 1 ? "" : "s", napplied == 1 ? "is" : "are");
    bd_puts(o, "{\"ok\":false,\"error\":");
    bd_jstr(o, msg);
    bd_puts(o, ",\"code\":");
    bd_jstr(o, code);
    bd_puts(o, ",\"applied\":");
    d_lim_obj(o, DS.t.lcur);
    bd_puts(o, "}\n");
}
static int d_codename(void)
{
    cs_read *p = malloc(sizeof *p);
    int c = -1;
    if (p) { cs_precheck(C.root, p); c = p->codename; free(p); }   /* (the driver's codename file; sends nothing) */
    return c;
}
/* may limit i be changed in this session? 1 = yes; 0 = no (why): no confirmed message for this CPU, or its start value is one SRS cannot send back */
static int d_lim_wok(int cn, int i, char *why, size_t n)
{
    unsigned arg;
    if (!cs_lim_ok(cn, i)) {
        snprintf(why, n, "this CPU (%s) has no confirmed %s message, so SRS does not change %s (read-only)", cs_codename_name(cn) ? cs_codename_name(cn) : "an unknown family", d_lname[i], d_lname[i]);
        return 0;
    }
    if (DS.t.lhave && cs_lim_arg(cn, i, DS.t.lstart[i], &arg)) {
        snprintf(why, n, "%s's start value %d %s is outside what SRS can send back, so SRS does not change it (read-only)", d_lname[i], DS.t.lstart[i], d_lunit[i]);
        return 0;
    }
    return 1;
}
/* the four limits read back match want[] (each READ, within 0.5: cs_lim_match); a limit that was not read never matches */
static int d_lim_match(const cpw_limits *L, const int *want)
{
    int k;
    if (L->state != COS_OK) return 0;
    for (k = 0; k < CS_LIM_N; k++) if (L->v[k] < 0 || !cs_lim_match(L->v[k], want[k])) return 0;
    return 1;
}
/* the read values into cur[] (rounded; a limit that was not read, or is outside what SRS keeps, stays as it was) */
static void d_lim_cur_from(const cpw_limits *L, int *cur)
{
    int k;
    if (L->state != COS_OK) return;
    for (k = 0; k < CS_LIM_N; k++) {
        int x = (int)(L->v[k] + 0.5);
        if (L->v[k] >= 0 && x >= 1 && x <= d_lhi[k]) cur[k] = x;
    }
}

/* ------------------------------------------------------------------ begin: the four start limits (one cpw_pm_limits), the tier on disk */
/* ------------------------------------------------------------------ (fix round 1, I-2) an earlier boot's limits as evidence: a kexec (or any restart
   that does not reset the SMU) keeps SRS's test limits, and the next begin would take them as start values. Kept in D's own state file beside A's
   records (whole, synced, 0600, root's only), bound to the boot it was kept in and its owner; dropped only after a real comparison showed no test
   value, or by its owner's / root's accept_current_limits (another user's accept_current_limits begins but keeps it), as the boost evidence */
#define D_LPREV_NAME "cpu-limits-prev"
static struct { int have, damaged; unsigned uid, ack[8]; int nack; int lstart[CS_LIM_N], lcur[CS_LIM_N]; char lwrite[24]; } DLP;
static void d_lprev_save(void)
{
    bd_buf b = { 0 };
    bd_puts(&b, "# srs-burnerd: an earlier boot's CPU session had changed the PBO limits (the evidence). Root's only.\n");
    bd_putf(&b, "boot = %s\nuid = %u\n", bs_boot_id(), DLP.uid);
    bd_putf(&b, "lim_start = %d,%d,%d,%d\nlim_cur = %d,%d,%d,%d\nlim_write = %s\n", DLP.lstart[0], DLP.lstart[1], DLP.lstart[2], DLP.lstart[3],
            DLP.lcur[0], DLP.lcur[1], DLP.lcur[2], DLP.lcur[3], DLP.lwrite[0] ? DLP.lwrite : "-");
    if (!b.b || b.full || !bs_boot_id()[0] || bs_state_put(D_LPREV_NAME, b.b))
        slog(3, "the earlier boot's limits evidence could not be written to the state folder (%s): it is kept in memory for this run only", strerror(errno));
    bd_buf_free(&b);
}
static void d_lprev_clear(const char *why)
{
    if (DLP.have || DLP.damaged) slog(4, "the earlier boot's limits evidence (%s) is cleared: %s", D_LPREV_NAME, why);
    memset(&DLP, 0, sizeof DLP);
    bs_state_drop(D_LPREV_NAME);
}
/* read cpu-limits-prev when the memory holds none (a later start of the service in the same boot) */
static void d_lprev_load(void)
{
    char *buf, *line, *sv = NULL, why[300] = "";
    int g, bad = 0, seen = 0;
    long long u = 0;
    if (DLP.have || DLP.damaged || !(buf = malloc(4096))) return;
    g = bs_state_get(D_LPREV_NAME, buf, 4096, why, sizeof why);
    if (g == 0) { free(buf); return; }
    if (g < 0) bad = 1;
    for (line = g > 0 ? strtok_r(buf, "\n", &sv) : NULL; line && !bad; line = strtok_r(NULL, "\n", &sv)) {
        char *eq = strstr(line, " = ");
        if (line[0] == '#') continue;
        if (!eq) { bad = 1; break; }
        *eq = 0;
        if (!strcmp(line, "boot")) { size_t l = strlen(eq + 3); bad = (seen & 1) || l < 8 || l >= 64 || strspn(eq + 3, "0123456789abcdef-") != l; seen |= 1; }
        else if (!strcmp(line, "uid")) { bad = (seen & 2) || !whole(eq + 3, 0, 4294967294LL, &u); seen |= 2; }
        else if (!strcmp(line, "lim_start")) { bad = (seen & 4) || !d_lim_parse(eq + 3, DLP.lstart); seen |= 4; }
        else if (!strcmp(line, "lim_cur")) { bad = (seen & 8) || !d_lim_parse(eq + 3, DLP.lcur); seen |= 8; }
        else if (!strcmp(line, "lim_write")) {
            bad = (seen & 16) || (strcmp(eq + 3, "-") && (strlen(eq + 3) >= sizeof DLP.lwrite || d_lim_what(eq + 3) < 0));
            if (!bad && strcmp(eq + 3, "-")) snprintf(DLP.lwrite, sizeof DLP.lwrite, "%s", eq + 3);
            seen |= 16;
        } else bad = 1;
    }
    if (!bad && seen != 31) bad = 1;
    if (bad) {
        memset(&DLP, 0, sizeof DLP);
        DLP.damaged = 1;
        slog(3, "the earlier boot's limits evidence %s cannot be trusted (%s): the next begin needs accept_current_limits to change limits", D_LPREV_NAME, why[0] ? why : "not valid");
    } else { DLP.have = 1; DLP.uid = (unsigned)u; }
    free(buf);
}
/* does the reading still show the earlier boot's test limits? 1 = ANY limit that boot changed (lim_cur differs from lim_start, or the write in
   flight) still reads its test value (controller ruling, round 1: a partial reset still asks - fail closed; a coincidence costs one question);
   0 = none does (a real reset), or that boot changed none. A limit that cannot be read now counts as still at its test value. hit = the words */
static int d_lprev_hit(const cpw_limits *L, char *hit, size_t n)
{
    int i, hits = 0, wi = d_lim_what(DLP.lwrite[0] ? DLP.lwrite : "-"), wv = 0;
    size_t l = 0;
    hit[0] = 0;
    if (wi >= 0) wv = atoi(strchr(DLP.lwrite, ':') + 1);
    for (i = 0; i < CS_LIM_N; i++) {
        int t1 = DLP.lcur[i] != DLP.lstart[i], t2 = wi == i && wv != DLP.lstart[i];
        if (!t1 && !t2) continue;
        if (L->v[i] < 0) {   /* (not readable now: never taken as "reset") */
            if (l < n) l += (size_t)snprintf(hit + l, n - l, "%s%s cannot be read", l ? ", " : "", d_lname[i]);
            hits++;
            continue;
        }
        if (!(t1 && cs_lim_match(L->v[i], DLP.lcur[i])) && !(t2 && cs_lim_match(L->v[i], wv))) continue;   /* this one was reset */
        if (l < n) l += (size_t)snprintf(hit + l, n - l, "%s%s reads %.0f %s", l ? ", " : "", d_lname[i], L->v[i], d_lunit[i]);
        hits++;
    }
    return hits > 0;
}
/* d_load(0): the earlier boot's limits tier (RL: trusted, touched) becomes the evidence; an older evidence is replaced */
static void d_lprev_keep(void)
{
    memset(&DLP, 0, sizeof DLP);
    DLP.have = 1;
    DLP.uid = prev.have ? prev.r.uid : 0;   /* (A's prev_set ran just before: the record's owner) */
    memcpy(DLP.lstart, RL.lstart, sizeof DLP.lstart);
    memcpy(DLP.lcur, RL.lcur, sizeof DLP.lcur);
    snprintf(DLP.lwrite, sizeof DLP.lwrite, "%s", RL.lwrite);
    d_lprev_save();
    slog(4, "%s%sThe earlier boot's CPU session had changed the PBO limits (start PPT %d / TDC %d / EDC %d / Tctl %d, last read %d / %d / %d / %d): nothing is written now; "
            "the next begin checks that the PC reset them", d_crash_said, d_crash_said[0] ? " " : "", RL.lstart[0], RL.lstart[1], RL.lstart[2], RL.lstart[3], RL.lcur[0], RL.lcur[1], RL.lcur[2], RL.lcur[3]);
    d_crash_said[0] = 0;   /* (Task 13) said once: the boost line after it does not repeat it */
}
static int d_lacked(unsigned uid)
{
    int a;
    for (a = 0; a < DLP.nack; a++) if (DLP.ack[a] == uid) return 1;
    return 0;
}

/* ------------------------------------------------------------------ begin: the four start limits (one cpw_pm_limits), the tier on disk. The limits
   part depends only on the CPU (confirmed limit rows) and a reading of them (fix round 1, I-1: not on the boost part) */
static void d_lim_begin(bd_buf *o, const bd_ctx *ctx, const bd_request *rq)
{
    bd_cpu_gates g;
    cpw_limits L;
    char why[600] = "", hit[200] = "";
    const char *code = NULL;
    int cn, i, any = 0, first = 1;
    memset(&DL, 0, sizeof DL);
    __atomic_store_n(&d_tj_begun, 1, __ATOMIC_SEQ_CST);   /* (status reads it without cpu_mu) */
    cpw_pm_limits_progress(C.progress);   /* (a read can wait for the PM table's limiter: the service's watchdog hears from it) */
    DS.lcn = cn = d_codename();   /* (fix round 1, M3) cached for the session: the return never depends on reading it again */
    for (i = 0; i < CS_LIM_N; i++) any |= cs_lim_ok(cn, i);
    d_lprev_load();
    if (!any) {
        code = "limits-read-only";
        snprintf(why, sizeof why, "this CPU (%s) has no confirmed limit messages: PPT, TDC, EDC and Tctl are read-only", cs_codename_name(cn) ? cs_codename_name(cn) : "an unknown family");
    } else {
        if (C.progress) C.progress();
        if (cpw_pm_limits(C.root, &L) || L.v[0] < 0 || L.v[1] < 0 || L.v[2] < 0 || L.v[3] < 0) {
            code = "limits-unreadable";
            if (L.state == COS_OK) {
                for (i = 0; i < CS_LIM_N && L.v[i] >= 0; i++) ;
                snprintf(why, sizeof why, "the PM table's %s limit could not be read (out of range or not mapped), so SRS has no start values: the limits are not changed in this session", d_lname[i]);
            } else snprintf(why, sizeof why, "the limits could not be read from the PM table (%s), so SRS has no start values: the limits are not changed in this session", L.why);
            if (DLP.have || DLP.damaged) { size_t l = strlen(why); snprintf(why + l, sizeof why - l, "; also, an earlier boot's CPU session had changed the limits and they cannot be compared now: the evidence is kept"); }
        } else if (DLP.have || DLP.damaged) {   /* (fix round 1, I-2) an earlier boot's limits: compared with this reading */
            int was_hit = DLP.damaged ? 1 : d_lprev_hit(&L, hit, sizeof hit), acked = d_lacked(ctx->uid);
            if (was_hit && !rq->accept_current_limits && !acked) {   /* (Task 12 fix round 1, I-3) only the limits' own answer; accept_current never covers them */
                code = "cpu-limits-not-reset";
                if (DLP.damaged)
                    snprintf(why, sizeof why, "cpu-limits-not-reset: the earlier boot's limits record (%s) cannot be trusted, so SRS cannot check that the PC reset the "
                                              "PBO limits. Restart the PC, or begin again with \"accept_current_limits\": true to keep the current values as the start values", D_LPREV_NAME);
                else
                    snprintf(why, sizeof why, "cpu-limits-not-reset: the CPU's PBO limits still read the last session's test values (%s) - the PC did not reset them "
                                              "(a restart that keeps the CPU powered, such as kexec, keeps them). Restart the PC, or begin again with "
                                              "\"accept_current_limits\": true to keep the current values as the start values", hit);
            } else if (!was_hit) d_lprev_clear("the PM table no longer shows its test values");
            else if (rq->accept_current_limits && (ctx->uid == DLP.uid || ctx->uid == 0 || DLP.damaged)) {
                slog(4, "user id %u chose to keep the current PBO limits as the start values (accept_current_limits)%s%s", ctx->uid, hit[0] ? ": " : "", hit);
                d_lprev_clear("its owner or root chose accept_current_limits");
            } else {
                if (!acked && DLP.nack < 8) DLP.ack[DLP.nack++] = ctx->uid;
                slog(4, "user id %u chose accept_current_limits over the earlier boot's limits evidence%s%s: it stays its owner's (user id %u)", ctx->uid, hit[0] ? ": " : "", hit, DLP.uid);
            }
        }
        if (!code) {
            for (i = 0; i < CS_LIM_N; i++) DS.t.lstart[i] = DS.t.lcur[i] = (int)(L.v[i] + 0.5);
            for (i = 0; i < CS_LIM_N && DS.t.lstart[i] >= 1 && DS.t.lstart[i] <= d_lhi[i]; i++) ;
            if (i < CS_LIM_N) {
                code = "limits-unreadable";
                snprintf(why, sizeof why, "the PM table's %s limit reads %.1f, which is not a limit SRS can keep: the limits are not changed in this session", d_lname[i], L.v[i]);
            } else {
                DS.t.lhave = 1;
                DS.t.ltouched = 0;
                DS.t.lwrite[0] = 0;
                if (!DS.pub[0]) snprintf(DS.pub, sizeof DS.pub, "%s", S.pub);   /* (a session without a boost part) */
                if (rec_write()) {   /* the start values must be on disk before any limit write */
                    DS.t.lhave = 0;
                    code = "state-unwritable";
                    snprintf(why, sizeof why, "the session's record could not be written with the limits part (the state folder): PPT, TDC, EDC and Tctl are not changed in this session");
                }
            }
        }
        if (C.progress) C.progress();
    }
    if (code) {
        memset(DS.t.lstart, 0, sizeof DS.t.lstart);
        memset(DS.t.lcur, 0, sizeof DS.t.lcur);
        DS.t.lhave = 0;
        snprintf(DL.code, sizeof DL.code, "%s", code);
        snprintf(DL.why, sizeof DL.why, "%s", why);
        bd_puts(o, ",\"limits\":null,\"limits_why\":");
        bd_jstr(o, why);
        bd_puts(o, ",\"limits_code\":");
        bd_jstr(o, code);
        return;
    }
    gates_get(&g);
    bd_putf(o, ",\"limits\":{\"ppt\":%d,\"tdc\":%d,\"edc\":%d,\"tctl\":%d,\"tjmax\":null,\"tjmax_source\":\"none\",\"max\":", DS.t.lstart[0], DS.t.lstart[1], DS.t.lstart[2], DS.t.lstart[3]);
    {   /* the highest each may be set to: the administrator's maximum, or the start value when that is higher (d_lim_top, release ruling 2026-12-10;
           none set: its start value - fail closed, M4); Tctl never above its start value (no fused maximum is read: R-10) */
        int mx[CS_LIM_N], fl[CS_LIM_N];
        for (i = 0; i < CS_LIM_N; i++) { mx[i] = g.lim_max[i] > 0 ? d_lim_top(i, g.lim_max[i]) : DS.t.lstart[i]; fl[i] = bd_lim_floor(i); }
        if (mx[CS_LIM_TCTL] > DS.t.lstart[CS_LIM_TCTL]) mx[CS_LIM_TCTL] = DS.t.lstart[CS_LIM_TCTL];
        d_lim_obj(o, mx);
        bd_puts(o, ",\"floor\":");
        d_lim_obj(o, fl);
    }
    bd_puts(o, ",\"read_only\":[");
    for (i = 0; i < CS_LIM_N; i++) if (!d_lim_wok(cn, i, why, sizeof why)) { bd_putf(o, "%s\"%s\"", first ? "" : ",", d_lkey[i]); first = 0; }
    bd_puts(o, "]},\"limits_why\":\"\",\"limits_code\":null");
}

/* ------------------------------------------------------------------ cpu_limits_set */
/* the safety stop's answer: the whole return has run (bcp_return_now); differs = each limit that did not read as expected */
static void d_lim_stop_answer(bd_ctx *ctx, const char *code, char *msg, size_t mn, const char *wname, int sent, const cpw_limits *L, int got_ok, const int *ex, bd_buf *o)
{
    int k, first = 1;
    slog(4, "CPU session %s: %s: %s", S.pub, code, msg);
    bcp_return_now(code);
    if (!last.ok) { size_t l = strlen(msg); snprintf(msg + l, mn - l, ". %s", last.why); }
    bd_puts(o, "{\"ok\":false,\"error\":");
    bd_jstr(o, msg);
    bd_puts(o, ",\"code\":");
    bd_jstr(o, code);
    bd_putf(o, ",\"returned\":%s", last.ok ? "true" : "false");
    if (last.unsaved) { bd_puts(o, ",\"saved\":false,\"saved_why\":"); bd_jstr(o, unsaved_why(last.unsaved)); }
    if (!last.ok) { bd_puts(o, ",\"why\":"); bd_jstr(o, last.why); }
    if (last.kinds) { bd_puts(o, ",\"kinds\":"); bd_puts(o, last.kinds); }
    bd_puts(o, ",\"differs\":[");
    for (k = 0; sent && k < CS_LIM_N; k++) {
        int read = got_ok && L->v[k] >= 0;
        if (read && cs_lim_match(L->v[k], ex[k])) continue;
        bd_putf(o, "%s{\"what\":\"%s\",\"want\":%d,\"got\":", first ? "" : ",", d_lkey[k], ex[k]);
        if (read) { if (L->v[k] == (double)(long)L->v[k]) bd_putf(o, "%ld}", (long)L->v[k]); else bd_putf(o, "%.1f}", L->v[k]); }
        else bd_puts(o, "null}");
        first = 0;
    }
    bd_puts(o, "]}\n");
    snprintf(ctx->log, sizeof ctx->log, "user %u: CPU %s: %s; the session ended, the start values %s", ctx->uid, wname, code, last.ok ? "are back" : "are NOT confirmed back (restart the PC)");
}
/* one limit (cpu_mu held). 0 = applied; 1 = refused, nothing sent, the session stays (answer in o); -1 = a safety stop, the session ended */
static int d_lim_item(bd_ctx *ctx, int i, int v, int napplied, bd_buf *o)
{
    cpw_limits L;
    char sw[300], wname[48], old_lw[24], why[600], msg[1200];
    int fds[8], ex[CS_LIM_N], rc, match = 0, got_ok = 0, k, old_lt = DS.t.ltouched;
    memset(&L, 0, sizeof L);
    cpw_pm_limits_progress(C.progress);
    snprintf(wname, sizeof wname, "%s %d %s", d_lname[i], v, d_lunit[i]);
    for (k = 0; k < CS_LIM_N; k++) ex[k] = DS.t.lcur[k];
    ex[i] = v;
    if (locks_take(fds, clk_ms(CLOCK_MONOTONIC) + BCP_TOOL_WAIT_MS, 0, why, sizeof why)) {
        snprintf(msg, sizeof msg, "%s. Try again when it has finished", why);
        d_lim_refuse(o, "smu-tool-locked", msg, napplied);
        return 1;
    }
    if (__atomic_load_n(&stop_req, __ATOMIC_SEQ_CST)) {
        locks_let_go(fds);
        d_lim_refuse(o, "busy", "srs-burnerd is stopping; the CPU session and its record stay as they are", napplied);
        return 1;
    }
    /* the limits marked touched and the record synced BEFORE the SMU write: a crash in between still returns the limits */
    snprintf(old_lw, sizeof old_lw, "%s", DS.t.lwrite);
    DS.t.ltouched = 1;
    snprintf(DS.t.lwrite, sizeof DS.t.lwrite, "%s:%d", d_lkey[i], v);
    if (rec_write()) {
        DS.t.ltouched = old_lt;
        snprintf(DS.t.lwrite, sizeof DS.t.lwrite, "%s", old_lw);
        locks_let_go(fds);
        d_lim_refuse(o, "state-unwritable", "the CPU session's record could not be written to the service's state folder; without it no limit is written "
                                            "(a restart could not put the start values back)", napplied);
        return 1;
    }
    if (C.progress) C.progress();
    rc = cs_smu_lim_set(C.root, i, v, sw, sizeof sw);
    if (rc == CS_NOT_SENT) {   /* (final review M-4) refused before any write (the precheck or the gate): the SMU got nothing, so this is a refusal, not a safety stop;
                                  the record goes back to what it said (the return writes only what READS differently, so a record left marked would be harmless too) */
        DS.t.ltouched = old_lt;
        snprintf(DS.t.lwrite, sizeof DS.t.lwrite, "%s", old_lw);
        if (rec_write()) slog(3, "CPU session %s: %s was not sent, and the record could not be put back as it was (it still names the limit: harmless, the return compares readings)", S.pub, wname);
        locks_let_go(fds);
        snprintf(msg, sizeof msg, "%s was not sent: %s. The CPU session stays open", wname, sw[0] ? sw : "the service refused it");
        d_lim_refuse(o, "limit-not-sent", msg, napplied);
        return 1;
    }
    DS.lwrites++;   /* (fix round 1, M-8) not the boost path's count */
    if (C.progress) C.progress();
    {   /* all four limits, read back from the PM table, until they read the expected vector (at least one whole read) */
        long long t0 = clk_ms(CLOCK_MONOTONIC);
        for (;;) {
            got_ok = !cpw_pm_limits(C.root, &L);
            if (C.progress) C.progress();
            if (d_lim_match(&L, ex)) { match = 1; break; }
            if (clk_ms(CLOCK_MONOTONIC) - t0 >= D_LIM_POLL_MS) break;
            { struct timespec nap = { 0, D_LIM_POLL_STEP_MS * 1000000L }; nanosleep(&nap, NULL); }
        }
    }
    locks_let_go(fds);
    if (!rc && match) {
        d_lim_cur_from(&L, DS.t.lcur);
        if (rec_write()) slog(3, "CPU session %s: %s is applied, but the record could not say so", S.pub, wname);
        return 0;
    }
    {   /* a safety stop: a difference in ANY of the four limits (a firmware clamp too: owner Q-D3), or a set error. The whole return at once */
        const char *code = rc ? "write-failed" : "readback-mismatch";
        if (got_ok) d_lim_cur_from(&L, DS.t.lcur);
        if (rc) snprintf(msg, sizeof msg, "the set of %s failed: %s. The CPU session has ended and its start values are put back", wname, sw[0] ? sw : "an error");
        else if (!got_ok) snprintf(msg, sizeof msg, "after %s the limits could not be read back from the PM table (%s). The CPU session has ended and its start values are put back", wname, L.why);
        else {
            size_t l = (size_t)snprintf(msg, sizeof msg, "after %s the four limits do not read as expected:", wname);
            for (k = 0; k < CS_LIM_N && l < sizeof msg; k++)
                if (L.v[k] < 0 || !cs_lim_match(L.v[k], ex[k])) {
                    if (L.v[k] < 0) l += (size_t)snprintf(msg + l, sizeof msg - l, " %s could not be read (want %d %s);", d_lname[k], ex[k], d_lunit[k]);
                    else l += (size_t)snprintf(msg + l, sizeof msg - l, " %s reads %.1f %s (want %d);", d_lname[k], L.v[k], d_lunit[k], ex[k]);
                }
            if (l < sizeof msg) snprintf(msg + l, sizeof msg - l, " the CPU session has ended and its start values are put back");
        }
        d_lim_stop_answer(ctx, code, msg, sizeof msg, wname, 1, &L, got_ok, ex, o);
        return -1;
    }
}
static void d_limits_set(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    bd_cpu_gates g;
    char msg[1200], why[400], busy[96], newp[96], run[96];
    int cn, i, napplied = 0;
    if (!cpu_allowed(&g, o)) return;   /* the agreement of THIS build (v2) and cpu.conf, again: v1 unlocks no limit write */
    if (!d_llive()) {
        snprintf(msg, sizeof msg, "this CPU session has no limits part, so PPT, TDC, EDC and Tctl are not changed in it%s%s", DL.why[0] ? ": " : "", DL.why);
        bd_error(o, DL.code[0] ? DL.code : "limits-unreadable", msg);
        return;
    }
    cn = DS.lcn;   /* (fix round 1, M3) the codename cached at begin */
    for (i = 0; i < CS_LIM_N; i++) if (rq->has_lim[i] && !d_lim_wok(cn, i, why, sizeof why)) { bd_error(o, "limits-read-only", why); return; }
    for (i = 0; i < CS_LIM_N; i++) {   /* every item checked before ANY write; a limit's own start value is always allowed (its return) */
        int v = rq->lim[i], fl = bd_lim_floor(i), mx = d_lim_top(i, g.lim_max[i]);
        if (!rq->has_lim[i] || v == DS.t.lstart[i]) continue;
        /* (fix round 1, M4) fail closed: no maximum in force (0 or less) for PPT / TDC / EDC = nothing above the start value. Tctl's own rule is below.
           (release ruling 2026-12-10, owner-approved) PPT / TDC / EDC may go up to max(the administrator's maximum, the start value): lowering from the
           start value is always allowed, also when the BIOS start (e.g. "Motherboard", 1000 A) is above the maximum */
        if (v < fl || (mx > 0 && v > mx) || (mx <= 0 && i != CS_LIM_TCTL && v > DS.t.lstart[i])) {
            char hi[96];
            if (mx > 0 && i != CS_LIM_TCTL && mx == DS.t.lstart[i] && mx > g.lim_max[i]) snprintf(hi, sizeof hi, "highest %d %s (its start value)", mx, d_lunit[i]);
            else if (mx > 0) snprintf(hi, sizeof hi, "highest %d %s", mx, d_lunit[i]);
            else snprintf(hi, sizeof hi, "highest its start value, as no maximum is in force");
            snprintf(msg, sizeof msg, "%s %d %s is outside the limits for it: lowest %d %s, %s (srs-burnerd --limits shows them); only its start value "
                                      "(%d %s) may be set outside them. Nothing was written", d_lname[i], v, d_lunit[i], fl, d_lunit[i], hi, DS.t.lstart[i], d_lunit[i]);
            bd_error(o, "outside-limits", msg);
            return;
        }
        if (i == CS_LIM_TCTL && v > DS.t.lstart[i]) {   /* R-10: no fused Tjmax is read on this CPU (tjmax -1) */
            snprintf(msg, sizeof msg, "Tctl %d C is above its start value (%d C). SRS reads no fused maximum on this CPU, so it sets Tctl only lower than the "
                                      "start value (or back to it). Nothing was written", v, DS.t.lstart[i]);
            bd_error(o, "outside-limits", msg);
            return;
        }
    }
    cs_busy_program(C.root, busy, sizeof busy);
    new_tools(busy, S.tools, newp, sizeof newp);   /* programs that were not there when the user chose to carry on */
    new_tools(busy, newp, run, sizeof run);        /* programs the user carried on with, still running */
    if (!rq->ignore_smu_tool && newp[0]) {
        snprintf(msg, sizeof msg, "another program that sends SMU commands has started since the session began: %s. The driver's command buffer (smu_args) "
                                  "has no lock between programs, so a command of each could mix and change a wrong value - a limit change while it runs can "
                                  "restart the PC at once. Close it, or send the request again with \"ignore_smu_tool\": true if the user chooses to carry on", newp);
        bd_error(o, "smu-tool-new", msg);
        return;
    }
    if (!rq->ignore_smu_tool && run[0]) {   /* M13: asked again before EVERY limit change while it runs */
        snprintf(msg, sizeof msg, "another program that sends SMU commands is still running: %s (the user chose to carry on with it when the session began). "
                                  "A limit change while it runs can restart the PC at once. Close it, or send the request again with \"ignore_smu_tool\": "
                                  "true if the user chooses to carry on for this change too", run);
        bd_error(o, "smu-tool-running", msg);
        return;
    }
    if (newp[0]) {
        if (strlen(S.tools) + strlen(newp) + 3 < sizeof S.tools)
            snprintf(S.tools + strlen(S.tools), sizeof S.tools - strlen(S.tools), "%s%s", S.tools[0] ? ", " : "", newp);
        slog(4, "CPU session %s: %s started; the user chose to carry on with a limit change", S.pub, newp);
    }
    if (run[0] || newp[0]) slog(4, "CPU session %s: a limit change while %s%s%s runs: the user chose to carry on", S.pub, run, run[0] && newp[0] ? ", " : "", newp);
    for (i = 0; i < CS_LIM_N; i++) {   /* PPT, TDC, EDC, Tctl; a limit already at its value is not written */
        if (!rq->has_lim[i] || rq->lim[i] == DS.t.lcur[i]) continue;
        if (d_lim_item(ctx, i, rq->lim[i], napplied, o)) return;
        napplied++;
    }
    bd_puts(o, "{\"ok\":true,\"result\":{\"limits\":");
    d_lim_obj(o, DS.t.lcur);
    bd_puts(o, "}}\n");
    snprintf(ctx->log, sizeof ctx->log, "user %u: CPU session %s: limits now PPT %d W, TDC %d A, EDC %d A, Tctl %d C; all four read back as expected", ctx->uid, S.pub,
             DS.t.lcur[0], DS.t.lcur[1], DS.t.lcur[2], DS.t.lcur[3]);
}

/* ------------------------------------------------------------------ the return of the limits (after A's CO pass, before the clocks; cpu_mu held).
   For a session that touched them: read the four; write back each one whose READ value differs from its start (all of them when they cannot be
   read), in the order PPT, TDC, EDC, Tctl, each write read back on all four; up to BCP_RETURN_TRIES. Only the start values are ever written */
static int d_lim_ret(const char *reason, bd_buf *kinds)
{
    cpw_limits L;
    int fds[8], t, i, clean = 0, tries = 0, recfail = 0, writes = 0, cn = -1;
    long long t0 = clk_ms(CLOCK_MONOTONIC), lock_end = t0 + BCP_RETURN_LOCK_MS;
    char why[600] = "", w[600], sw[300];
    memset(&L, 0, sizeof L);
    if (!d_llive()) return 0;   /* no limits part: nothing of it to put back (and no "lim" entry) */
    if (!DS.t.ltouched) {
        bd_puts(kinds, ",{\"kind\":\"lim\",\"ok\":true,\"tries\":0,\"skipped\":true}");
        slog(5, "CPU limits return (%s), session %s: SRS changed no limit: nothing to put back", reason, S.pub);
        return 0;
    }
    cn = DS.lcn;   /* (fix round 1, M3) cached at begin (or at a same-boot restore): the return reads no codename file */
    if (cn < 0) cn = DS.lcn = d_codename();   /* (final review, Task 11 parked) the read at a same-boot restore failed: every try asks again, never "impossible" for good */
    cpw_pm_limits_progress(C.progress);
    for (t = 1; t <= BCP_RETURN_TRIES && !clean; t++) {
        int reliable, impossible = -1, lockfail = 0;
        if (t > 1 && clk_ms(CLOCK_MONOTONIC) - t0 > BCP_RETURN_MAX_MS) { snprintf(why + strlen(why), sizeof why - strlen(why), "; no more tries (time)"); break; }
        tries = t;
        if (C.progress) C.progress();
        reliable = !cpw_pm_limits(C.root, &L);   /* (a PM-table read is the driver's own transfer, not a command through smu_args: no tool lock) */
        if (C.progress) C.progress();
        for (i = 0; i < CS_LIM_N; i++) {
            unsigned arg;
            if (reliable && L.v[i] >= 0 && cs_lim_match(L.v[i], DS.t.lstart[i])) continue;
            if (cs_lim_arg(cn, i, DS.t.lstart[i], &arg)) { impossible = i; continue; }   /* (cannot happen for a limit SRS wrote: d_lim_wok) */
            /* the other tools' locks around each write and its read-back only (a few seconds at most: well under ZenSMU's own 5 s wait); never a
               write while another tool's root-owned lock is held */
            if (locks_take(fds, lock_end, 1, w, sizeof w)) { snprintf(why, sizeof why, "%s", w); lockfail = 1; break; }
            snprintf(DS.t.lwrite, sizeof DS.t.lwrite, "%s:%d", d_lkey[i], DS.t.lstart[i]);
            if (rec_write()) {   /* the start value is written ANYWAY (the safe direction), said loudly, as A's return does */
                if (!recfail) slog(3, "CPU limits return (%s), session %s: the state folder could not be written (disk full?): the start values are written anyway", reason, S.pub);
                recfail = 1;
            }
            if (C.progress) C.progress();
            if (cs_smu_lim_set(C.root, i, DS.t.lstart[i], sw, sizeof sw) == CS_NOT_SENT) slog(3, "CPU limits return: %s was not sent: %s", d_lname[i], sw);
            writes++;
            if (C.progress) C.progress();
            reliable = !cpw_pm_limits(C.root, &L);   /* each write read back on all four (a later limit that now reads its start is not written) */
            locks_let_go(fds);
            if (C.progress) C.progress();
        }
        if (lockfail) continue;
        if (reliable) d_lim_cur_from(&L, DS.t.lcur);
        if (reliable && d_lim_match(&L, DS.t.lstart) && impossible < 0) { clean = 1; break; }
        if (!reliable) snprintf(why, sizeof why, "the limits could not be read back from the PM table (%s)", L.why);
        else if (impossible >= 0) snprintf(why, sizeof why, "%s's start value %d %s cannot be sent back", d_lname[impossible], DS.t.lstart[impossible], d_lunit[impossible]);
        else {
            size_t l = (size_t)snprintf(why, sizeof why, "after the return");
            for (i = 0; i < CS_LIM_N && l < sizeof why; i++)
                if (L.v[i] < 0 || !cs_lim_match(L.v[i], DS.t.lstart[i])) {
                    if (L.v[i] < 0) l += (size_t)snprintf(why + l, sizeof why - l, " %s could not be read (start %d %s)", d_lname[i], DS.t.lstart[i], d_lunit[i]);
                    else l += (size_t)snprintf(why + l, sizeof why - l, " %s reads %.1f %s (start %d)", d_lname[i], L.v[i], d_lunit[i], DS.t.lstart[i]);
                }
        }
    }
    if (clean) DS.t.lwrite[0] = 0;
    bd_putf(kinds, ",{\"kind\":\"lim\",\"ok\":%s,\"tries\":%d", clean ? "true" : "false", tries);
    if (recfail) bd_puts(kinds, ",\"saved\":false");
    if (!clean) { bd_puts(kinds, ",\"why\":"); bd_jstr(kinds, why[0] ? why : "not confirmed"); }
    bd_puts(kinds, "}");
    if (clean) slog(5, "CPU limits return (%s), session %s: PPT, TDC, EDC and Tctl are back at their start values (read back; %d write%s)", reason, S.pub, writes, writes == 1 ? "" : "s");
    else slog(3, "CPU limits return (%s), session %s: the start limits could NOT be confirmed back (%s); restart the PC to get the BIOS values back", reason, S.pub, why);
    return clean ? 0 : -1;
}

/* ------------------------------------------------------------------ status "cpu"."limits" (no PM read, no SMU command; D's snapshot only) */
static void d_lim_status(bd_buf *o, int live, const d_tier *t)
{
    bd_cpu_gates g;
    char why[400] = "";
    int cn, i, any = 0, wok = 0, mx[CS_LIM_N], fl[CS_LIM_N];
    gates_get(&g);
    cn = C.configured ? d_codename() : -1;
    for (i = 0; i < CS_LIM_N; i++) any |= cs_lim_ok(cn, i);
    if (!C.configured) snprintf(why, sizeof why, "the CPU part of srs-burnerd is not set up");
    else if (!cs_write_static(C.root, why, sizeof why)) { /* A's reason stands */ }
    else if (!any) snprintf(why, sizeof why, "this CPU (%s) has no confirmed limit messages", cs_codename_name(cn) ? cs_codename_name(cn) : "an unknown family");
    else if (g.agreement != BD_CPU_AGREEMENT_VERSION) snprintf(why, sizeof why, "the CPU tuning agreement is not accepted (the file holds version %d; this build needs %d)", g.agreement, BD_CPU_AGREEMENT_VERSION);
    else if (!g.conf_ok) snprintf(why, sizeof why, "%s", g.conf_why[0] ? g.conf_why : "cpu.conf is not valid");
    else wok = 1;
    bd_puts(o, ",\"limits\":{\"write\":");
    bd_jstr(o, wok ? "ok" : "read-only");
    bd_puts(o, ",\"why\":");
    bd_jstr(o, wok ? "" : why);
    for (i = 0; i < CS_LIM_N; i++) { mx[i] = g.lim_max[i]; fl[i] = bd_lim_floor(i); }
    bd_putf(o, ",\"max\":{\"ppt\":%d,\"tdc\":%d,\"edc\":%d,\"tctl\":", mx[0], mx[1], mx[2]);   /* the administrator's maxima (cpu.conf or the defaults) */
    if (mx[CS_LIM_TCTL] > 0) bd_putf(o, "%d}", mx[CS_LIM_TCTL]); else bd_puts(o, "null}");   /* null: no line = the start value (no fused maximum is read) */
    bd_puts(o, ",\"floor\":");
    d_lim_obj(o, fl);
    bd_puts(o, ",\"tjmax\":null,\"tjmax_source\":");   /* the value cached at the last begin of this run: no PM field is mapped, so "none" */
    bd_jstr(o, __atomic_load_n(&d_tj_begun, __ATOMIC_SEQ_CST) ? "none" : "not-read-yet");
    bd_puts(o, ",\"start\":");
    if (live && t->lhave) d_lim_obj(o, t->lstart); else bd_puts(o, "null");
    bd_puts(o, ",\"cur\":");
    if (live && t->lhave) d_lim_obj(o, t->lcur); else bd_puts(o, "null");
    bd_puts(o, "}");
}

/* ------------------------------------------------------------------ earlier_boot."limits": the earlier session's limits tier from cpu-co-prev's text
   (never a guess: a line that does not read gives null; a record without the tier - A's format, or a build before Task 11 - gives null) */
static void d_lim_earlier(bd_buf *o, const char *rec_text)
{
    char *b, *line, *sv = NULL, wk[16] = "", ww[48] = "", lw[48] = "";
    int st[CS_LIM_N], cu[CS_LIM_N], seen = 0, ok = 1, lt = -1;
    unsigned touched = 0;
    if (!rec_text || !(b = strdup(rec_text))) { bd_puts(o, ",\"limits\":null"); return; }
    for (line = strtok_r(b, "\n", &sv); line && ok; line = strtok_r(NULL, "\n", &sv)) {
        char *eq = strstr(line, " = ");
        if (!eq) continue;
        *eq = 0;
        if (!strcmp(line, "lim_start")) { ok = d_lim_parse(eq + 3, st); seen |= 1; }
        else if (!strcmp(line, "lim_cur")) { ok = d_lim_parse(eq + 3, cu); seen |= 2; }
        else if (!strcmp(line, "touched")) { ok = !cpw_touched_parse(eq + 3, &touched); seen |= 4; }
        else if (!strcmp(line, "write_kind")) snprintf(wk, sizeof wk, "%s", eq + 3);
        else if (!strcmp(line, "write_what")) snprintf(ww, sizeof ww, "%s", eq + 3);
        else if (!strcmp(line, "lim_touched")) { ok = !strcmp(eq + 3, "0") || !strcmp(eq + 3, "1"); lt = eq[3] - '0'; seen |= 8; }
        else if (!strcmp(line, "lim_write")) { snprintf(lw, sizeof lw, "%s", eq + 3); seen |= 16; }
    }
    free(b);
    /* (fix round 1, I-1) the limits tier's own lines (lim_touched, lim_write); a record of the first Task 11 build: the boost lines' touched / write */
    if (ok && (seen & 24) == 24) { touched = lt == 1 ? CPW_K_LIM : 0; snprintf(wk, sizeof wk, "%s", strcmp(lw, "-") ? "lim" : "-"); snprintf(ww, sizeof ww, "%s", lw); seen |= 4; }
    else if ((seen & 24) || (seen & 4) != 4) ok = 0;
    if (!ok || (seen & 7) != 7) { bd_puts(o, ",\"limits\":null"); return; }
    bd_putf(o, ",\"limits\":{\"touched\":%s,\"start\":", touched & CPW_K_LIM ? "true" : "false");
    d_lim_obj(o, st);
    bd_puts(o, ",\"cur\":");
    d_lim_obj(o, cu);
    bd_puts(o, ",\"write\":");
    if (!strcmp(wk, "lim") && d_lim_what(ww) >= 0) bd_jstr(o, ww); else bd_puts(o, "null");
    bd_puts(o, "}");
}

const bcp_ext cpw_bcp_ext = { d_begin_h, d_dispatch_h, d_rec_put, d_rec_key, d_rec_final, d_load_h, d_ret_after_co_h, d_status, d_earlier };

const bcp_ext *cpw_bcp_ext_pick(int test_build)
{
#ifdef SRS_BURNERD_TEST
    if (test_build) { const char *x = getenv("SRS_BURNERD_TEST_EXT"); return x && !strcmp(x, "d") ? &cpw_bcp_ext : NULL; }
#endif
    (void)test_build;
    return &cpw_bcp_ext;
}
