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
        if (ext->rec_final(w2, sizeof w2) && !rc) { snprintf(why, wn, "%s", w2[0] ? w2 : "chain D's part of the record is not complete"); rc = -1; }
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
        snprintf(r->why, sizeof r->why, "%s; chain D's part of the return did NOT succeed (see the log); restart the PC to get the BIOS values back", tmp);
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
