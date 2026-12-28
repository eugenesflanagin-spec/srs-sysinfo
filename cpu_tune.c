/* cpu_tune.c - the window's and the command line's side of the CPU Curve Optimizer (CO) session (4.0 chain A, Task 9). See cpu_tune.h.
 *
 * Every request is built here as fixed text from numbers and the session's own hex name; it is sent with gtune_bd_send (gpu_tune.c) to a
 * socket that ct_sock decides on (never the real service in a test). Every answer is read strictly: an answer that cannot be read is an
 * unknown, shown as such, never as success.
 *
 * The service this talks to is protocol 1.7, "cpu-co-tune-v1" (burnerd_cpu.c); its answers are named in the comments below.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include <stddef.h>
#define CPU_AGREE_TEXT
#include "cpu_agree.h"
#include "cpu_tune.h"
#include "burnerd_session.h"   /* BS_HEARTBEAT_TIMEOUT_MS only */
#include "cpu_clock.h"
#include "load_gate.h"
#include "mce_watch.h"
#include "run_record.h"
#include "runenv.h"
#include "tjson.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <strings.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CTU_SOCKET "/run/srs-burnerd.sock"   /* the real service's socket (gpu_tune.c BD_SOCKET) */
#define CTU_WAIT_STATUS_MS 2000
#define CTU_WAIT_BEGIN_MS 20000              /* two agreeing reads of every core, and the record */
#define CTU_WAIT_SET_MS 30000                /* a set waits up to 5 s for another SMU program's lock, then writes and reads every core back */
#define CTU_WAIT_HB_MS 3000
#define CTU_WAIT_END_MS 30000                /* a return: up to 3 tries, with the lock waits */
#define CTU_GIVE_UP_MS 20000                 /* the service gives a session up after this long without a heartbeat */
_Static_assert(CTU_GIVE_UP_MS == BS_HEARTBEAT_TIMEOUT_MS, "the client waits as long as the service does");
#define CTU_CARRY_MS 120000                  /* the user's Continue on SMU programs is kept this long, counted from the answer */
#define CTU_OLD_WORDS "the SRS GPU service running is an older one that cannot change CO; it is replaced at its next start"
#define CTU_NO_SERVICE "SRS's GPU service is not set up or not running"
#define CTU_AGREE_KEY "CPU Tuning Agreement"

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void cpy(char *d, size_t n, const char *s) { snprintf(d, n, "%s", s ? s : ""); }

/* the test-mode signs, as gtune_cpu_co reads them: with any of them only SRS_TESTING=1, a made-up root and a test socket are used */
static int test_marker(void)
{
    const char *t = getenv("SRS_TESTING");
    return (t && *t) || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP") || getenv("SRS_TEST_SYSFS_ROOT") || getenv("SRS_BURNERD_SOCKET");
}
static int testing_on(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

/* the root for what is read besides the socket (running programs, boot units): "" = the real system; NULL = a test without a made-up
   root (nothing real is looked at) */
static const char *ct_root(void)
{
    const char *root = gtune_test_root();
    if (test_marker() && !(testing_on() && root[0] == '/')) return NULL;
    return root;
}

int ctune_sock_is_real(const char *path, const char *real)
{
    char a[PATH_MAX], b[PATH_MAX];
    struct stat x, y;
    if (!strcmp(path, real)) return 1;
    if (realpath(path, a) && realpath(real, b) && !strcmp(a, b)) return 1;
    return !stat(path, &x) && !stat(real, &y) && x.st_dev == y.st_dev && x.st_ino == y.st_ino;   /* a hard link, a bind mount */
}

/* the socket to ask: 0 = sock is it; else *state (GSD_*), *code and *msg say why nothing is sent */
static int ct_sock(char *sock, size_t n, int *state, const char **code, char *msg, size_t mn)
{
    if (test_marker()) {
        const char *env = testing_on() ? getenv("SRS_BURNERD_SOCKET") : NULL;
        if (!testing_on() || gtune_test_root()[0] != '/' || !env || env[0] != '/' || strlen(env) >= n) {
            *state = GSD_UNCHECKED;
            *code = "test-mode";
            snprintf(msg, mn, "test mode: SRS_TESTING=1 with a made-up SRS_TEST_SYSFS_ROOT and a test SRS_BURNERD_SOCKET are needed, the real service is not asked");
            return -1;
        }
        if (ctune_sock_is_real(env, CTU_SOCKET)) {
            *state = GSD_UNCHECKED;
            *code = "test-mode";
            snprintf(msg, mn, "test mode: the test socket is the real service's, the real service is not asked");
            return -1;
        }
        cpy(sock, n, env);
        return 0;
    }
    if (srs_runenv_get()->sandbox) {
        *state = GSD_ABSENT;
        *code = "sandbox";
        snprintf(msg, mn, "not asked: SRS runs inside the %s sandbox", srs_runenv_get()->sb_name);
        return -1;
    }
    cpy(sock, n, CTU_SOCKET);
    return 0;
}

/* One request, one answer. 0 = *line is the answer (free it); CTUNE_NOT_SENT = nothing was changed (code / msg say why);
   CTUNE_UNKNOWN = the request went, no whole answer came back */
static int ct_call(const char *req, int wait_ms, char **line, char *code, size_t cn, char *msg, size_t mn)
{
    char sock[200];
    const char *c = "";
    int st = 0, rc;
    *line = NULL;
    if (ct_sock(sock, sizeof sock, &st, &c, msg, mn)) { cpy(code, cn, c); return CTUNE_NOT_SENT; }
    rc = gtune_bd_send(sock, req, wait_ms, line);
    if (rc == 0) return 0;
    if (rc == -1 || rc == -2) {
        cpy(code, cn, "no-service");
        cpy(msg, mn, CTU_NO_SERVICE);
        return CTUNE_NOT_SENT;
    }
    if (rc == -3) {
        cpy(code, cn, "no-answer");
        cpy(msg, mn, "the request could not be handed to SRS's GPU service in time; nothing was changed");
        return CTUNE_NOT_SENT;
    }
    cpy(code, cn, "no-answer");
    cpy(msg, mn, "SRS's GPU service did not answer in time (or its answer was cut off), so SRS cannot say what it did. A CO session that it began is given up "
                 "by the service after 20 s without a heartbeat, which puts the start values back");
    return CTUNE_UNKNOWN;
}

/* ------------------------------------------------------------------ reading answers */
static int ishex(const char *s, size_t len)
{
    size_t i;
    if (strlen(s) != len) return 0;
    for (i = 0; i < len; i++) if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return 0;
    return 1;
}
static int num(const char *obj, const char *key, int *out)
{
    const char *v = tj_key(obj, key);
    int x = 0;
    if (!v || !tj_num(v, &x) || x == TJ_NONE) return 0;
    *out = x;
    return 1;
}
static int is_obj(const char *v) { return v && *tj_ws(v) == '{'; }
static int is_arr(const char *v) { return v && *tj_ws(v) == '['; }
/* true only for a literal true; a key that is not there, null and false are all "no" */
static int flag(const char *obj, const char *key) { return tj_true(tj_key(obj, key)); }
/* a key that is there and is not the word null */
static int present(const char *obj, const char *key)
{
    const char *v = tj_key(obj, key);
    return v && strncmp(tj_ws(v), "null", 4);
}

/* an answer line -> its object: NULL when it is not a JSON object with an "ok" */
static const char *answer_ok(const char *line, int *ok)
{
    const char *o = line && *tj_ws(line) == '{' ? tj_key(line, "ok") : NULL;
    if (!o) return NULL;
    *ok = tj_true(o);
    return line;
}

static void unreadable(char *code, size_t cn, char *msg, size_t mn, const char *what)
{
    cpy(code, cn, "bad-answer");
    snprintf(msg, mn, "SRS could not read the service's answer to %s, so it cannot say what happened. A CO session that was begun is given up by the "
                      "service after 20 s without a heartbeat, which puts the start values back", what);
}

/* clear what a call reports (not the session itself) */
static void clear_report(ctune_session *s)
{
    s->code[0] = s->msg[0] = 0;
    s->ask = CTUNE_ASK_NONE;
    s->not_reset_n = 0;
    s->record_damaged = 0;
    s->differs_n = 0;
}

/* the service's refusal in the session: code and its own sentence */
static void take_error(ctune_session *s, const char *line)
{
    char c[48] = "";
    tj_text(tj_key(line, "code"), c, sizeof c);
    tj_text(tj_key(line, "error"), s->msg, sizeof s->msg);
    cpy(s->code, sizeof s->code, c[0] ? c : "refused");
    if (!s->msg[0]) cpy(s->msg, sizeof s->msg, "the service refused");
}

/* saved: false / saved_why (an end, a safety stop), core 0 unconfirmed */
static void take_return_extras(ctune_session *s, const char *obj)
{
    if (present(obj, "saved") && !flag(obj, "saved")) {
        s->unsaved = 1;
        tj_text(tj_key(obj, "saved_why"), s->saved_why, sizeof s->saved_why);
        if (!s->saved_why[0]) cpy(s->saved_why, sizeof s->saved_why, "the service's state was not saved");
    }
    if (present(obj, "unconfirmed")) s->unconfirmed = 1;
}

/* ------------------------------------------------------------------ status */
static const char *status_req = "{\"method\":\"status\"}\n";

int ctune_status(ctune_svc *v)
{
    char *line = NULL, code[48] = "", svc[32] = "", sock[200], err[300] = "";
    const char *c = "", *res, *caps, *cpu, *x;
    int st = 0, rc, i, minor = GTN_NONE, major = GTN_NONE, k;
    memset(v, 0, sizeof *v);
    v->proto_minor = GTN_NONE;
    v->prev_core = v->prev_co = -1;
    if (ct_sock(sock, sizeof sock, &st, &c, v->msg, sizeof v->msg)) { v->state = st; return -1; }
    rc = gtune_bd_send(sock, status_req, CTU_WAIT_STATUS_MS, &line);
    if (rc == -1) { v->state = GSD_ABSENT; cpy(v->msg, sizeof v->msg, CTU_NO_SERVICE); return -1; }
    if (rc == -2) { v->state = GSD_DOWN; cpy(v->msg, sizeof v->msg, CTU_NO_SERVICE); return -1; }
    if (rc) { v->state = GSD_BAD; cpy(v->msg, sizeof v->msg, "SRS's GPU service did not answer in time"); free(line); return -1; }
    {
        int ok = 0;
        if (!answer_ok(line, &ok)) {
            v->state = GSD_BAD;
            cpy(v->msg, sizeof v->msg, "SRS's GPU service gave an answer that SRS does not understand");
            free(line);
            return -1;
        }
        if (!ok) {
            tj_text(tj_key(line, "error"), err, sizeof err);
            tj_text(tj_key(line, "code"), code, sizeof code);
            v->state = !strcmp(code, "not-allowed") || !strcmp(code, "not-set-up") || !strcmp(code, "bad-settings") ? GSD_DENIED : GSD_BAD;
            cpy(v->msg, sizeof v->msg, err[0] ? err : "SRS's GPU service refused the question");
            free(line);
            return -1;
        }
    }
    res = tj_key(line, "result");
    tj_text(tj_key(res, "service"), svc, sizeof svc);
    num(res, "protocol_major", &major);
    num(res, "protocol_minor", &minor);
    v->proto_minor = minor;
    caps = tj_key(res, "capabilities");
    v->have_tune = tj_has(caps, "cpu-co-tune-v1");
    if (!is_obj(res) || strcmp(svc, "srs-burnerd") || major != 1) {
        v->state = GSD_OLD;
        cpy(v->msg, sizeof v->msg, strcmp(svc, "srs-burnerd") ? "the program on the socket is not srs-burnerd" : "the service speaks a protocol this SRS does not know");
        free(line);
        return -1;
    }
    if (minor == GTN_NONE || minor < 7 || !v->have_tune) {   /* 3.2's service: it reads CO, it cannot change it */
        v->state = GSD_OLD;
        v->have_tune = 0;
        cpy(v->msg, sizeof v->msg, CTU_OLD_WORDS);
        free(line);
        return -1;
    }
    cpu = tj_key(res, "cpu");
    if (!is_obj(cpu)) {   /* fail closed: a 1.7 service with no "cpu" block says nothing about the CPU */
        v->state = GSD_BAD;
        cpy(v->msg, sizeof v->msg, "SRS's GPU service says it can change CO but gave no CPU status");
        free(line);
        return -1;
    }
    v->state = GSD_RUNNING;
    num(cpu, "agreement", &v->agreement);
    num(cpu, "floor", &v->floor);
    tj_text(tj_key(cpu, "floor_source"), v->floor_source, sizeof v->floor_source);
    {
        char w[16] = "";
        tj_text(tj_key(cpu, "write"), w, sizeof w);
        v->write_ok = !strcmp(w, "ok");   /* anything else (or nothing said) is read-only */
        tj_text(tj_key(cpu, "write_why"), v->write_why, sizeof v->write_why);
        if (!v->write_ok && !v->write_why[0]) cpy(v->write_why, sizeof v->write_why, "the service does not say why this CPU is read-only");
    }
    x = tj_key(cpu, "session");
    if (is_obj(x)) {
        char stt[16] = "";
        int uid = -1;
        v->sess_open = 1;
        tj_text(tj_key(x, "state"), stt, sizeof stt);
        v->sess_returning = strcmp(stt, "open") != 0;   /* anything but "open" is not a session to send requests to */
        tj_text(tj_key(x, "id"), v->sess_id, sizeof v->sess_id);
        v->sess_mine = num(x, "uid", &uid) && uid == (int)geteuid();
    }
    x = tj_key(cpu, "last_return");
    if (is_obj(x)) {
        v->last_have = 1;
        v->last_ok = flag(x, "ok");
        tj_text(tj_key(x, "id"), v->last_id, sizeof v->last_id);
        tj_text(tj_key(x, "why"), v->last_why, sizeof v->last_why);
        if (present(x, "saved") && !flag(x, "saved")) {
            v->last_unsaved = 1;
            tj_text(tj_key(x, "saved_why"), v->last_saved_why, sizeof v->last_saved_why);
            if (!v->last_saved_why[0]) cpy(v->last_saved_why, sizeof v->last_saved_why, "the service's state was not saved");
        }
        v->last_unconfirmed = present(x, "unconfirmed");
        v->last_core0_unconf = flag(x, "core0_unconfirmed");
    }
    x = tj_key(cpu, "earlier_boot");
    if (is_obj(x)) {
        const char *st_ = tj_key(x, "start"), *cu = tj_key(x, "cur"), *e;
        v->prev = 1;
        {
            const char *xe = tj_skip(x, 0);
            if (xe && (size_t)(xe - x) < sizeof v->prev_raw) { memcpy(v->prev_raw, x, (size_t)(xe - x)); v->prev_raw[xe - x] = 0; }
            else v->prev_raw_cut = 1;
        }
        if (!num(x, "core", &v->prev_core)) v->prev_core = -1;
        if (!num(x, "co", &v->prev_co)) v->prev_co = 0;
        tj_text(tj_key(x, "phase"), v->prev_phase, sizeof v->prev_phase);
        tj_text(tj_key(x, "time"), v->prev_time, sizeof v->prev_time);
        tj_text(tj_key(x, "id"), v->prev_id, sizeof v->prev_id);
        for (i = 0; is_arr(st_) && i < CT_MAX_CORES && (e = tj_at(st_, i)); i++) {
            if (!num(e, "core", &v->prev_core_l[i]) || !num(e, "co", &v->prev_start[i])) break;
            v->prev_cur[i] = CTUNE_NONE;
            if (is_arr(cu) && (e = tj_at(cu, i)) && num(e, "co", &k)) v->prev_cur[i] = k;
            v->prev_n = i + 1;
        }
    }
    free(line);
    return 0;
}

/* ------------------------------------------------------------------ the session */
static int give_up_ms(void)
{
    const char *e = testing_on() ? getenv("SRS_TEST_CO_GIVEUP_MS") : NULL;
    long v = e ? strtol(e, NULL, 10) : 0;
    return v >= 100 && v <= 60000 ? (int)v : CTU_GIVE_UP_MS;
}

int ctune_begin(ctune_session *s, const char *answered, int co_floor) { return ctune_begin_accept(s, answered, co_floor, 0); }

void ctune_cancel(ctune_session *s) { s->carry_tools[0] = 0; s->carry_ms = 0; }

static int begin_once(ctune_session *s, int ignore_smu_tool, int co_floor, int accept_current);

static int carry_window_ms(void)
{
    const char *e = testing_on() ? getenv("SRS_TEST_CO_CARRY_MS") : NULL;   /* a test shortens the 120 s */
    long v = e ? strtol(e, NULL, 10) : 0;
    return v >= 100 && v <= CTU_CARRY_MS ? (int)v : CTU_CARRY_MS;
}

/* is every program of list (", " separated) one of the programs of answered, as an exact whole name? A name that starts with "unknown" is
   never covered (the user cannot have been shown what SRS could not name). An empty list is covered. */
int ctune_tools_covered(const char *list, const char *answered)
{
    char b[CT_TOOLS_MAX], a[CT_TOOLS_MAX], *p, *save = NULL;
    cpy(b, sizeof b, list);
    cpy(a, sizeof a, answered);
    for (p = strtok_r(b, ",", &save); p; p = strtok_r(NULL, ",", &save)) {
        char *q, *sv2 = NULL, *e;
        int found = 0;
        while (*p == ' ') p++;
        for (e = p + strlen(p); e > p && e[-1] == ' '; ) *--e = 0;
        if (!*p) continue;
        if (!strncasecmp(p, "unknown", 7)) return 0;
        for (q = strtok_r(a, ",", &sv2); q; q = strtok_r(NULL, ",", &sv2)) {
            char *f;
            while (*q == ' ') q++;
            for (f = q + strlen(q); f > q && f[-1] == ' '; ) *--f = 0;
            if (!strcmp(p, q)) { found = 1; break; }
        }
        if (!found) return 0;
        cpy(a, sizeof a, answered);   /* strtok_r wrote into a: made again for the next name */
    }
    return 1;
}

/* the programs of a smu-tool-running refusal ("... is running: A, B. The driver's ..."): what the user is shown, so what a Continue answers */
static void refusal_tools(const char *msg, char *out, size_t n)
{
    const char *a = strstr(msg, "running: "), *e;
    out[0] = 0;
    if (!a) return;
    a += 9;
    e = strstr(a, ". The driver");
    if (!e || (size_t)(e - a) >= n) return;
    memcpy(out, a, (size_t)(e - a));
    out[e - a] = 0;
}

/* (testing) the test hook that skips the rescan before the begin, so a test can reach the check after it */
static int no_precheck(void) { return testing_on() && getenv("SRS_TEST_CO_NO_PRECHECK"); }

int ctune_begin_accept(ctune_session *s, const char *answered, int co_floor, int accept_current)
{
    long long now = now_ms();
    int ci = 0, rc;
    char run[CT_TOOLS_MAX] = "", ans[CT_TOOLS_MAX] = "";
    if (s->open) {   /* never a second session from the same window: the first one's name would be lost */
        clear_report(s);
        cpy(s->code, sizeof s->code, "session-open");
        cpy(s->msg, sizeof s->msg, "a CPU CO session is already open in this window");
        return CTUNE_REFUSED;
    }
    if (s->pub[0] && !s->returned) {   /* an earlier session that is not confirmed back: its name is never wiped unless the service is seen not to hold it */
        ctune_svc *v = calloc(1, sizeof *v);
        int read = v && !ctune_status(v);
        if (!read || (v->sess_open && !strcmp(v->sess_id, s->pub))) {
            clear_report(s);
            cpy(s->code, sizeof s->code, "session-held");
            if (!read) {   /* fail closed: nothing can be said about it, so nothing is begun over it */
                cpy(s->msg, sizeof s->msg, "session-held: SRS could not check the service about your earlier CPU CO session (could not check the service), so no new session begins; "
                                           "check again (ctune_return_check) or end the earlier session (ctune_end)");
            } else if (v->sess_returning) {
                s->returning = 1;
                cpy(s->msg, sizeof s->msg, "your earlier CPU CO session is still being put back by the service; wait for that (ctune_return_check), then begin again");
            } else {
                s->open = 1;   /* the service still holds it open: it can be ended again */
                s->ok_ms = now;
                cpy(s->msg, sizeof s->msg, "your earlier CPU CO session is still open in the service: end the previous session first (ctune_end), then begin again");
            }
            free(v);
            return CTUNE_REFUSED;
        }
        free(v);
    }
    /* the user's Continue on SMU programs applies to the programs the user was SHOWN (answered: exact names), for 120 s from the answer. It is
       never read from a rescan here: a program that started after the question is not covered. accept_current is never kept: the service
       asks about programs first, so the two questions cannot loop */
    if (answered && answered[0]) { cpy(ans, sizeof ans, answered); cpy(s->carry_tools, sizeof s->carry_tools, ans); s->carry_ms = now; ci = 1; }
    else if (s->carry_ms) {
        if (now - s->carry_ms > carry_window_ms()) ctune_cancel(s);
        else { cpy(ans, sizeof ans, s->carry_tools); ci = 1; }
    }
    if (ci && !no_precheck()) {   /* a program running now that was not answered for: the flag is not sent, the service asks (naming it) */
        gtune_cpu_co_writer(run, sizeof run);
        if (!ctune_tools_covered(run, ans)) ci = 0;
    }
    {
        char ct[sizeof s->carry_tools];
        long long cms = s->carry_ms;
        cpy(ct, sizeof ct, s->carry_tools);
        memset(s, 0, sizeof *s);
        rc = begin_once(s, ci, co_floor, accept_current);
        if (rc == CTUNE_OK && s->tools[0] && !ctune_tools_covered(s->tools, ci ? ans : "")) {
            /* I-1: the service began with a program running that the user was not shown (it started after the question): nothing has
               been written, so the session is ended at once, and the question is asked again, naming it */
            char tools[sizeof s->tools], endmsg[700] = "", m[700];
            int back;
            cpy(tools, sizeof tools, s->tools);
            back = ctune_end(s) == 0;
            if (!back) cpy(endmsg, sizeof endmsg, s->msg);
            clear_report(s);
            snprintf(m, sizeof m, "another program that sends SMU commands is running: %s. It started after you chose to carry on, so that choice does not cover it. "
                     "The driver's command buffer (smu_args) has no lock between programs, so commands from the two programs could mix and change the wrong value. "
                     "Close it, or choose to carry on again", tools);
            cpy(s->ask_tools, sizeof s->ask_tools, tools);
            if (back) {   /* nothing was written and the start values are untouched: the question again */
                cpy(s->code, sizeof s->code, "smu-tool-running");
                cpy(s->msg, sizeof s->msg, m);
                s->ask = CTUNE_ASK_SMU_TOOL;
                s->open = 0;
            } else {      /* the session could not be confirmed ended: not a question - the caller ends it (open / pub stay as ctune_end left them) */
                cpy(s->code, sizeof s->code, "session-held");
                snprintf(s->msg, sizeof s->msg, "%s. The session that began could not be confirmed ended: %s", m, endmsg);
            }
            rc = CTUNE_REFUSED;
        }
        if (rc == CTUNE_OK) ctune_cancel(s);
        else if (rc == CTUNE_NOT_SENT || rc == CTUNE_UNKNOWN || (rc == CTUNE_REFUSED && s->ask == CTUNE_ASK_CURRENT)) { cpy(s->carry_tools, sizeof s->carry_tools, ct); s->carry_ms = cms; }
        /* any other refusal drops the answer: the next question is asked fresh */
    }
    return rc;
}

static int begin_once(ctune_session *s, int ignore_smu_tool, int co_floor, int accept_current)
{
    char req[200], *line = NULL;
    const char *res, *arr, *e;
    int rc, ok = 0, i;
    size_t l;
    l = (size_t)snprintf(req, sizeof req, "{\"method\":\"cpu_co_session_begin\"");
    if (co_floor < 0 && co_floor >= CS_CO_MIN) l += (size_t)snprintf(req + l, sizeof req - l, ",\"co_floor\":%d", co_floor);
    if (ignore_smu_tool) l += (size_t)snprintf(req + l, sizeof req - l, ",\"ignore_smu_tool\":true");
    if (accept_current) l += (size_t)snprintf(req + l, sizeof req - l, ",\"accept_current\":true");
    l += ctd_begin_extra(req + l, sizeof req - l);   /* chain D: accept_current_limits (Task 12 fix round 1, I-3) */
    snprintf(req + l, sizeof req - l, "}\n");
    if ((rc = ct_call(req, CTU_WAIT_BEGIN_MS, &line, s->code, sizeof s->code, s->msg, sizeof s->msg))) return rc;
    if (!answer_ok(line, &ok)) {
        unreadable(s->code, sizeof s->code, s->msg, sizeof s->msg, "begin");
        free(line);
        return CTUNE_UNKNOWN;
    }
    if (!ok) {
        char c[48] = "", err[200] = "";
        take_error(s, line);
        tj_text(tj_key(line, "code"), c, sizeof c);
        tj_text(tj_key(line, "error"), err, sizeof err);
        if (strstr(err, "unknown method")) {   /* a 3.2 service: no CPU session yet */
            cpy(s->code, sizeof s->code, "old-service");
            cpy(s->msg, sizeof s->msg, CTU_OLD_WORDS);
        } else if (!strcmp(c, "smu-tool-running")) { s->ask = CTUNE_ASK_SMU_TOOL; refusal_tools(s->msg, s->ask_tools, sizeof s->ask_tools); }
        else if (!strcmp(c, "cpu-co-not-reset")) {
            const char *nr = tj_key(line, "not_reset");
            s->ask = CTUNE_ASK_CURRENT;
            s->record_damaged = flag(line, "record_damaged");
            for (i = 0; is_arr(nr) && i < CT_MAX_CORES && (e = tj_at(nr, i)); i++) {
                if (!num(e, "core", &s->not_reset_core[i]) || !num(e, "co", &s->not_reset_co[i])) break;
                s->not_reset_n = i + 1;
            }
        }
        free(line);
        return CTUNE_REFUSED;
    }
    res = tj_key(line, "result");
    {
        char tok[40] = "", pub[40] = "";
        int fl = 0, cp = 0, good;
        tj_text(tj_key(res, "session"), tok, sizeof tok);
        tj_text(tj_key(res, "id"), pub, sizeof pub);
        good = ishex(tok, 32) && ishex(pub, 16) && num(res, "floor", &fl) && num(res, "cap", &cp);
        arr = tj_key(res, "start");
        for (i = 0; good && is_arr(arr) && i < CT_MAX_CORES && (e = tj_at(arr, i)); i++) {
            if (!num(e, "core", &s->core[i]) || !num(e, "co", &s->start[i])) { good = 0; break; }
            s->n = i + 1;
        }
        if (!good || s->n < 1) {   /* the service says it began a session that SRS cannot name: fail closed */
            memset(s, 0, sizeof *s);
            unreadable(s->code, sizeof s->code, s->msg, sizeof s->msg, "begin");
            free(line);
            return CTUNE_UNKNOWN;
        }
        cpy(s->token, sizeof s->token, tok);
        cpy(s->pub, sizeof s->pub, pub);
        s->floor = fl;
        s->cap = cp;
    }
    tj_text(tj_key(res, "smu_tools"), s->tools, sizeof s->tools);
    ctd_begin_take(s, res);  /* chain D: begin's boost block */
    s->open = 1;
    s->ok_ms = now_ms();
    free(line);
    return CTUNE_OK;
}

/* a stop's, an end's or a gone session's outcome, checked against the status for the session's id: CTUNE_CHECK_BACK / NOT / HELD (the service still
   holds it: open = 1) / UNREAD (see cpu_tune.h) */
int ctune_return_check(ctune_session *s)
{
    ctune_svc *v = calloc(1, sizeof *v);
    char why[400];
    int rc;
    if (!v) { cpy(s->msg, sizeof s->msg, "SRS ran out of memory while checking the service's status"); return CTUNE_CHECK_UNREAD; }
    rc = ctune_status(v);
    if (rc || !s->pub[0]) {
        size_t l = strstr(s->msg, "SRS could not read the service's status") ? 0 : strlen(s->msg);   /* a polling UI sees the text once */
        snprintf(s->msg + l, sizeof s->msg - l, "%sSRS could not read the service's status to check (%s)", l ? ". " : "", v->msg[0] ? v->msg : "no CPU session known");
        free(v);
        return CTUNE_CHECK_UNREAD;
    }
    if (v->sess_open && !strcmp(v->sess_id, s->pub)) {   /* the service still has THIS session: it is working, whatever last_return says */
        s->returned = 0;
        why[0] = 0;
        if (v->last_have && !strcmp(v->last_id, s->pub)) cpy(why, sizeof why, v->last_why);
        if (v->sess_returning) {
            char *r = strstr(why, "restart the PC");   /* the service's failure words end "restart the PC": not while it is still trying */
            if (r) { *r = 0; while (r > why && (r[-1] == ' ' || r[-1] == ';')) *--r = 0; }
            s->returning = 1;
            snprintf(s->msg, sizeof s->msg, "%s%sthe service is still putting the start values back (it tries again every 30 s for 10 minutes); SRS checks again",
                     why, why[0] ? ": " : "");
            free(v);
            return CTUNE_CHECK_NOT;
        }
        s->open = 1;
        s->ok_ms = now_ms();   /* it is held: the heartbeat clock starts again */
        s->returning = 0;
        snprintf(s->msg, sizeof s->msg, "the service still holds this session open, so its start values are not back yet: end it again (that puts them back)");
        free(v);
        return CTUNE_CHECK_HELD;
    }
    if (v->last_have && !strcmp(v->last_id, s->pub)) {
        if (v->last_ok) {
            s->returned = 1;
            s->returning = 0;
            if (v->last_unsaved) { s->unsaved = 1; cpy(s->saved_why, sizeof s->saved_why, v->last_saved_why); }
            if (v->last_unconfirmed) s->unconfirmed = 1;
            if (s->reason[0]) snprintf(s->msg, sizeof s->msg, "%.380s. The start values are back (the service's status says so)", s->reason);
            else s->msg[0] = 0;
            free(v);
            return CTUNE_CHECK_BACK;
        }
        s->returned = 0;
        s->returning = 0;
        snprintf(s->msg, sizeof s->msg, "%s. Restart the PC to get the BIOS values back", v->last_why[0] ? v->last_why : "the start values are not confirmed back");
        free(v);
        return CTUNE_CHECK_NOT;
    }
    s->returned = 0;
    s->returning = 0;
    if (v->prev && !strcmp(v->prev_id, s->pub))   /* the PC or the service stopped while it was open: the service follows its record */
        snprintf(s->msg, sizeof s->msg, "the service holds this session's record from an earlier start (the PC or the service stopped while it was open): the next "
                                        "begin checks that the CO values are back. Until then the start values are not confirmed");
    else
        snprintf(s->msg, sizeof s->msg, "unknown - check the CO values: the service no longer knows this session (it may have restarted), so SRS cannot confirm the "
                                        "start values are back. If the CO values are not your BIOS values, restart the PC");
    free(v);
    return CTUNE_CHECK_NOT;
}

int ctune_set(ctune_session *s, int core, int co, int ignore_smu_tool, cs_read *rb)
{
    char req[300], *line = NULL, c[48] = "";
    const char *res, *arr, *e;
    int rc, ok = 0, i, bad = 0, nrb = 0, hit = 0, seen = 0, rbc[CT_MAX_CORES], rbv[CT_MAX_CORES];
    if (rb) { memset(rb, 0, sizeof *rb); rb->state = COS_UNREAD; rb->codename = -1; }
    clear_report(s);
    s->unconfirmed = 0;
    if (!s->open) {
        cpy(s->code, sizeof s->code, "no-session");
        cpy(s->msg, sizeof s->msg, "no CPU CO session is open here: nothing was sent");
        return CTUNE_NOT_SENT;
    }
    if (core < 0 || core > 255 || co < -50 || co > 50) {
        cpy(s->code, sizeof s->code, "outside-limits");
        cpy(s->msg, sizeof s->msg, "a core number from 0 to 255 and a CO from -50 to 50 only: nothing was sent");
        return CTUNE_REFUSED;
    }
    snprintf(req, sizeof req, "{\"method\":\"cpu_co_set\",\"session\":\"%s\",\"core\":%d,\"co\":%d%s}\n", s->token, core, co, ignore_smu_tool ? ",\"ignore_smu_tool\":true" : "");
    if ((rc = ct_call(req, CTU_WAIT_SET_MS, &line, s->code, sizeof s->code, s->msg, sizeof s->msg))) return rc;   /* session stays open: unknown / not sent */
    if (!answer_ok(line, &ok)) {
        unreadable(s->code, sizeof s->code, s->msg, sizeof s->msg, "a set");
        free(line);
        return CTUNE_UNKNOWN;
    }
    if (ok) {
        res = tj_key(line, "result");
        arr = tj_key(res, "readback");
        for (i = 0; is_arr(arr) && i < CT_MAX_CORES && (e = tj_at(arr, i)); i++) {
            int cc, vv;
            if (!num(e, "core", &cc) || !num(e, "co", &vv)) { bad = 1; break; }
            if (rb) { rb->core[i] = cc; rb->co[i] = vv; rb->n = i + 1; }
            rbc[i] = cc; rbv[i] = vv;
            nrb = i + 1;
        }
        for (i = 0; !bad && i < nrb; i++) {   /* defence in depth: the read-back must list every core of the session, and the core at the value asked */
            int k;
            if (rbc[i] == core && rbv[i] == co) hit = 1;
            for (k = 0; k < s->n; k++) if (s->core[k] == rbc[i]) { seen++; break; }
        }
        if (bad || nrb < 1 || !hit || seen < s->n) {   /* no read-back that can be read: SRS cannot say the set is confirmed */
            if (rb) { memset(rb, 0, sizeof *rb); rb->state = COS_FAILED; rb->codename = -1; }
            unreadable(s->code, sizeof s->code, s->msg, sizeof s->msg, "a set");
            free(line);
            return CTUNE_UNKNOWN;
        }
        if (rb) rb->state = COS_OK;
        if (present(res, "unconfirmed")) s->unconfirmed = 1;
        s->ok_ms = now_ms();
        s->hb_fail = 0;
        free(line);
        return CTUNE_OK;
    }
    take_error(s, line);
    tj_text(tj_key(line, "code"), c, sizeof c);
    if (!strcmp(c, "readback-mismatch") || !strcmp(c, "write-failed") || present(line, "returned")) {   /* a safety stop: the session ended, the start values were written back */
        const char *df = tj_key(line, "differs");
        s->returned = flag(line, "returned");
        cpy(s->reason, sizeof s->reason, s->msg);
        take_return_extras(s, line);
        for (i = 0; is_arr(df) && i < CT_MAX_CORES && (e = tj_at(df, i)); i++) {
            if (!num(e, "core", &s->differs_core[i]) || !num(e, "want", &s->differs_want[i])) break;
            if (!num(e, "got", &s->differs_got[i])) s->differs_got[i] = CTUNE_NONE;
            s->differs_n = i + 1;
        }
        s->open = 0;
        free(line);
        if (!s->returned) {   /* before "restart the PC" for good: what the service's status says for this session */
            char keep[700];
            cpy(keep, sizeof keep, s->msg);
            rc = ctune_return_check(s);
            if (rc == CTUNE_CHECK_UNREAD) cpy(s->msg, sizeof s->msg, keep);   /* the stop's own words say it */
            else if (rc == CTUNE_CHECK_HELD) return CTUNE_UNKNOWN;   /* the service still holds the session (open = 1): end it, never "stopped" */
        }
        return CTUNE_STOPPED;
    }
    free(line);
    if (!strcmp(c, "cpu-session-returning")) { s->returning = 1; return CTUNE_REFUSED; }
    if (!strcmp(c, "no-session") || !strcmp(c, "not-yours")) {
        s->open = 0;
        if (ctune_return_check(s) == CTUNE_CHECK_HELD) return CTUNE_UNKNOWN;   /* the status still shows it: open = 1, end it */
        return CTUNE_LOST;
    }
    if (!strcmp(c, "outside-limits") || !strcmp(c, "no-such-core") || !strcmp(c, "smu-tool-new") || !strcmp(c, "smu-tool-locked") || !strcmp(c, "state-unwritable"))
        s->ok_ms = now_ms();   /* the service gives these only for a session it knows and has heard from: it counts as an answer that says the session lives */
    if (!strcmp(c, "smu-tool-locked")) s->ask = CTUNE_ASK_RETRY;
    if (!strcmp(c, "smu-tool-new")) s->ask = CTUNE_ASK_SMU_TOOL;
    return CTUNE_REFUSED;
}

int ctune_heartbeat(ctune_session *s)
{
    char *line = NULL, c[48] = "", st[16] = "";
    int rc, ok = 0, fail = 0;
    long long now;
    clear_report(s);
    if (!s->open) {
        cpy(s->code, sizeof s->code, "no-session");
        cpy(s->msg, sizeof s->msg, "no CPU CO session is open here");
        return CTUNE_HB_OVER;
    }
    {
        char req[160];
        snprintf(req, sizeof req, "{\"method\":\"cpu_co_heartbeat\",\"session\":\"%s\"}\n", s->token);
        rc = ct_call(req, CTU_WAIT_HB_MS, &line, s->code, sizeof s->code, s->msg, sizeof s->msg);
    }
    if (rc) fail = 1;   /* nobody answered: the service may be stopping or busy; the session may survive (it is on disk) */
    else if (!answer_ok(line, &ok)) { unreadable(s->code, sizeof s->code, s->msg, sizeof s->msg, "a heartbeat"); fail = 1; }
    else if (ok) {
        tj_text(tj_key(tj_key(line, "result"), "state"), st, sizeof st);
        if (!strcmp(st, "open")) { s->hb_fail = 0; s->ok_ms = now_ms(); free(line); return CTUNE_HB_LIVE; }
        cpy(s->code, sizeof s->code, "bad-answer");
        cpy(s->msg, sizeof s->msg, "the service's heartbeat answer does not say the session is open");
        fail = 1;
    } else {
        take_error(s, line);
        tj_text(tj_key(line, "code"), c, sizeof c);
        if (!strcmp(c, "no-session") || !strcmp(c, "not-yours")) {   /* the service has no such session any more: it ended it (the watchdog) or restarted */
            s->open = 0;
            free(line);
            if (ctune_return_check(s) == CTUNE_CHECK_HELD) return CTUNE_HB_RETRY;
            return CTUNE_HB_OVER;
        }
        if (!strcmp(c, "cpu-session-returning")) {   /* it is putting the start values back: the session is over for requests; follow the return */
            s->open = 0;
            s->returning = 1;
            free(line);
            ctune_return_check(s);
            return CTUNE_HB_OVER;
        }
        fail = 1;   /* busy (the service is stopping, or finishing a request) or a refusal this client does not know: try again */
    }
    free(line);
    if (!fail) return CTUNE_HB_LIVE;
    s->hb_fail++;
    now = now_ms();
    if (now - s->ok_ms > give_up_ms()) {   /* the service has waited longer than it ever waits: it has put the start values back by itself */
        s->open = 0;
        snprintf(s->msg, sizeof s->msg, "the service has not answered for more than 20 s, so SRS gives the session up. A running service gives a session up after "
                                        "20 s without a heartbeat and puts the start values back; a service that is stopped does that when it starts again (it brings "
                                        "the session back from its record). SRS cannot see which now: check the service's status (last return) when it answers");
        cpy(s->code, sizeof s->code, "lost");
        return CTUNE_HB_OVER;   /* the token and id are kept: ctune_end / ctune_return_check still address the session */
    }
    return CTUNE_HB_RETRY;
}

/* (4.0 integrator, named exception: the wait is a parameter so chain D's limit sessions share this end) */
int ctune_end(ctune_session *s) { return ctune_end_wait(s, CTU_WAIT_END_MS); }

int ctune_end_wait(ctune_session *s, int wait_ms)
{
    char *line = NULL, c[48] = "", req[160], why[400] = "";
    int rc, ok = 0;
    const char *res;
    clear_report(s);
    if (!s->open && !(s->pub[0] && !s->returned)) {   /* a session that is not confirmed back can still be ended (its heartbeat gave up, a stop) */
        cpy(s->code, sizeof s->code, "no-session");
        cpy(s->msg, sizeof s->msg, "no CPU CO session is open here");
        return 1;
    }
    snprintf(req, sizeof req, "{\"method\":\"cpu_co_session_end\",\"session\":\"%s\"}\n", s->token);
    rc = ct_call(req, wait_ms, &line, s->code, sizeof s->code, s->msg, sizeof s->msg);
    if (rc == CTUNE_NOT_SENT) {
        snprintf(s->msg + strlen(s->msg), sizeof s->msg - strlen(s->msg), ". The session could not be ended from here: the service puts the start values back by itself "
                                                                           "20 s after the last heartbeat, but SRS cannot confirm that they are back");
        return 1;
    }
    if (rc == CTUNE_UNKNOWN || !answer_ok(line, &ok)) {   /* the end may have run: ask the status before saying anything */
        char keep[700];
        cpy(keep, sizeof keep, s->msg[0] ? s->msg : "SRS could not read the service's answer to the end of the session");
        free(line);
        line = NULL;
        s->open = 0;
        if (ctune_return_check(s) == 0) return 0;
        {
            size_t l = strlen(keep);
            snprintf(keep + l, sizeof keep - l, ". %s", s->msg);
            cpy(s->msg, sizeof s->msg, keep);
        }
        return 1;
    }
    if (ok) {
        res = tj_key(line, "result");
        s->returned = flag(res, "returned");
        take_return_extras(s, res);
        s->open = 0;
        if (s->returned) { free(line); return 0; }
        tj_text(tj_key(res, "why"), why, sizeof why);
        cpy(s->code, sizeof s->code, "return-not-confirmed");
        cpy(s->msg, sizeof s->msg, why[0] ? why : "the start values are not confirmed back");
        free(line);
        return ctune_return_check(s) == 0 ? 0 : 1;   /* last_return for the same id decides what is said next */
    }
    take_error(s, line);
    tj_text(tj_key(line, "code"), c, sizeof c);
    free(line);
    if (!strcmp(c, "no-session") || !strcmp(c, "not-yours") || !strcmp(c, "cpu-session-returning")) {   /* the service ended it (or is) already */
        s->open = 0;
        s->returning = !strcmp(c, "cpu-session-returning");
        return ctune_return_check(s) == 0 ? 0 : 1;
    }
    return 1;   /* busy and the like: the session is still open here, the caller may try again */
}

/* ------------------------------------------------------------------ SMU tools */
static int has_word(const char *name)
{
    static const char *const words[] = { "zensmu", "zentune", "ryzenadj", "ryzen-stabilizator" };
    char low[128];
    size_t i;
    for (i = 0; name[i] && i < sizeof low - 1; i++) low[i] = (char)tolower((unsigned char)name[i]);
    low[i] = 0;
    for (i = 0; i < sizeof words / sizeof words[0]; i++) if (strstr(low, words[i])) return 1;
    return 0;
}
static int by_name(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

#define CTU_MAX_BOOT 16
#define CTU_NAME 96
/* the links under ROOT/etc/systemd/system/NAME.wants whose name has an SMU applier's word in it: only a look (opendir, readdir, lstat).
   The count, or -1 when the units folder cannot be looked into (a missing one is "no units": ENOENT) */
static int boot_appliers(const char *root, char names[CTU_MAX_BOOT][CTU_NAME])
{
    char base[600], dir[900], p[1100];
    DIR *d, *w;
    struct dirent *e, *f;
    int n = 0, i;
    snprintf(base, sizeof base, "%s/etc/systemd/system", root);
    if (!(d = opendir(base))) return errno == ENOENT ? 0 : -1;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 6, ".wants") || l + strlen(base) + 2 > sizeof dir) continue;
        snprintf(dir, sizeof dir, "%s/%s", base, e->d_name);
        if (!(w = opendir(dir))) { if (errno != ENOENT) n = -2; continue; }
        while ((f = readdir(w))) {
            struct stat sb;
            if (f->d_name[0] == '.' || !has_word(f->d_name)) continue;
            snprintf(p, sizeof p, "%s/%s", dir, f->d_name);
            if (lstat(p, &sb) || !S_ISLNK(sb.st_mode)) continue;   /* an enabled unit is a link; a plain file there is not one */
            if (n < 0) continue;
            for (i = 0; i < n; i++) if (!strncmp(names[i], f->d_name, CTU_NAME - 1)) break;
            if (i == n && n < CTU_MAX_BOOT) cpy(names[n++], CTU_NAME, f->d_name);   /* a very long name is cut, never skipped */
        }
        closedir(w);
        if (n == -2) break;
    }
    closedir(d);
    if (n < 0) return -1;
    qsort(names, (size_t)n, CTU_NAME, by_name);
    return n;
}

int ctune_tools(char *running, size_t rn, char *boot, size_t bn)
{
    const char *root = ct_root(), *why = NULL;
    char (*names)[CTU_NAME] = NULL, pr[700];
    int n = 0, i;
    size_t l = 0;
    if (rn) running[0] = 0;
    if (bn) boot[0] = 0;
    if (srs_runenv_get()->sandbox) why = "SRS runs inside a sandbox, which hides the PC's programs and units";
    else if (!root) why = "a test with no made-up root: nothing real is looked at";
    else {
        DIR *d;
        snprintf(pr, sizeof pr, "%s/proc", root);
        if (!(d = opendir(pr))) why = "the list of running programs cannot be opened";
        else closedir(d);
    }
    if (!why && rn) gtune_cpu_co_writer(running, rn);
    if (!why && !(names = calloc(CTU_MAX_BOOT, CTU_NAME))) why = "out of memory";
    if (!why && (n = boot_appliers(root, names)) < 0) why = "the folder of enabled units cannot be read";
    if (why) {
        if (bn) snprintf(boot, bn, "unknown - could not check (%s)", why);
        free(names);
        return rn && running[0] ? 1 : -1;
    }
    for (i = 0; i < n && bn; i++) {
        if (l + strlen(names[i]) + 6 >= bn) { snprintf(boot + l, bn - l, "%s...", l ? ", " : ""); break; }
        l += (size_t)snprintf(boot + l, bn - l, "%s%s", l ? ", " : "", names[i]);
    }
    free(names);
    return (rn && running[0]) || (bn && boot[0]);
}

/* ------------------------------------------------------------------ the user's CPU agreement */
int ctune_agreement_get(char *date, size_t n)
{
    int v = gtune_ini_ver_get(CTU_AGREE_KEY, date, n);
    if (v != CPU_AGREEMENT_VERSION && date && n) date[0] = 0;
    return v == CPU_AGREEMENT_VERSION ? v : 0;   /* an older or newer text counts as not accepted */
}

int ctune_agreement_set(void)
{
    char v[64];
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(v, sizeof v, "%d, %04d-%02d-%02d", CPU_AGREEMENT_VERSION, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    return gtune_ini_put(CTU_AGREE_KEY, v) || ctune_agreement_get(NULL, 0) != CPU_AGREEMENT_VERSION ? -1 : 0;
}

int ctune_agreement_withdraw(void) { return gtune_ini_put(CTU_AGREE_KEY, NULL) || ctune_agreement_get(NULL, 0) ? -1 : 0; }

const char *ctune_agreement_par(int i, const char **head)
{
    if (i < 0 || i >= (int)(sizeof cpu_agreement / sizeof cpu_agreement[0]) || !cpu_agreement[i].text) return NULL;
    if (head) *head = cpu_agreement[i].head;
    return cpu_agreement[i].text;
}

/* ====================================================================================================================================
 * chain D (4.0 CPU writes, Task 8; RQ-D11): appended. Everything below is D's. See cpu_tune.h.
 * ==================================================================================================================================== */
void ctune_values_clear(ctune_values *v)
{
    int i;
    memset(v, 0, sizeof *v);
    v->boost = -1;
    for (i = 0; i < CT_MAX_CORES; i++) { v->co[i] = CS_CO_NONE; v->max_mhz[i] = -1; v->core[i] = i; }
    for (i = 0; i < CS_LIM_N; i++) v->lim[i] = -1;
}

static void ctd_init(ctune_session *s)
{
    if (s->dinit) return;
    ctune_values_clear(&s->v_start);
    ctune_values_clear(&s->v_cur);
    s->dinit = 1;
}

/* {"boost":B|null,"epp":"w","cores":[{"core":N,"max_mhz":M ...}]} -> v. 1 = boost 0/1 and at least one core read; 0 = not (v still cleared) */
static int ctd_state(const char *st, ctune_values *v, int *epp_locked, char *epp_why, size_t wn)
{
    const char *arr, *e, *b;
    int i, x, ncore = 0;
    ctune_values_clear(v);
    if (epp_locked) *epp_locked = 0;
    if (epp_why && wn) epp_why[0] = 0;
    if (!is_obj(st)) return 0;
    b = tj_key(st, "boost");
    if (b && present(st, "boost") && tj_num(b, &x) && (x == 0 || x == 1)) v->boost = x;
    tj_text(tj_key(st, "epp"), v->epp, sizeof v->epp);
    if (epp_locked) *epp_locked = flag(st, "epp_locked");
    if (epp_why && wn) tj_text(tj_key(st, "epp_why"), epp_why, wn);
    arr = tj_key(st, "cores");
    for (i = 0; is_arr(arr) && i < CT_MAX_CORES && (e = tj_at(arr, i)); i++) {
        int c, m;
        if (!num(e, "core", &c) || !num(e, "max_mhz", &m) || c < 0 || c >= CT_MAX_CORES || m < 0) { ncore = 0; break; }
        v->max_mhz[c] = m;
        if (c + 1 > ncore) ncore = c + 1;
    }
    v->n = ncore;
    if (!(v->boost >= 0 && ncore > 0)) { ctune_values_clear(v); return 0; }   /* never half a block */
    return 1;
}

static void ctd_lim_take(ctune_session *s, const char *res);   /* (Task 12) the limits block: below, at the end of the file */

static void ctd_boost_take(ctune_session *s, const char *res)
{
    const char *b = tj_key(res, "boost");
    char code[48] = "";
    ctd_init(s);
    s->boost_ok = 0;
    s->boost_ask = 0;
    s->boost_code[0] = 0;
    tj_text(tj_key(res, "boost_why"), s->boost_why, sizeof s->boost_why);
    tj_text(tj_key(res, "boost_code"), code, sizeof code);
    if (present(res, "boost") && is_obj(b)) {
        s->boost_ok = ctd_state(b, &s->v_start, &s->epp_locked, s->epp_why, sizeof s->epp_why);
        if (!s->boost_ok) {   /* a block that cannot be read: never a part of the session */
            ctune_values_clear(&s->v_start);
            cpy(s->boost_code, sizeof s->boost_code, "unreadable");
            cpy(s->boost_why, sizeof s->boost_why, "the service's boost block of the begin answer could not be read, so boost, EPP and the highest clock are not changed in this session");
        }
        return;
    }
    /* no boost part: only the exact words below are taken; anything else (or nothing) is "unknown", never a question */
    if (!strcmp(code, "cpu-boost-not-reset")) { cpy(s->boost_code, sizeof s->boost_code, code); s->boost_ask = 1; }
    else if (!strcmp(code, "boost-read-only") || !strcmp(code, "state-unwritable")) cpy(s->boost_code, sizeof s->boost_code, code);
    else cpy(s->boost_code, sizeof s->boost_code, "unknown");
    if (!s->boost_why[0]) cpy(s->boost_why, sizeof s->boost_why, "this session has no boost part (the service did not say why)");
}

void ctd_begin_take(ctune_session *s, const char *res)
{
    ctd_boost_take(s, res);   /* (its block parse clears v_start: the limits come after it) */
    ctd_lim_take(s, res);     /* (Task 12) */
}

void ctune_cur_co(ctune_session *s, int core, const cs_read *rb)
{
    int i, co;
    if (core < 0 || core >= CT_MAX_CORES || !rb || rb->state != COS_OK) return;
    ctd_init(s);
    for (i = 0; i < CT_MAX_CORES; i++) if ((i == core || s->v_cur.co[i] != CS_CO_NONE) && cs_co_of(rb, i, &co)) s->v_cur.co[i] = co;
    if (s->v_cur.n < core + 1) s->v_cur.n = core + 1;
}

/* ------------------------------------------------------------------ status, chain D's members */
static int ctd_join_kinds(const char *kinds, char *out, size_t n)
{
    int i, k = 0;
    const char *e;
    size_t l = 0;
    out[0] = 0;
    for (i = 0; is_arr(kinds) && i < 8 && (e = tj_at(kinds, i)); i++) {
        char kk[16] = "";
        tj_text(tj_key(e, "kind"), kk, sizeof kk);
        if (!kk[0]) continue;
        l += (size_t)snprintf(out + l, n - l, "%s%s", k ? "," : "", kk);
        k++;
        if (l + 20 >= n) break;
    }
    return k;
}

/* (Task 12) the limits members of the status: defined at the end of the file */
static void ctd_lim_svc_clear(ctune_svc *v);
static void ctd_lim_status(ctune_svc *v, const char *lim);
static void ctd_lim_earlier(ctune_svc *v, const char *lim);
static int ctd_pm_limits(double v[CS_LIM_N], int fresh, char *why, size_t n);

int ctune_status_d(ctune_svc *v)
{
    char *line = NULL, code[48] = "", msg[300] = "";
    const char *res, *cpu, *x, *bo;
    int rc = ctune_status(v), ok = 0;
    v->boost_write_ok = v->lim_write_ok = 0;
    v->boost_why[0] = v->lim_why[0] = v->prev_kinds[0] = v->live_why[0] = 0;
    v->agreement_needed = 0;
    ctune_values_clear(&v->prev_set);
    ctune_values_clear(&v->live);
    v->live_have = 0;
    ctd_lim_svc_clear(v);   /* (Task 12) */
    if (rc) return rc;
    /* what A's own status already says: an open session needs D's values to be told (unknown until they are read); no session and a last return that is
       not confirmed back is "not confirmed"; else nothing is live */
    if (v->sess_open) { v->live_have = -1; cpy(v->live_why, sizeof v->live_why, "the service's second status request (the open CPU session's values) was not answered"); }
    else if (v->last_have && !v->last_ok) { v->live_have = -2; cpy(v->live_why, sizeof v->live_why, v->last_why[0] ? v->last_why : "the service says its last return was not confirmed"); }
    cpy(v->boost_why, sizeof v->boost_why, "the service's boost status could not be read");
    cpy(v->lim_why, sizeof v->lim_why, "this service has no limits status");
    if (ct_call(status_req, CTU_WAIT_STATUS_MS, &line, code, sizeof code, msg, sizeof msg) || !answer_ok(line, &ok) || !ok) { free(line); return 0; }
    res = tj_key(line, "result");
    cpu = tj_key(res, "cpu");
    if (!is_obj(cpu)) { free(line); return 0; }
    num(cpu, "agreement_needed", &v->agreement_needed);
    bo = tj_key(cpu, "boost");
    if (is_obj(bo)) {
        char w[16] = "";
        tj_text(tj_key(bo, "write"), w, sizeof w);
        v->boost_write_ok = !strcmp(w, "ok");   /* anything else is read-only */
        tj_text(tj_key(bo, "why"), v->boost_why, sizeof v->boost_why);
        if (!v->boost_write_ok && !v->boost_why[0]) cpy(v->boost_why, sizeof v->boost_why, "the service does not say why boost is read-only");
    } else cpy(v->boost_why, sizeof v->boost_why, "this service has no boost status (an older one)");
    v->have_lim = tj_has(tj_key(res, "capabilities"), "cpu-limits-tune-v1");   /* (Task 12) the word, not the minor */
    x = tj_key(cpu, "limits");
    if (is_obj(x) && v->have_lim) {
        char w[16] = "";
        tj_text(tj_key(x, "write"), w, sizeof w);
        v->lim_write_ok = !strcmp(w, "ok");
        tj_text(tj_key(x, "why"), v->lim_why, sizeof v->lim_why);
        if (!v->lim_write_ok && !v->lim_why[0]) cpy(v->lim_why, sizeof v->lim_why, "the service does not say why the limits are read-only");
        ctd_lim_status(v, x);
    } else if (!v->have_lim) cpy(v->lim_why, sizeof v->lim_why, "the SRS service running is an older build without the PBO limits: update SRS and restart its GPU service (srs-burnerd)");
    x = tj_key(cpu, "last_return");
    if (is_obj(x)) ctd_join_kinds(tj_key(x, "kinds"), v->prev_kinds, sizeof v->prev_kinds);
    x = tj_key(cpu, "earlier_boot");
    if (is_obj(x) && is_obj(tj_key(x, "boost")) && is_obj(tj_key(tj_key(x, "boost"), "cur"))) ctd_state(tj_key(tj_key(x, "boost"), "cur"), &v->prev_set, NULL, NULL, 0);
    if (is_obj(x)) ctd_lim_earlier(v, tj_key(x, "limits"));   /* (Task 12) earlier_boot.limits: touched, cur */
    /* the live values: what differs from the open session's start. A block that cannot be read is "unknown", never "nothing differs" */
    x = tj_key(cpu, "session");
    if (is_obj(x)) {
        const char *cs = tj_key(x, "cores"), *e;
        ctune_values st, cu;
        int i, nc = 0, bad = 0;
        ctune_values_clear(&st);
        ctune_values_clear(&cu);
        for (i = 0; is_arr(cs) && i < CT_MAX_CORES && (e = tj_at(cs, i)); i++) {
            int c, a, b2;
            if (!num(e, "core", &c) || !num(e, "start", &a) || !num(e, "cur", &b2) || c < 0 || c >= CT_MAX_CORES) { bad = 1; break; }
            if (a != b2) v->live.co[c] = b2;
            if (v->live.n < c + 1) v->live.n = c + 1;
            nc++;
        }
        if (!is_arr(cs) || nc < 1) bad = 1;
        if (!bad && is_obj(bo)) {
            const char *sb = tj_key(bo, "start"), *cb = tj_key(bo, "cur");
            int so = is_obj(sb), co = is_obj(cb);
            if (so != co) bad = 1;   /* one of the two blocks is missing */
            else if (so) {
                if (!ctd_state(sb, &st, NULL, NULL, 0) || !ctd_state(cb, &cu, NULL, NULL, 0)) bad = 1;
                else {
                    int top = 0;
                    if (st.boost != cu.boost) v->live.boost = cu.boost;
                    if (st.epp[0] && strcmp(st.epp, cu.epp)) cpy(v->live.epp, sizeof v->live.epp, cu.epp);
                    /* a boost change moves every highest clock to the new top: those are not SRS's own settings. Only a core below the top is one */
                    for (i = 0; i < cu.n && i < CT_MAX_CORES; i++) if (cu.max_mhz[i] > top) top = cu.max_mhz[i];
                    for (i = 0; i < cu.n && i < CT_MAX_CORES; i++)
                        if (st.max_mhz[i] >= 0 && cu.max_mhz[i] >= 0 && st.max_mhz[i] != cu.max_mhz[i] && (st.boost == cu.boost || cu.max_mhz[i] < top)) {
                            v->live.max_mhz[i] = cu.max_mhz[i];
                            if (v->live.n < i + 1) v->live.n = i + 1;
                        }
                }
            }
        }
        if (bad) { ctune_values_clear(&v->live); v->live_have = -1; cpy(v->live_why, sizeof v->live_why, "the open CPU session's values in the service's status could not be read"); }
        else { v->live_have = 1; v->live_why[0] = 0; }
    }
    free(line);
    return 0;
}

/* ------------------------------------------------------------------ cpu_boost_set */
static int ctd_word_ok(const char *w)
{
    size_t i, l = strlen(w);
    if (l < 1 || l >= CPW_EPP_MAX) return 0;
    for (i = 0; i < l; i++) if (!((w[i] >= 'a' && w[i] <= 'z') || w[i] == '_')) return 0;
    return 1;
}

/* ONE item (boost, or EPP, or a highest clock) in one request: the return table of ctune_set (see cpu_tune.h) */
static int bs_one(ctune_session *s, int boost, const char *epp, int max_mhz, int core, int ignore_pstate_tool, ctune_values *rb)
{
    char req[400], *line = NULL, c[48] = "", err[300] = "";
    const char *res;
    int rc, ok = 0, i, bad = 0;
    size_t l;
    ctune_values got;
    if (rb) ctune_values_clear(rb);
    clear_report(s);
    if (!s->open) {
        cpy(s->code, sizeof s->code, "no-session");
        cpy(s->msg, sizeof s->msg, "no CPU session is open here: nothing was sent");
        return CTUNE_NOT_SENT;
    }
    if (epp && !*epp) epp = NULL;
    if (boost < -1 || boost > 1 || (epp && !ctd_word_ok(epp)) || (max_mhz != -1 && (max_mhz < 100 || max_mhz > 10000)) ||
        (core < -1 || core >= CT_MAX_CORES) || (max_mhz == -1 && core != -1) || (boost == -1 && !epp && max_mhz == -1)) {
        cpy(s->code, sizeof s->code, "bad-request");
        cpy(s->msg, sizeof s->msg, "boost 0 or 1, an EPP word, a highest clock of 100 to 10000 MHz (and a core number with it): nothing was sent");
        return CTUNE_REFUSED;
    }
    ctd_init(s);
    l = (size_t)snprintf(req, sizeof req, "{\"method\":\"cpu_boost_set\",\"session\":\"%s\"", s->token);
    if (boost >= 0) l += (size_t)snprintf(req + l, sizeof req - l, ",\"boost\":%s", boost ? "true" : "false");
    if (epp) l += (size_t)snprintf(req + l, sizeof req - l, ",\"epp\":\"%s\"", epp);
    if (max_mhz != -1) {
        l += (size_t)snprintf(req + l, sizeof req - l, ",\"max_mhz\":%d", max_mhz);
        if (core >= 0) l += (size_t)snprintf(req + l, sizeof req - l, ",\"core\":%d", core);
    }
    if (ignore_pstate_tool) l += (size_t)snprintf(req + l, sizeof req - l, ",\"ignore_pstate_tool\":true");
    snprintf(req + l, sizeof req - l, "}\n");
    if ((rc = ct_call(req, CTU_WAIT_SET_MS, &line, s->code, sizeof s->code, s->msg, sizeof s->msg))) return rc;
    if (!answer_ok(line, &ok)) {
        unreadable(s->code, sizeof s->code, s->msg, sizeof s->msg, "a boost / EPP / highest-clock change");
        free(line);
        return CTUNE_UNKNOWN;
    }
    if (ok) {
        res = tj_key(line, "result");
        bad = !ctd_state(tj_key(res, "boost"), &got, NULL, NULL, 0);
        if (!bad && ((boost >= 0 && got.boost != boost) || (epp && strcmp(got.epp, epp)))) bad = 1;   /* defence in depth: the read-back must say what was asked */
        if (!bad && max_mhz != -1) for (i = 0; i < got.n; i++) if ((core < 0 || core == i) && got.max_mhz[i] < 0) bad = 1;
        if (!bad && core >= 0 && max_mhz != -1 && got.n <= core) bad = 1;   /* the core asked for must be in the read-back */
        if (bad) {
            unreadable(s->code, sizeof s->code, s->msg, sizeof s->msg, "a boost / EPP / highest-clock change");
            free(line);
            return CTUNE_UNKNOWN;   /* the session is held: end it */
        }
        if (rb) *rb = got;
        /* cur: only the items SRS has set, refreshed from this whole read-back (a boost write moves every highest clock) */
        if (boost >= 0 || s->v_cur.boost >= 0) s->v_cur.boost = got.boost;
        if (epp || s->v_cur.epp[0]) cpy(s->v_cur.epp, sizeof s->v_cur.epp, got.epp);
        for (i = 0; i < CT_MAX_CORES && i < got.n; i++)
            if (s->v_cur.max_mhz[i] >= 0 || (max_mhz != -1 && (core < 0 || core == i))) s->v_cur.max_mhz[i] = got.max_mhz[i];
        if (s->v_cur.n < got.n) s->v_cur.n = got.n;
        s->ok_ms = now_ms();
        s->hb_fail = 0;
        free(line);
        return CTUNE_OK;
    }
    take_error(s, line);
    tj_text(tj_key(line, "code"), c, sizeof c);
    tj_text(tj_key(line, "error"), err, sizeof err);
    if (strstr(err, "unknown method")) {   /* a service older than 1.9 */
        cpy(s->code, sizeof s->code, "old-service");
        cpy(s->msg, sizeof s->msg, "the SRS service running is an older one that cannot change these settings; it is replaced at its next start");
        free(line);
        return CTUNE_REFUSED;
    }
    if (!strcmp(c, "readback-mismatch") || !strcmp(c, "write-failed") || present(line, "returned")) {   /* a safety stop: the session ended */
        s->returned = flag(line, "returned");
        cpy(s->reason, sizeof s->reason, s->msg);
        take_return_extras(s, line);
        s->open = 0;
        free(line);
        if (!s->returned) {
            char keep[700];
            cpy(keep, sizeof keep, s->msg);
            rc = ctune_return_check(s);
            if (rc == CTUNE_CHECK_UNREAD) cpy(s->msg, sizeof s->msg, keep);
            else if (rc == CTUNE_CHECK_HELD) return CTUNE_UNKNOWN;
        }
        return CTUNE_STOPPED;
    }
    free(line);
    if (!strcmp(c, "cpu-session-returning")) { s->returning = 1; return CTUNE_REFUSED; }
    if (!strcmp(c, "no-session") || !strcmp(c, "not-yours")) {
        s->open = 0;
        if (ctune_return_check(s) == CTUNE_CHECK_HELD) return CTUNE_UNKNOWN;
        return CTUNE_LOST;
    }
    /* the refusals D's dispatch gives only after the service's own session check: they say the session lives */
    if (!strcmp(c, "boost-read-only") || !strcmp(c, "epp-locked") || !strcmp(c, "epp-unknown") || !strcmp(c, "no-such-core") || !strcmp(c, "max-start-unknown") ||
        !strcmp(c, "outside-limits") || !strcmp(c, "pstate-tool-running") || !strcmp(c, "pstate-tool-new") || !strcmp(c, "sysfs-refused") || !strcmp(c, "state-unwritable"))
        s->ok_ms = now_ms();
    if (!strcmp(c, "pstate-tool-running") || !strcmp(c, "pstate-tool-new")) s->ask = CTUNE_ASK_PSTATE_TOOL;   /* never carried: the next call asks again */
    return CTUNE_REFUSED;
}

/* after a request that stopped part-way: what the kernel shows now for the items SRS set (or applied), so v_cur never keeps an old value of an item that
   changed (read only) */
static void ctd_refresh_cur(ctune_session *s, int ab, int ae, const int *am)
{
    const char *root = ct_root();
    cpw_ps_state *f;
    int i;
    if (!root || !s->open || !(f = malloc(sizeof *f))) return;
    if (cpw_ps_read(root, f) >= 0 && f->usable) {
        ctd_init(s);
        if ((ab || s->v_cur.boost >= 0) && f->boost >= 0) s->v_cur.boost = f->boost;
        if ((ae || s->v_cur.epp[0]) && f->epp[0] && !f->epp_mixed) cpy(s->v_cur.epp, sizeof s->v_cur.epp, f->epp);
        for (i = 0; i < CT_MAX_CORES && i < f->n; i++)
            if ((am[i] || s->v_cur.max_mhz[i] >= 0) && f->max_khz[i] > 0) s->v_cur.max_mhz[i] = (int)((f->max_khz[i] + 500) / 1000);
        if (s->v_cur.n < f->n) s->v_cur.n = f->n;
    }
    free(f);
}

int ctune_boost_set(ctune_session *s, int boost, const char *epp, int max_mhz, int core, int ignore_pstate_tool, ctune_values *rb)
{
    struct { int b, m, c; const char *e; char name[64]; } it[CT_MAX_CORES + 3];
    int n = 0, k, rc = CTUNE_OK, i, ab = 0, ae = 0, am[CT_MAX_CORES];
    char okn[200] = "", rest[300] = "", orig[700];
    ctune_values got;
    if (rb) ctune_values_clear(rb);
    s->applied[0] = 0;
    memset(am, 0, sizeof am);
    if (epp && !*epp) epp = NULL;
    /* a request the client can see is wrong (or no item at all) goes through the single-item path once: its own refusal words */
    if (boost < -1 || boost > 1 || (epp && !ctd_word_ok(epp)) || (max_mhz != -1 && (max_mhz < 100 || max_mhz > 10000)) || (core < -1 || core >= CT_MAX_CORES) ||
        (max_mhz == -1 && core != -1) || (boost == -1 && !epp && max_mhz == -1))
        return bs_one(s, boost, epp, max_mhz, core, ignore_pstate_tool, rb);
    /* ONE item per request, in the service's own order (boost, EPP, highest clock), so a refusal in the middle says exactly which were applied */
    if (boost >= 0) { it[n].b = boost; it[n].e = NULL; it[n].m = -1; it[n].c = -1; snprintf(it[n].name, sizeof it[n].name, "boost %s", boost ? "on" : "off"); n++; }
    if (epp) { it[n].b = -1; it[n].e = epp; it[n].m = -1; it[n].c = -1; snprintf(it[n].name, sizeof it[n].name, "EPP %s", epp); n++; }
    if (max_mhz != -1) {
        int lo = core >= 0 ? core : 0, hi = core >= 0 ? core : (s->dinit && s->boost_ok && s->v_start.n > 0 ? s->v_start.n - 1 : -1);
        if (hi < 0) { it[n].b = -1; it[n].e = NULL; it[n].m = max_mhz; it[n].c = -1; snprintf(it[n].name, sizeof it[n].name, "every core's highest clock %d MHz", max_mhz); n++; }
        else for (i = lo; i <= hi && n < CT_MAX_CORES + 3; i++) {
            it[n].b = -1; it[n].e = NULL; it[n].m = max_mhz; it[n].c = i;
            snprintf(it[n].name, sizeof it[n].name, "Core %d's highest clock %d MHz", i, max_mhz);
            n++;
        }
    }
    for (k = 0; k < n; k++) {
        ctune_values one;
        rc = bs_one(s, it[k].b, it[k].e, it[k].m, it[k].c, ignore_pstate_tool, &one);
        if (rc != CTUNE_OK) break;
        got = one;
        if (it[k].b >= 0) ab = 1;
        if (it[k].e) ae = 1;
        if (it[k].m != -1) { if (it[k].c >= 0) am[it[k].c] = 1; else for (i = 0; i < CT_MAX_CORES; i++) am[i] = 1; }
        snprintf(okn + strlen(okn), sizeof okn - strlen(okn), "%s%s", okn[0] ? ", " : "", it[k].name);
    }
    if (rc == CTUNE_OK) {
        if (rb) *rb = got;
        cpy(s->applied, sizeof s->applied, okn);
        if (ignore_pstate_tool) { char run[96] = ""; if (ct_root()) cpw_pstate_programs(ct_root(), run, sizeof run); cpy(s->pstools, sizeof s->pstools, run); }   /* the running names only (M-8) */
        return CTUNE_OK;
    }
    if (k == 0) return rc;   /* nothing was applied: the plain answer of that refusal */
    /* some items were applied and a later one was not: say so, and bring v_cur up to what the kernel shows now */
    for (i = k; i < n && strlen(rest) + 70 < sizeof rest; i++) snprintf(rest + strlen(rest), sizeof rest - strlen(rest), "%s%s", rest[0] ? ", " : "", it[i].name);
    cpy(orig, sizeof orig, s->msg);
    cpy(s->applied, sizeof s->applied, okn);
    snprintf(s->msg, sizeof s->msg, "applied before this stopped: %s. Not applied: %s. %s", okn, rest, orig);
    if (s->open) ctd_refresh_cur(s, ab, ae, am);
    return rc;
}

/* ------------------------------------------------------------------ program scans (read only) */
/* the links under ROOT/etc/systemd/system/NAME.wants whose unit name STARTS with one of words: only a look. Count, or -1 when the folder cannot be looked into */
static int ctd_boot_units(const char *root, const char *const *words, int nw, char names[CTU_MAX_BOOT][CTU_NAME])
{
    char base[600], dir[900], p[1100];
    DIR *d, *w;
    struct dirent *e, *f;
    int n = 0, i, k, fail = 0;
    snprintf(base, sizeof base, "%s/etc/systemd/system", root);
    if (!(d = opendir(base))) return errno == ENOENT ? 0 : -1;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 6, ".wants") || l + strlen(base) + 2 > sizeof dir) continue;
        snprintf(dir, sizeof dir, "%s/%s", base, e->d_name);
        if (!(w = opendir(dir))) { if (errno != ENOENT) fail = 1; continue; }
        while ((f = readdir(w))) {
            struct stat sb;
            for (k = 0; k < nw; k++) if (!strncasecmp(f->d_name, words[k], strlen(words[k]))) break;
            if (k == nw) continue;
            snprintf(p, sizeof p, "%s/%s", dir, f->d_name);
            if (lstat(p, &sb) || !S_ISLNK(sb.st_mode)) continue;
            for (i = 0; i < n; i++) if (!strncmp(names[i], f->d_name, CTU_NAME - 1)) break;
            if (i == n && n < CTU_MAX_BOOT) cpy(names[n++], CTU_NAME, f->d_name);
        }
        closedir(w);
    }
    closedir(d);
    if (fail) return -1;
    qsort(names, (size_t)n, CTU_NAME, by_name);
    return n;
}

static int ctd_proc_comm(const char *root, const char *comm)
{
    char p[600], cm[32];
    DIR *d;
    struct dirent *e;
    int hit = 0;
    snprintf(p, sizeof p, "%s/proc", root);
    if (!(d = opendir(p))) return 0;
    while (!hit && (e = readdir(d))) {
        char *end;
        long pid = strtol(e->d_name, &end, 10);
        int fd;
        ssize_t r;
        if (*end || pid <= 0 || pid == (long)getpid()) continue;
        snprintf(p, sizeof p, "%s/proc/%ld/comm", root, pid);
        if ((fd = open(p, O_RDONLY | O_CLOEXEC)) < 0) continue;
        r = read(fd, cm, sizeof cm - 1);
        close(fd);
        if (r <= 0) continue;
        cm[r] = 0;
        cm[strcspn(cm, "\n")] = 0;
        hit = !strcmp(cm, comm);
    }
    closedir(d);
    return hit;
}

/* "run" plus the enabled units not already named, as "name (enabled at boot)" */
static void ctd_join_enabled(char *out, size_t n, const char *run, char names[CTU_MAX_BOOT][CTU_NAME], int nn)
{
    int i;
    size_t l = (size_t)snprintf(out, n, "%s", run);
    for (i = 0; i < nn && l + 40 < n; i++) {
        char b[CTU_NAME];
        char *dot;
        cpy(b, sizeof b, names[i]);
        if ((dot = strstr(b, ".service"))) *dot = 0;
        if (run[0] && strcasestr(run, b)) continue;
        l += (size_t)snprintf(out + l, n - l, "%s%s (enabled at boot)", l ? ", " : "", b);
    }
}

int ctune_programs(char *pstate, size_t pn, char *cooler, size_t cn)
{
    /* (4.3 Task 37) pw[] names units enabled at boot. archmode is not in it on purpose: its archmode.service is a oneshot
       "restore-state" at start-up, not one of its loops; the loops ("archmode scaling|automode|charger") are found running
       by cpw_pstate_programs below, the same rule for srs-burnerd and the client */
    static const char *const pw[] = { "power-profiles-daemon", "tuned", "auto-cpufreq", "tlp", "system76-power", "cpupower-gui", "gamemode", "corectrl" };
    static const char *const cw[] = { "coolercontrold" };
    const char *root = ct_root(), *why = NULL;
    char (*names)[CTU_NAME] = NULL;
    char run[400] = "", un[200];
    int nn = 0, nb;
    if (pn) pstate[0] = 0;
    if (cn) cooler[0] = 0;
    if (srs_runenv_get()->sandbox) why = "SRS runs inside a sandbox, which hides the PC's programs and units";
    else if (!root) why = "a test with no made-up root: nothing real is looked at";
    else {
        DIR *d;
        char pr[700];
        snprintf(pr, sizeof pr, "%s/proc", root);
        if (!(d = opendir(pr))) why = "the list of running programs cannot be opened";
        else closedir(d);
    }
    if (why) {
        snprintf(un, sizeof un, "unknown - could not check (%s)", why);
        if (pn) cpy(pstate, pn, un);
        if (cn) cpy(cooler, cn, un);
        return -1;
    }
    if (!(names = calloc(CTU_MAX_BOOT, CTU_NAME))) {
        if (pn) cpy(pstate, pn, "unknown - could not check (out of memory)");
        if (cn) cpy(cooler, cn, "unknown - could not check (out of memory)");
        return -1;
    }
    cpw_pstate_programs(root, run, sizeof run);
    nb = ctd_boot_units(root, pw, (int)(sizeof pw / sizeof pw[0]), names);
    if (nb < 0) {
        snprintf(un, sizeof un, "%s%sunknown - the folder of enabled units cannot be read", run, run[0] ? ", " : "");
        if (pn) cpy(pstate, pn, un);
    } else if (pn) ctd_join_enabled(pstate, pn, run, names, nb);
    run[0] = 0;
    if (ctd_proc_comm(root, "coolercontrold")) cpy(run, sizeof run, "CoolerControl (coolercontrold)");
    nn = ctd_boot_units(root, cw, 1, names);
    if (nn < 0) {
        snprintf(un, sizeof un, "%s%sunknown - the folder of enabled units cannot be read", run, run[0] ? ", " : "");
        if (cn) cpy(cooler, cn, un);
    } else if (cn) ctd_join_enabled(cooler, cn, run, names, nn);
    free(names);
    {
        int found = (pn && pstate[0] && strncmp(pstate, "unknown", 7)) || (cn && cooler[0] && strncmp(cooler, "unknown", 7));
        int unk = (nb < 0) || (nn < 0);
        return found ? 1 : unk ? -1 : 0;
    }
}

/* ------------------------------------------------------------------ drift (read only, never fights) */
int ctune_drift(const ctune_session *s, char *b, size_t n)
{
    const char *root = ct_root();
    cpw_ps_state *f = NULL;
    cs_read *co = NULL;
    int i, cnt = 0, unk = 0, want_ps, want_co = 0, want_lim = 0;
    size_t l = 0;
    char note[300] = "";
    if (n) b[0] = 0;
    if (!s->dinit || !s->open) return 0;   /* after the session ended SRS's own return is not drift */
    want_ps = s->v_cur.boost >= 0 || s->v_cur.epp[0];
    for (i = 0; i < CT_MAX_CORES; i++) {
        if (s->v_cur.max_mhz[i] >= 0) want_ps = 1;
        if (s->v_cur.co[i] != CS_CO_NONE) want_co = 1;
    }
    for (i = 0; i < CS_LIM_N; i++) if (s->v_cur.lim[i] >= 0) want_lim = 1;   /* (Task 12) */
    if (!want_ps && !want_co && !want_lim) return 0;
    if (!root || srs_runenv_get()->sandbox) { snprintf(b, n, "could not check what changed: %s", root ? "SRS runs inside a sandbox" : "a test with no made-up root"); return -1; }
#define DR(...) do { l += (size_t)snprintf(b + l, l < n ? n - l : 0, __VA_ARGS__); cnt++; } while (0)
    if (want_ps) {
        f = malloc(sizeof *f);
        if (!f || cpw_ps_read(root, f) < 0 || !f->usable) { unk = 1; snprintf(note, sizeof note, "the power files could not be read"); }
        else {
            if (s->v_cur.boost >= 0 && (f->boost != s->v_cur.boost || f->boost_mixed)) {
                if (f->boost < 0) DR("%sboost cannot be read now (SRS set %d)", l ? "; " : "", s->v_cur.boost);
                else DR("%sboost now reads %d (SRS set %d)", l ? "; " : "", f->boost_mixed ? !s->v_cur.boost : f->boost, s->v_cur.boost);
            }
            if (s->v_cur.epp[0] && (f->epp_mixed || strcmp(f->epp, s->v_cur.epp))) DR("%sEPP now reads %s (SRS set %s)", l ? "; " : "", f->epp_mixed ? "different words" : f->epp, s->v_cur.epp);
            for (i = 0; i < CT_MAX_CORES; i++) {
                long mhz;
                if (s->v_cur.max_mhz[i] < 0) continue;
                mhz = i < f->n && f->max_khz[i] > 0 ? (f->max_khz[i] + 500) / 1000 : -1;
                if (mhz < 0 || labs(mhz - s->v_cur.max_mhz[i]) > CPW_MAX_TOL_KHZ / 1000)
                    DR("%sCore %d's highest clock now reads %s (SRS set %d MHz)", l ? "; " : "", i, mhz < 0 ? "unreadable" : "a different value", s->v_cur.max_mhz[i]);
            }
        }
    }
    if (want_co) {
        int v;
        co = calloc(1, sizeof *co);
        if (!co) { unk = 1; snprintf(note, sizeof note, "out of memory"); }
        else {
            gtune_cpu_co(co);
            if (co->state != COS_OK) { unk = 1; snprintf(note, sizeof note, "the CO values could not be read%s%s", co->why[0] ? ": " : "", co->why); }
            else for (i = 0; i < CT_MAX_CORES; i++)
                if (s->v_cur.co[i] != CS_CO_NONE && (!cs_co_of(co, i, &v) || v != s->v_cur.co[i]))
                    { if (cs_co_of(co, i, &v)) DR("%sCore %d's CO now reads %d (SRS set %d)", l ? "; " : "", i, v, s->v_cur.co[i]);
                      else DR("%sCore %d's CO cannot be read now (SRS set %d)", l ? "; " : "", i, s->v_cur.co[i]); }
        }
    }
    if (want_lim) {   /* (Task 12) the limits SRS set, through chain C's user-side PM read (at most one real read a second) */
        double pv[CS_LIM_N];
        char pw[300];
        if (ctd_pm_limits(pv, 0, pw, sizeof pw) < 0) { unk = 1; snprintf(note, sizeof note, "%s", pw); }
        else for (i = 0; i < CS_LIM_N; i++) {
            if (s->v_cur.lim[i] < 0) continue;
            if (pv[i] < 0) DR("%s%s cannot be read now (SRS set %d %s)", l ? "; " : "", ctune_lim_name(i), s->v_cur.lim[i], ctune_lim_unit(i));
            else if (!cs_lim_match(pv[i], s->v_cur.lim[i])) DR("%s%s now reads %.0f %s (SRS set %d %s)", l ? "; " : "", ctune_lim_name(i), pv[i], ctune_lim_unit(i), s->v_cur.lim[i], ctune_lim_unit(i));
        }
    }
#undef DR
    free(f);
    free(co);
    if (cnt == 0 && unk) { snprintf(b, n, "could not check what changed: %s", note); return -1; }
    if (unk && l + 3 < n) snprintf(b + l, n - l, "; (part could not be checked: %s)", note);
    return cnt;
}

/* ------------------------------------------------------------------ the machine-check quiet gate (client side; R-5, AM-1) */
#define CTU_QUIET_MS 15000
#define CTU_KEEP_TAIL (256u << 10)         /* of the kept kernel log only the END is parsed: the newest lines are the ones that matter */
#define CTU_KEPT_EVENTS 512
#define CTU_SLACK_MS 2000                  /* the monotonic clock and the log's stamps start a moment apart: a line is counted this much younger (not in tests) */
static pthread_mutex_t qmu = PTHREAD_MUTEX_INITIALIZER;
static mce_watch *q_w;
static long long q_last_ms;        /* CLOCK_MONOTONIC ms of the last machine-check line (seen, or computed from the kept log's age); 0 = none */
static int q_lost;                 /* mce_lost() as last seen: only a GROWTH is a new overrun */
static int q_cause;                /* what q_last_ms stands for: 0 a machine-check line, 1 a kernel-log overrun, 2 the kept log could not be read whole */
static char q_why[300] = "unknown: the machine-check watch is not open";

static int quiet_wait_ms(void)
{
    const char *e = testing_on() ? getenv("SRS_TEST_CPUTUNE_QUIET_MS") : NULL;
    long v = e ? strtol(e, NULL, 10) : 0;
    return v >= 100 && v <= CTU_QUIET_MS ? (int)v : CTU_QUIET_MS;
}

/* the clock the kernel log's stamps are on, in microseconds: CLOCK_MONOTONIC (printk's local_clock does NOT count the time the PC spent suspended,
   and /proc/uptime does). A test may name the made-up monotonic seconds (SRS_TEST_CPUTUNE_MONO_S) or, without it, the made-up /proc/uptime. -1 = unknown */
static long long log_clock_us(const char *root)
{
    if (testing_on()) {
        const char *m = getenv("SRS_TEST_CPUTUNE_MONO_S");
        char p[700], b[64];
        int fd;
        ssize_t r;
        double up;
        if (m && *m) { double v = strtod(m, NULL); return v > 0 ? (long long)(v * 1e6) : -1; }
        snprintf(p, sizeof p, "%s/proc/uptime", root ? root : "");
        if ((fd = open(p, O_RDONLY | O_CLOEXEC)) < 0) return -1;
        r = read(fd, b, sizeof b - 1);
        close(fd);
        if (r <= 0) return -1;
        b[r] = 0;
        up = strtod(b, NULL);
        return up > 0 ? (long long)(up * 1e6) : -1;
    } else {
        struct timespec ts;
        if (clock_gettime(CLOCK_MONOTONIC, &ts)) return -1;
        return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
    }
}

/* the kept kernel log, read once from its start. Only the END (the last CTU_KEEP_TAIL bytes, from a line start) is kept: *cut = 1 when older text was dropped.
   NULL (why) when it cannot be read */
static char *kept_text(const char *path, char *why, size_t wn, int *cut)
{
    size_t cap = 2 * (size_t)CTU_KEEP_TAIL + 16384, len = 0;
    char *t = malloc(cap), rec[8192 + 1];
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC), isdev = !strcmp(path, "/dev/kmsg");
    *cut = 0;
    if (!t || fd < 0) { snprintf(why, wn, "the kept kernel log cannot be read (%s)", fd < 0 ? strerror(errno) : "out of memory"); free(t); if (fd >= 0) close(fd); return NULL; }
    for (;;) {
        ssize_t r = read(fd, rec, sizeof rec - 1);
        if (r < 0 && (errno == EPIPE || errno == EINTR)) continue;   /* /dev/kmsg: records were overwritten; the next one is the oldest left */
        if (r <= 0) { if (r < 0 && errno != EAGAIN) { snprintf(why, wn, "the kept kernel log cannot be read (%s)", strerror(errno)); free(t); close(fd); return NULL; } break; }
        if (len + (size_t)r + 2 > cap - 16384 - 1) {   /* drop the oldest: keep the last CTU_KEEP_TAIL bytes, starting at a line */
            size_t from = len > CTU_KEEP_TAIL ? len - CTU_KEEP_TAIL : 0;
            while (from < len && t[from - (from ? 1 : 0)] != '\n') from++;
            memmove(t, t + from, len - from);
            len -= from;
            *cut = 1;
        }
        memcpy(t + len, rec, (size_t)r);
        len += (size_t)r;
        if (isdev && t[len - 1] != '\n') t[len++] = '\n';
    }
    close(fd);
    if (len > CTU_KEEP_TAIL) {
        size_t from = len - CTU_KEEP_TAIL;
        while (from < len && t[from - 1] != '\n') from++;
        memmove(t, t + from, len - from);
        len -= from;
        *cut = 1;
    }
    t[len] = 0;
    return t;
}

void ctune_quiet_close(void)
{
    pthread_mutex_lock(&qmu);
    if (q_w) { mce_close(q_w); q_w = NULL; }
    q_last_ms = 0;
    q_lost = 0;
    q_cause = 0;
    snprintf(q_why, sizeof q_why, "unknown: the machine-check watch is not open");
    pthread_mutex_unlock(&qmu);
}

int ctune_quiet_open(void)
{
    const char *root = ct_root(), *hook = NULL, *kept = NULL;
    char mw[200] = "", kw[200] = "", *old = NULL, *text;
    int rc = -1, marker = test_marker(), cut = 0;
    mce_event *ev;
    int n, i;
    ctune_quiet_close();
    pthread_mutex_lock(&qmu);
    if (marker) {
        hook = testing_on() && root && root[0] == '/' ? getenv("SRS_TEST_CPUTUNE_KMSG") : NULL;
        kept = hook ? getenv("SRS_TEST_CPUTUNE_KMSG_KEPT") : NULL;
        if (!hook || !*hook) {   /* a test: only the made-up log, never the real /dev/kmsg */
            snprintf(q_why, sizeof q_why, "unknown: machine-check errors cannot be watched here (test mode: no made-up kernel log)");
            goto out;
        }
        if (getenv("SRS_TEST_CYCLER_KMSG")) old = strdup(getenv("SRS_TEST_CYCLER_KMSG"));
        setenv("SRS_TEST_CYCLER_KMSG", hook, 1);   /* mce_open's own seam, only around its call */
        q_w = mce_open(mw, sizeof mw);
        if (old) { setenv("SRS_TEST_CYCLER_KMSG", old, 1); free(old); } else unsetenv("SRS_TEST_CYCLER_KMSG");
    } else {
        if (srs_runenv_get()->sandbox) { snprintf(q_why, sizeof q_why, "unknown: machine-check errors cannot be watched here (SRS runs inside a sandbox)"); goto out; }
        q_w = mce_open(mw, sizeof mw);
        kept = "/dev/kmsg";
    }
    if (!q_w) {
        snprintf(q_why, sizeof q_why, "unknown: machine-check errors cannot be watched here (kernel log not readable%s%s)", mw[0] ? ": " : "", mw);
        goto out;
    }
    q_why[0] = 0;
    if (kept && *kept) {   /* the kept log, once: a machine check just before the window or command started gates the first write too */
        if (!(text = kept_text(kept, kw, sizeof kw, &cut))) {
            mce_close(q_w);
            q_w = NULL;
            snprintf(q_why, sizeof q_why, "unknown: machine-check errors before now cannot be checked (%s)", kw);
            goto out;
        }
        if ((ev = calloc(CTU_KEPT_EVENTS, sizeof *ev))) {
            long long now = now_ms(), clk = log_clock_us(root);
            n = mce_parse_text(text, ev, CTU_KEPT_EVENTS);
            if (n >= CTU_KEPT_EVENTS) {   /* the parser keeps the FIRST events: the newest may be missing, so SRS cannot tell how long ago the last one was */
                q_last_ms = now;
                q_cause = 2;
            } else if (n > 0) {
                long long best = 0;
                int untimed = 0;
                for (i = 0; i < n; i++) { if (ev[i].t_us <= 0) untimed = 1; else if (ev[i].t_us > best) best = ev[i].t_us; }
                if (untimed || clk < 0) q_last_ms = now;   /* a line whose age cannot be computed waits the full time */
                else if (best > 0) {
                    long long age_ms = clk > best ? (clk - best) / 1000 : 0;
                    if (!testing_on()) age_ms = age_ms > CTU_SLACK_MS ? age_ms - CTU_SLACK_MS : 0;
                    q_last_ms = now - age_ms;
                }
            }
            free(ev);
        } else { mce_close(q_w); q_w = NULL; snprintf(q_why, sizeof q_why, "unknown: out of memory"); free(text); goto out; }
        free(text);
    }
    rc = 0;
out:
    pthread_mutex_unlock(&qmu);
    return rc;
}

int ctune_quiet_left(void)
{
    mce_event ev[32];
    long long now = now_ms(), left;
    int n, r, lost;
    pthread_mutex_lock(&qmu);
    if (!q_w) { r = -1; goto out; }
    n = mce_poll(q_w, ev, 32);      /* reads what the kernel wrote since the last call ... */
    n += mce_flush(q_w, ev, 32);    /* ... and ends the block being read, so a report is seen at once */
    if (n > 0) { q_last_ms = now; q_cause = 0; }
    lost = mce_lost(q_w);
    if (lost > q_lost) { q_lost = lost; q_last_ms = now; q_cause = 1; }   /* a NEW overrun: a line may have been missed. The old count never restarts the wait */
    left = q_last_ms ? quiet_wait_ms() - (now - q_last_ms) : 0;
    if (left <= 0) { q_why[0] = 0; r = 0; }
    else {
        r = (int)((left + 999) / 1000);
        if (q_cause == 1) snprintf(q_why, sizeof q_why, "the kernel log overran (%d time%s): lines were lost, so a machine-check error may have been missed. SRS waits %d s before a CPU write", q_lost, q_lost == 1 ? "" : "s", quiet_wait_ms() / 1000);
        else if (q_cause == 2) snprintf(q_why, sizeof q_why, "the kernel log kept from before holds more machine-check reports than SRS can read here, so SRS cannot tell how long ago the last one was and waits %d s before a CPU write", quiet_wait_ms() / 1000);
        else snprintf(q_why, sizeof q_why, "a machine-check error was reported %lld s ago: SRS waits %d s after the last one before a CPU write", (now - q_last_ms) / 1000, quiet_wait_ms() / 1000);
    }
out:
    pthread_mutex_unlock(&qmu);
    return r;
}

const char *ctune_quiet_why(void)
{
    static __thread char b[300];
    pthread_mutex_lock(&qmu);
    cpy(b, sizeof b, q_why);
    pthread_mutex_unlock(&qmu);
    return b;
}

double ctune_real_mhz(int kernel_mhz) { return (double)kernel_mhz * cpu_clock_ratio(); }

/* ------------------------------------------------------------------ the live note */
const char *ctune_live_note(void)
{
    static __thread char note[500];
    ctune_svc *v = calloc(1, sizeof *v);
    size_t l;
    int i, k = 0, rc;
    note[0] = 0;
    if (!v) { cpy(note, sizeof note, "CPU settings: unknown (SRS ran out of memory while asking the service)"); return note; }
    rc = ctune_status_d(v);
    if (rc) {   /* no service set up (or a test that sends nothing, or a 3.2 service that cannot change anything): nothing can be live. Anything else cannot be told */
        if (v->state != GSD_ABSENT && v->state != GSD_UNCHECKED && v->state != GSD_OLD)
            snprintf(note, sizeof note, "CPU settings: unknown (SRS could not read the service: %s)", v->msg[0] ? v->msg : "no answer");
    } else if (v->live_have == -1) snprintf(note, sizeof note, "CPU settings: unknown (SRS could not read the service: %s)", v->live_why);
    else if (v->live_have == -2)
        snprintf(note, sizeof note, "CPU settings: unknown (the last CPU session's values are not confirmed back: %s. If the CO values are not your BIOS values, restart the PC)", v->live_why);
    else if (v->live_have == 1) {
        l = (size_t)snprintf(note, sizeof note, "live CPU settings in effect: ");
#define NT(...) do { l += (size_t)snprintf(note + l, l < sizeof note ? sizeof note - l : 0, __VA_ARGS__); k++; } while (0)
        for (i = 0; i < v->live.n && i < CT_MAX_CORES; i++) if (v->live.co[i] != CS_CO_NONE) NT("%score %d CO %d", k ? ", " : "", i, v->live.co[i]);
        if (v->live.boost >= 0) NT("%sboost %s", k ? ", " : "", v->live.boost ? "on" : "off");
        if (v->live.epp[0]) NT("%sEPP %s", k ? ", " : "", v->live.epp);
        for (i = 0; i < v->live.n && i < CT_MAX_CORES; i++) if (v->live.max_mhz[i] >= 0) NT("%score %d max %d MHz", k ? ", " : "", i, v->live.max_mhz[i]);
        for (i = 0; i < CS_LIM_N; i++) if (v->live.lim[i] >= 0) NT("%s%s %d %s", k ? ", " : "", ctune_lim_name(i), v->live.lim[i], ctune_lim_unit(i));
#undef NT
        if (!k) note[0] = 0;
    }
    free(v);
    return note;
}

/* ------------------------------------------------------------------ the live-session lock and the load gate */
static pthread_mutex_t wmu = PTHREAD_MUTEX_INITIALIZER;
static int w_fd = -1;

int ctune_write_lock(char *why, size_t n)
{
    int fd, e;
    pthread_mutex_lock(&wmu);
    if (w_fd >= 0) {   /* this process already holds one live session: a second window or command of the same process fails like another process's */
        pthread_mutex_unlock(&wmu);
        if (n) snprintf(why, n, "another SRS window or command holds a live CPU session");
        return -1;
    }
    fd = rr_lock_take("cpu-write.lock");
    e = errno;
    if (fd >= 0) w_fd = fd;
    pthread_mutex_unlock(&wmu);
    if (fd >= 0) { if (n) why[0] = 0; return 0; }
    if (n) {
        if (e == EWOULDBLOCK || e == EAGAIN) snprintf(why, n, "another SRS window or command holds a live CPU session");
        else snprintf(why, n, "the live CPU session's lock could not be taken (%s)", strerror(e));
    }
    return -1;
}

void ctune_write_unlock(void)
{
    pthread_mutex_lock(&wmu);
    if (w_fd >= 0) { close(w_fd); w_fd = -1; }
    pthread_mutex_unlock(&wmu);
}

int ctune_write_blocked(char *why, size_t n) { return lg_blocked(LG_CPU_WRITE, why, n); }
int ctune_write_ask(char *why, size_t n) { return lg_ask(LG_CPU_WRITE, why, n); }

/* ------------------------------------------------------------------ chain D (Task 10): what the command line reads (read only) */
int ctune_read_now(ctune_values *v, cpw_ps_state *ps, char *why, size_t n)
{
    const char *root = ct_root();
    cs_read *co;
    cpw_ps_state *f;
    int i, bad = 0;
    char note[300] = "";
    ctune_values_clear(v);
    if (n) why[0] = 0;
    if (!root || srs_runenv_get()->sandbox) {
        if (n) snprintf(why, n, "the CPU settings cannot be read here (%s)", root ? "SRS runs inside a sandbox" : "a test with no made-up root");
        return -1;
    }
    co = calloc(1, sizeof *co);
    f = ps ? ps : malloc(sizeof *f);
    if (!co || !f) { free(co); if (!ps) free(f); if (n) snprintf(why, n, "out of memory"); return -1; }
    gtune_cpu_co(co);
    if (co->state == COS_OK) {
        for (i = 0; i < co->n && i < CT_MAX_CORES; i++)
            if (co->core[i] >= 0 && co->core[i] < CT_MAX_CORES) { v->co[co->core[i]] = co->co[i]; v->n++; }
        for (i = 0; i < co->n && i < CT_MAX_CORES; i++) v->core[i] = co->core[i];
    } else { bad = 1; snprintf(note, sizeof note, "CO not read%s%s", co->why[0] ? ": " : "", co->why); }
    memset(f, 0, sizeof *f);
    if (cpw_ps_read(root, f) >= 0 && f->usable) {
        v->boost = f->boost;
        cpy(v->epp, sizeof v->epp, f->epp_mixed ? "" : f->epp);
        for (i = 0; i < f->n && i < CT_MAX_CORES; i++)
            if (f->core[i] >= 0 && f->core[i] < CT_MAX_CORES && f->max_khz[i] > 0) v->max_mhz[f->core[i]] = (int)((f->max_khz[i] + 500) / 1000);
        if (v->n < f->n) v->n = f->n;
    } else {
        bad = 1;
        snprintf(note + strlen(note), sizeof note - strlen(note), "%sboost, EPP and highest clocks not read%s%s", note[0] ? "; " : "", f->why[0] ? ": " : "", f->why);
    }
    if (n) cpy(why, n, note);
    free(co);
    if (!ps) free(f);
    return bad;
}

int ctune_cpu_id(char *model, size_t mn, int *codename, int *ncores)
{
    const char *root = ct_root();
    char path[PATH_MAX], t[8192], *m, *e;
    cs_read *co;
    FILE *fp;
    size_t r;
    if (mn) model[0] = 0;
    *codename = -1;
    *ncores = 0;
    if (!root) return -1;
    snprintf(path, sizeof path, "%s/proc/cpuinfo", root);
    if (!(fp = fopen(path, "r"))) return -1;
    r = fread(t, 1, sizeof t - 1, fp);
    fclose(fp);
    t[r] = 0;
    if (!(m = strstr(t, "model name")) || !(m = strchr(m, ':'))) return -1;
    for (m++; *m == ' ' || *m == '\t'; m++) ;
    if ((e = strchr(m, '\n'))) *e = 0;
    if (!*m) return -1;
    cpy(model, mn, m);
    if ((co = calloc(1, sizeof *co))) {
        gtune_cpu_co(co);
        if (co->state == COS_OK) { *codename = co->codename; *ncores = co->n; }
        free(co);
    }
    return *codename >= 0 && *ncores > 0 ? 0 : -1;
}

/* the programs the user already answered for (", "-separated names): whole names compared exactly, never a part of one ("tuned" is not "tuned-ppd"). A name that starts with
   "unknown" (the scan could not look) is never covered: it is asked again. 1 = every running name was answered for */
int ctune_names_covered(const char *running, const char *answered)
{
    char t[600], a[600], *tok, *save, *x, *save2;
    if (!running || !*running || !strncmp(running, "unknown", 7)) return 0;
    snprintf(t, sizeof t, "%s", running);
    for (tok = strtok_r(t, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        int found = 0;
        while (*tok == ' ') tok++;
        if (!*tok) continue;
        if (!strncmp(tok, "unknown", 7)) return 0;
        snprintf(a, sizeof a, "%s", answered ? answered : "");
        for (x = strtok_r(a, ",", &save2); x; x = strtok_r(NULL, ",", &save2)) {
            while (*x == ' ') x++;
            if (!strcmp(x, tok)) { found = 1; break; }
        }
        if (!found) return 0;
    }
    return 1;
}
void ctune_names_add(char *answered, size_t n, const char *names)
{
    if (!names || !*names || !strncmp(names, "unknown", 7)) return;   /* an unknown scan answer is never remembered */
    if (strlen(answered) + strlen(names) + 3 >= n) return;
    snprintf(answered + strlen(answered), n - strlen(answered), "%s%s", answered[0] ? ", " : "", names);
}

/* ====================================================================================================================================
 * chain D (Task 12): the PBO limits - PPT (W), TDC and EDC (A), Tctl (C). Appended; everything below is D's. See cpu_tune.h.
 * The waits come from the service's own constants (headers only: nothing of the service is linked in here). The headers are included here,
 * at the start of D's block, and not in A's include block at the top: A's lines are A's.
 * ==================================================================================================================================== */
#include "burnerd_cpu.h"   /* BCP_TOOL_WAIT_MS, BCP_RETURN_MAX_MS, BCP_RETURN_LOCK_MS */
#include "cpw_limits.h"    /* CPW_PM_READ_WAIT_MS (CS_TRIES from cpu_smu.h) */
#include "cpu_mon.h"       /* chain C's user-side PM read: cpm_sample_read */
#include <math.h>

static const char *const ctd_lkey[CS_LIM_N] = { "ppt", "tdc", "edc", "tctl" };
static const char *const ctd_lreq[CS_LIM_N] = { "ppt_w", "tdc_a", "edc_a", "tctl_c" };
static const char *const ctd_lname[CS_LIM_N] = { "PPT", "TDC", "EDC", "Tctl" };
static const char *const ctd_lunit[CS_LIM_N] = { "W", "A", "A", "C" };
static const int ctd_lmax_req[CS_LIM_N] = { 5000, 2000, 2000, 115 };   /* the protocol's ranges (docs/CLI-REFERENCE.md cpu_limits_set) */
static const int ctd_lmin_req[CS_LIM_N] = { 1, 1, 1, 30 };

/* one read of the four limits in srs-burnerd at its worst: two agreeing reads, up to CS_TRIES + 1 table reads, each waiting at most
   CPW_PM_READ_WAIT_MS for the once-a-second limiter (4 x 2.5 s = 10 s; about 2 s on a real PC) */
#define CTU_LIM_READ_MS ((CS_TRIES + 1) * CPW_PM_READ_WAIT_MS)
#define CTU_LIM_SET_BASE_MS 15000    /* the request itself: its checks, the record synced, the answer */
#define CTU_LIM_RET_MS (BCP_RETURN_MAX_MS + BCP_RETURN_LOCK_MS + (1 + CS_LIM_N) * CTU_LIM_READ_MS)
    /* the limits' return at its worst: a later try may begin up to BCP_RETURN_MAX_MS in, the locks wait BCP_RETURN_LOCK_MS in all, then one read
       of the four and a write + read of each of the four (6 s + 3 s + 5 x 10 s = 59 s) */

const char *ctune_lim_name(int i) { return i >= 0 && i < CS_LIM_N ? ctd_lname[i] : ""; }
const char *ctune_lim_unit(int i) { return i >= 0 && i < CS_LIM_N ? ctd_lunit[i] : ""; }
const char *ctune_lim_key(int i) { return i >= 0 && i < CS_LIM_N ? ctd_lkey[i] : ""; }
int ctune_lim_range(int i, int *lo, int *hi)
{
    if (i < 0 || i >= CS_LIM_N) return -1;
    if (lo) *lo = ctd_lmin_req[i];
    if (hi) *hi = ctd_lmax_req[i];
    return 0;
}

/* (test mode only) SRS_TEST_CPUTUNE_WAIT_PCT=1..100 shortens D's limit waits by that share, so a test can show which wait a slow answer needs */
static int ctd_wait_scaled(int ms)
{
    const char *e = testing_on() ? getenv("SRS_TEST_CPUTUNE_WAIT_PCT") : NULL;
    int pct = e ? atoi(e) : 100;
    if (pct < 1 || pct > 100) pct = 100;
    return (int)((long long)ms * pct / 100);
}

int ctune_set_wait_ms(int nlim)
{
    if (nlim < 1) nlim = 1;
    if (nlim > CS_LIM_N) nlim = CS_LIM_N;
    /* the request itself (1: 30 s, 4: 75 s), plus (fix round 1, I-1) the return the service runs INSIDE a safety-stop answer before it answers
       (bcp_return_now: A's end of the CO and clocks, CTU_WAIT_END_MS, and the limits' return, CTU_LIM_RET_MS): 1 limit 119 s, 4 limits 164 s */
    return ctd_wait_scaled(CTU_LIM_SET_BASE_MS + nlim * (BCP_TOOL_WAIT_MS + CTU_LIM_READ_MS) + CTU_WAIT_END_MS + CTU_LIM_RET_MS);
}

int ctune_return_wait_ms(const ctune_session *s)
{
    /* A's end wait covers the CO and the clocks; a session that sent a limit may write all four back (any that reads differently from its start) */
    if (!(s && s->dinit && s->lim_touched)) return CTU_WAIT_END_MS;   /* A's own wait, as it is */
    return ctd_wait_scaled(CTU_WAIT_END_MS + CTU_LIM_RET_MS);   /* 89 s */
}

/* (fix round 1, I-3) the begin's accept_current_limits and (final review M-3) accept_current_boost: set by ctune_begin_accept_all for the one begin it makes (per thread) */
static __thread int ctd_accept_lim, ctd_accept_boost;
int ctd_begin_extra(char *b, size_t n)
{
    int l = 0, r;
    if (!n) return 0;
    if (ctd_accept_lim) {
        r = snprintf(b + l, n - (size_t)l, ",\"accept_current_limits\":true");
        if (r < 0 || (size_t)r >= n - (size_t)l) return 0;
        l += r;
    }
    if (ctd_accept_boost) {
        r = snprintf(b + l, n - (size_t)l, ",\"accept_current_boost\":true");
        if (r < 0 || (size_t)r >= n - (size_t)l) return 0;
        l += r;
    }
    return l;
}
int ctune_begin_accept_all(ctune_session *s, const char *answered, int co_floor, int accept_current, int accept_limits, int accept_boost)
{
    int rc;
    ctd_accept_lim = accept_limits ? 1 : 0;
    ctd_accept_boost = accept_boost ? 1 : 0;
    rc = ctune_begin_accept(s, answered, co_floor, accept_current);
    ctd_accept_lim = ctd_accept_boost = 0;
    return rc;
}
int ctune_begin_accept_lim(ctune_session *s, const char *answered, int co_floor, int accept_current, int accept_limits)
{
    return ctune_begin_accept_all(s, answered, co_floor, accept_current, accept_limits, 0);
}

/* (fix round 1, I-5) the service's whole last cpu_limits_set answer (never cut): one copy for the process, under a lock */
static pthread_mutex_t ctd_ans_mu = PTHREAD_MUTEX_INITIALIZER;
static char *ctd_ans;
static void ctd_ans_keep(const char *line)
{
    char *c = line ? strdup(line) : NULL;
    if (c) c[strcspn(c, "\r\n")] = 0;
    pthread_mutex_lock(&ctd_ans_mu);
    free(ctd_ans);
    ctd_ans = c;
    pthread_mutex_unlock(&ctd_ans_mu);
}
char *ctune_lim_answer_dup(void)
{
    char *c;
    pthread_mutex_lock(&ctd_ans_mu);
    c = ctd_ans ? strdup(ctd_ans) : NULL;
    pthread_mutex_unlock(&ctd_ans_mu);
    return c;
}

static void ctd_lim_clear(ctune_session *s)
{
    int i;
    s->lim_ok = 0;
    s->lim_ask = 0;
    s->lim_code[0] = s->lim_why[0] = s->tjmax_source[0] = 0;
    s->lim_ro = 0;
    s->tjmax = -1;
    s->lim_touched = 0;
    s->lim_applied_have = 0;
    s->lim_differs_n = 0;
    for (i = 0; i < CS_LIM_N; i++) {
        s->v_start.lim[i] = s->v_cur.lim[i] = -1;
        s->lim_max[i] = s->lim_floor[i] = -1;
        s->lim_applied[i] = -1;
    }
}

/* {"ppt":N,"tdc":N,"edc":N,"tctl":N} -> v (each -1 when not a number); 1 = all four were numbers */
static int ctd_lim_obj(const char *o, int v[CS_LIM_N])
{
    int i, all = 1;
    for (i = 0; i < CS_LIM_N; i++) if (!is_obj(o) || !num(o, ctd_lkey[i], &v[i])) { v[i] = -1; all = 0; }
    return all;
}

/* the begin answer's "limits" block (A's begin_once -> ctd_begin_take). A block that cannot be read is never a part of the session */
static void ctd_lim_take(ctune_session *s, const char *res)
{
    const char *L = tj_key(res, "limits"), *ro, *e;
    char code[48] = "";
    int i, ok = 1;
    ctd_lim_clear(s);
    tj_text(tj_key(res, "limits_why"), s->lim_why, sizeof s->lim_why);
    tj_text(tj_key(res, "limits_code"), code, sizeof code);
    if (!L) {   /* the key itself is missing: a service from before the limits step (a 1.9 build before Task 11, or older) */
        cpy(s->lim_code, sizeof s->lim_code, "old-service");
        cpy(s->lim_why, sizeof s->lim_why, "the SRS service running is an older build without the PBO limits: update SRS and restart its GPU service (srs-burnerd)");
        return;
    }
    if (present(res, "limits") && is_obj(L)) {
        int st[CS_LIM_N], mx[CS_LIM_N], fl[CS_LIM_N];
        ok = ctd_lim_obj(L, st) && ctd_lim_obj(tj_key(L, "max"), mx) && ctd_lim_obj(tj_key(L, "floor"), fl);
        for (i = 0; ok && i < CS_LIM_N; i++) if (st[i] < 1 || fl[i] < 1 || mx[i] < 1) ok = 0;
        ro = tj_key(L, "read_only");
        if (ok && ro && !is_arr(ro) && strncmp(tj_ws(ro), "null", 4)) ok = 0;
        for (i = 0; ok && is_arr(ro) && (e = tj_at(ro, i)); i++) {   /* a word this client does not know: fail closed (not a part of the session) */
            char w[16] = "";
            int k;
            tj_text(e, w, sizeof w);
            for (k = 0; k < CS_LIM_N && strcmp(w, ctd_lkey[k]); k++) ;
            if (k == CS_LIM_N) ok = 0; else s->lim_ro |= 1u << k;
        }
        if (!ok) {
            ctd_lim_clear(s);
            cpy(s->lim_code, sizeof s->lim_code, "unreadable");
            cpy(s->lim_why, sizeof s->lim_why, "the service's limits block of the begin answer could not be read, so PPT, TDC, EDC and Tctl are not changed in this session");
            return;
        }
        for (i = 0; i < CS_LIM_N; i++) { s->v_start.lim[i] = st[i]; s->lim_max[i] = mx[i]; s->lim_floor[i] = fl[i]; }
        if (!num(L, "tjmax", &s->tjmax) || s->tjmax < 1) s->tjmax = -1;   /* never read on this CPU (R-10): null */
        tj_text(tj_key(L, "tjmax_source"), s->tjmax_source, sizeof s->tjmax_source);
        s->lim_why[0] = 0;
        s->lim_ok = 1;
        return;
    }
    /* "limits": null - only the exact words below are taken; anything else (or nothing) is "unknown", never a question */
    if (!strcmp(code, "cpu-limits-not-reset")) { cpy(s->lim_code, sizeof s->lim_code, code); s->lim_ask = 1; }
    else if (!strcmp(code, "limits-read-only") || !strcmp(code, "limits-unreadable") || !strcmp(code, "state-unwritable")) cpy(s->lim_code, sizeof s->lim_code, code);
    else cpy(s->lim_code, sizeof s->lim_code, "unknown");
    if (!s->lim_why[0]) cpy(s->lim_why, sizeof s->lim_why, "this session has no limits part (the service did not say why)");
}

/* ---- status */
static void ctd_lim_svc_clear(ctune_svc *v)
{
    int i;
    v->have_lim = 0;
    v->prev_lim_touched = 0;
    v->tjmax_source[0] = 0;
    for (i = 0; i < CS_LIM_N; i++) v->lim_max[i] = v->lim_floor[i] = v->lim_start[i] = v->lim_cur[i] = -1;
}

static void ctd_lim_status(ctune_svc *v, const char *lim)
{
    int i, st[CS_LIM_N], cu[CS_LIM_N];
    ctd_lim_obj(tj_key(lim, "max"), v->lim_max);     /* Tctl's null (no line: only lower than its start value) stays -1 */
    ctd_lim_obj(tj_key(lim, "floor"), v->lim_floor);
    tj_text(tj_key(lim, "tjmax_source"), v->tjmax_source, sizeof v->tjmax_source);
    if (ctd_lim_obj(tj_key(lim, "start"), st) && ctd_lim_obj(tj_key(lim, "cur"), cu))
        for (i = 0; i < CS_LIM_N; i++) {
            v->lim_start[i] = st[i];
            v->lim_cur[i] = cu[i];
            if (st[i] != cu[i]) v->live.lim[i] = cu[i];   /* the live note: a limit the session changed */
        }
}

static void ctd_lim_earlier(ctune_svc *v, const char *lim)
{
    int cu[CS_LIM_N], i;
    if (!is_obj(lim)) return;
    v->prev_lim_touched = flag(lim, "touched");
    if (ctd_lim_obj(tj_key(lim, "cur"), cu)) for (i = 0; i < CS_LIM_N; i++) v->prev_set.lim[i] = cu[i];
}

/* 1 = the service's capabilities name cpu-limits-tune-v1; 0 = they do not; -1 = the status could not be read */
static int ctd_lim_cap(void)
{
    char *line = NULL, code[48] = "", msg[300] = "";
    int ok = 0, r;
    if (ct_call(status_req, CTU_WAIT_STATUS_MS, &line, code, sizeof code, msg, sizeof msg) || !answer_ok(line, &ok) || !ok) { free(line); return -1; }
    r = tj_has(tj_key(tj_key(line, "result"), "capabilities"), "cpu-limits-tune-v1") ? 1 : 0;
    free(line);
    return r;
}

/* "PPT 120 W, TDC 80 A" of the items asked (lim[i] >= 0), or of all four when all = 1 */
void ctune_lim_text(char *b, size_t n, const int lim[CS_LIM_N], int all)
{
    int i;
    size_t l = 0;
    if (n) b[0] = 0;
    for (i = 0; i < CS_LIM_N; i++) {
        if (!all && lim[i] < 0) continue;
        if (lim[i] < 0) l += (size_t)snprintf(b + l, l < n ? n - l : 0, "%s%s not read", l ? ", " : "", ctd_lname[i]);
        else l += (size_t)snprintf(b + l, l < n ? n - l : 0, "%s%s %d %s", l ? ", " : "", ctd_lname[i], lim[i], ctd_lunit[i]);
    }
}

int ctune_lim_raised(char *b, size_t n, const int lim[CS_LIM_N], const int start[CS_LIM_N])
{
    int i, k = 0;
    size_t l = 0;
    if (n) b[0] = 0;
    for (i = 0; i < CS_LIM_N; i++) {
        if (i == CS_LIM_TCTL || lim[i] < 0 || (start[i] >= 0 && lim[i] <= start[i])) continue;
        if (start[i] < 0) l += (size_t)snprintf(b + l, l < n ? n - l : 0, "%s%s to %d %s (its start value is not known)", l ? ", " : "", ctd_lname[i], lim[i], ctd_lunit[i]);
        else l += (size_t)snprintf(b + l, l < n ? n - l : 0, "%s%s from %d %s (its start value) to %d %s", l ? ", " : "", ctd_lname[i], start[i], ctd_lunit[i], lim[i], ctd_lunit[i]);
        k++;
    }
    return k;
}

/* ---- cpu_limits_set */
int ctune_limits_set(ctune_session *s, const int lim[CS_LIM_N], int ignore_smu_tool, ctune_values *rb)
{
    char req[300], *line = NULL, c[48] = "", err[300] = "", asked[160];
    const char *res, *ap, *df, *e;
    int rc, ok = 0, i, n = 0, bad = 0, got[CS_LIM_N];
    size_t l;
    ctd_ans_keep(NULL);   /* (final review I-1) a failed call must never show an older step's raw answer */
    if (rb) ctune_values_clear(rb);
    clear_report(s);
    s->applied[0] = 0;
    s->lim_applied_have = 0;
    s->lim_differs_n = 0;
    if (!s->open) {
        cpy(s->code, sizeof s->code, "no-session");
        cpy(s->msg, sizeof s->msg, "no CPU session is open here: nothing was sent");
        return CTUNE_NOT_SENT;
    }
    for (i = 0; i < CS_LIM_N; i++) {
        if (lim[i] < 0) continue;
        n++;
        if (lim[i] < ctd_lmin_req[i] || lim[i] > ctd_lmax_req[i]) bad = 1;
    }
    if (!n || bad) {
        cpy(s->code, sizeof s->code, "bad-request");
        cpy(s->msg, sizeof s->msg, "PPT 1 to 5000 W, TDC and EDC 1 to 2000 A, Tctl 30 to 115 C (at least one of them): nothing was sent");
        return CTUNE_REFUSED;
    }
    if (!s->dinit || !s->lim_ok) {   /* no limits part in this session: never sent (decision 3) */
        cpy(s->code, sizeof s->code, s->dinit && s->lim_code[0] ? s->lim_code : "limits-unavailable");
        snprintf(s->msg, sizeof s->msg, "limits are not available in this session: %s. Nothing was sent", s->dinit && s->lim_why[0] ? s->lim_why : "the session has no limits part");
        return CTUNE_REFUSED;
    }
    if (s->lim_cap == 0) { int k = ctd_lim_cap(); s->lim_cap = k == 1 ? 1 : k == 0 ? -1 : 0; }   /* the word, not the minor (the minor stays 9) */
    if (s->lim_cap <= 0) {
        cpy(s->code, sizeof s->code, s->lim_cap < 0 ? "old-service" : "no-answer");
        cpy(s->msg, sizeof s->msg, s->lim_cap < 0 ? "the SRS service running is an older build without the PBO limits (no cpu-limits-tune-v1): update SRS and restart its GPU service "
                                                    "(srs-burnerd). Nothing was sent"
                                                  : "SRS could not read the service's status to check that it knows the PBO limits. Nothing was sent");
        return s->lim_cap < 0 ? CTUNE_REFUSED : CTUNE_NOT_SENT;
    }
    l = (size_t)snprintf(req, sizeof req, "{\"method\":\"cpu_limits_set\",\"session\":\"%s\"", s->token);
    for (i = 0; i < CS_LIM_N; i++) if (lim[i] >= 0) l += (size_t)snprintf(req + l, sizeof req - l, ",\"%s\":%d", ctd_lreq[i], lim[i]);
    if (ignore_smu_tool) l += (size_t)snprintf(req + l, sizeof req - l, ",\"ignore_smu_tool\":true");
    snprintf(req + l, sizeof req - l, "}\n");
    ctune_lim_text(asked, sizeof asked, lim, 0);
    s->lim_touched = 1;   /* from here on the service may have written a limit: the end waits for the limits' return */
    if ((rc = ct_call(req, ctune_set_wait_ms(n), &line, s->code, sizeof s->code, s->msg, sizeof s->msg))) return rc;
    ctd_ans_keep(line);   /* (I-5) the whole answer, as it came */
    if (!answer_ok(line, &ok)) {
        unreadable(s->code, sizeof s->code, s->msg, sizeof s->msg, "a limit change");
        free(line);
        return CTUNE_UNKNOWN;
    }
    if (ok) {
        res = tj_key(line, "result");
        bad = !ctd_lim_obj(tj_key(res, "limits"), got);
        for (i = 0; !bad && i < CS_LIM_N; i++) if (got[i] < 1 || (lim[i] >= 0 && got[i] != lim[i])) bad = 1;   /* defence in depth: the read-back says what was asked */
        if (bad) {
            unreadable(s->code, sizeof s->code, s->msg, sizeof s->msg, "a limit change");
            free(line);
            return CTUNE_UNKNOWN;   /* the session is held: end it */
        }
        if (rb) for (i = 0; i < CS_LIM_N; i++) rb->lim[i] = got[i];
        for (i = 0; i < CS_LIM_N; i++) if (lim[i] >= 0 || s->v_cur.lim[i] >= 0) s->v_cur.lim[i] = got[i];   /* cur: only the limits SRS set */
        cpy(s->applied, sizeof s->applied, asked);
        s->ok_ms = now_ms();
        s->hb_fail = 0;
        free(line);
        return CTUNE_OK;
    }
    take_error(s, line);
    tj_text(tj_key(line, "code"), c, sizeof c);
    tj_text(tj_key(line, "error"), err, sizeof err);
    if (strstr(err, "unknown method") || !strcmp(c, "not-yet")) {   /* an older service after all: it wrote nothing */
        s->lim_cap = -1;
        cpy(s->code, sizeof s->code, "old-service");
        cpy(s->msg, sizeof s->msg, "the SRS service running is an older build without the PBO limits: update SRS and restart its GPU service (srs-burnerd). Nothing was written");
        free(line);
        return CTUNE_REFUSED;
    }
    if (!strcmp(c, "readback-mismatch") || !strcmp(c, "write-failed") || present(line, "returned")) {   /* a safety stop: the session ended */
        s->returned = flag(line, "returned");
        cpy(s->reason, sizeof s->reason, s->msg);
        take_return_extras(s, line);
        df = tj_key(line, "differs");
        for (i = 0; is_arr(df) && i < CS_LIM_N && (e = tj_at(df, i)); i++) {
            tj_text(tj_key(e, "what"), s->lim_differs_what[i], sizeof s->lim_differs_what[i]);
            if (!num(e, "want", &s->lim_differs_want[i])) s->lim_differs_want[i] = -1;
            if (!num(e, "got", &s->lim_differs_got[i])) s->lim_differs_got[i] = -1;   /* null: not read */
            s->lim_differs_n = i + 1;
        }
        s->open = 0;
        free(line);
        if (!s->returned) {
            char keep[700];
            cpy(keep, sizeof keep, s->msg);
            rc = ctune_return_check(s);
            if (rc == CTUNE_CHECK_UNREAD) cpy(s->msg, sizeof s->msg, keep);
            else if (rc == CTUNE_CHECK_HELD) return CTUNE_UNKNOWN;
        }
        return CTUNE_STOPPED;
    }
    ap = tj_key(line, "applied");
    if (is_obj(ap) && ctd_lim_obj(ap, s->lim_applied)) {   /* refused after part of this request was written: say what WAS applied */
        int done[CS_LIM_N];
        char t[160];
        for (i = 0; i < CS_LIM_N; i++) {   /* (fix round 1, M5) only THIS request's limits that were written (asked, and moved to the asked value) */
            int before = s->v_cur.lim[i] >= 0 ? s->v_cur.lim[i] : s->v_start.lim[i];
            done[i] = lim[i] >= 0 && s->lim_applied[i] == lim[i] && before != lim[i] ? lim[i] : -1;
            if (done[i] >= 0 || s->v_cur.lim[i] >= 0) s->v_cur.lim[i] = s->lim_applied[i];
        }
        s->lim_applied_have = 1;
        ctune_lim_text(t, sizeof t, done, 0);
        cpy(s->applied, sizeof s->applied, t);
    }
    free(line);
    if (!strcmp(c, "cpu-session-returning")) { s->returning = 1; return CTUNE_REFUSED; }
    if (!strcmp(c, "no-session") || !strcmp(c, "not-yours")) {
        s->open = 0;
        if (ctune_return_check(s) == CTUNE_CHECK_HELD) return CTUNE_UNKNOWN;
        return CTUNE_LOST;
    }
    /* the refusals D's dispatch gives only after the service's own session check: they say the session lives */
    if (!strcmp(c, "outside-limits") || !strcmp(c, "limits-read-only") || !strcmp(c, "limits-unreadable") || !strcmp(c, "cpu-limits-not-reset") ||
        !strcmp(c, "smu-tool-new") || !strcmp(c, "smu-tool-running") || !strcmp(c, "smu-tool-locked") || !strcmp(c, "state-unwritable") || !strcmp(c, "busy"))
        s->ok_ms = now_ms();
    if (!strcmp(c, "smu-tool-running") || !strcmp(c, "smu-tool-new")) s->ask = CTUNE_ASK_SMU_TOOL;   /* M13: asked again before every limit change */
    if (!strcmp(c, "smu-tool-locked")) s->ask = CTUNE_ASK_RETRY;
    return CTUNE_REFUSED;
}

/* ---- the user's own read of the PM table (chain C's reader), for status, drift and the read after the end */
static int ctd_pm_limits(double v[CS_LIM_N], int fresh, char *why, size_t n)
{
    static const int ids[CS_LIM_N] = { CPMF_PPT_LIMIT, CPMF_TDC_LIMIT, CPMF_EDC_LIMIT, CPMF_THM_LIMIT };
    const char *root = ct_root();
    char dir[PATH_MAX];
    const char *pd = NULL;
    cpm_sample *sm;
    double t0 = (double)now_ms() / 1000.0;
    int i, k, got = 0, fresh_ok = !fresh;
    for (i = 0; i < CS_LIM_N; i++) v[i] = -1;
    if (n) why[0] = 0;
    if (!root || srs_runenv_get()->sandbox) { snprintf(why, n, "the PM table cannot be read here (%s)", root ? "SRS runs inside a sandbox" : "a test with no made-up root"); return -1; }
    if (root[0]) { snprintf(dir, sizeof dir, "%s/sys/kernel/ryzen_smu_drv", root); pd = dir; }   /* a made-up root; else chain C's own folder */
    if (!(sm = malloc(sizeof *sm))) { snprintf(why, n, "out of memory"); return -1; }
    for (k = 0; k < 3; k++) {
        cpm_sample_read(pd, root, sm);
        if (!sm->pm_ok) { snprintf(why, n, "the PM table could not be read: %s", sm->pm_why[0] ? sm->pm_why : "no reason given"); free(sm); return -1; }
        if (!fresh || sm->pm_age_s <= 0 || (double)now_ms() / 1000.0 - sm->pm_age_s >= t0) { fresh_ok = 1; break; }
        { struct timespec ts = { 1, 50 * 1000000L }; nanosleep(&ts, NULL); }   /* the limiter's copy of an older table: wait for the next real read */
    }
    if (!fresh_ok) { snprintf(why, n, "the PM table was not read again after the change (it is read at most once a second)"); free(sm); return -1; }
    for (i = 0; i < CS_LIM_N; i++) {
        double x;
        if (cpm_get(&sm->pm, ids[i], &x) == CPM_OK) { v[i] = x; got++; }   /* out of range / not mapped / not read: never a value */
    }
    free(sm);
    if (!got) { snprintf(why, n, "the PM table has no limit SRS can read"); return -1; }
    if (got < CS_LIM_N) snprintf(why, n, "%d of the four limits could not be read from the PM table", CS_LIM_N - got);
    return got == CS_LIM_N ? 0 : 1;
}

int ctune_read_limits_f(double v[CS_LIM_N], int fresh, char *why, size_t n)
{
    char w[300] = "";
    int rc = ctd_pm_limits(v, fresh, w, sizeof w);
    if (n) cpy(why, n, w);
    return rc;
}

int ctune_read_limits(int lim[CS_LIM_N], int fresh, char *why, size_t n)
{
    double v[CS_LIM_N];
    char w[300] = "";
    int i, rc = ctd_pm_limits(v, fresh, w, sizeof w);
    for (i = 0; i < CS_LIM_N; i++) lim[i] = v[i] >= 0 ? (int)lround(v[i]) : -1;
    if (n) cpy(why, n, w);
    return rc;
}

/* ====================== chain D (Task 13): the words of an earlier boot's record (status cpu.earlier_boot). ONE rule for the window's crash banner,
 * A's earlier-boot sentence (IR-7: cor_earlier_hook, registered below) and the service's journal line (burnerd_cpu.c d_crash_items follows the same
 * rules, so Problems and errors shows the same sentence). Order: CO, limits, boost, EPP, highest clocks (the return order, M2) */
int ctune_earlier_items(const char *e, int with_co, char *b, size_t n)
{
    const char *lim, *bo;
    size_t l = 0;
    int k = 0, i, j;
    if (n) b[0] = 0;
    if (!is_obj(e)) return 0;
#define IT(...) do { if (l < n) l += (size_t)snprintf(b + l, n - l, "%s", k ? ", " : ""); if (l < n) l += (size_t)snprintf(b + l, n - l, __VA_ARGS__); k++; } while (0)
    if (with_co) {   /* every core whose value SRS had put on it differs from its start value */
        const char *st = tj_key(e, "start"), *cu = tj_key(e, "cur"), *x, *y;
        for (i = 0; is_arr(cu) && i < CT_MAX_CORES && (x = tj_at(cu, i)); i++) {
            int c, v, c2, v2, sv = INT_MIN;
            if (!num(x, "core", &c) || !num(x, "co", &v)) continue;
            for (j = 0; is_arr(st) && j < CT_MAX_CORES && (y = tj_at(st, j)); j++) if (num(y, "core", &c2) && c2 == c && num(y, "co", &v2)) { sv = v2; break; }
            if (sv != INT_MIN && sv != v) IT("core %d CO %d", c, v);
        }
    }
    lim = tj_key(e, "limits");
    if (is_obj(lim) && flag(lim, "touched")) {
        int a[CS_LIM_N], c[CS_LIM_N];
        if (ctd_lim_obj(tj_key(lim, "start"), a) && ctd_lim_obj(tj_key(lim, "cur"), c))
            for (i = 0; i < CS_LIM_N; i++) if (c[i] != a[i]) IT("%s %d %s", ctune_lim_name(i), c[i], ctune_lim_unit(i));
    }
    bo = tj_key(e, "boost");
    if (is_obj(bo)) {
        const char *t = tj_key(bo, "touched"), *bs = tj_key(bo, "start"), *bc = tj_key(bo, "cur");
        int b0 = -1, b1 = -1;
        num(bs, "boost", &b0);
        num(bc, "boost", &b1);
        if (tj_has(t, "boost") && b0 >= 0 && b1 >= 0 && b0 != b1) IT("boost %s", b1 ? "on" : "off");
        if (tj_has(t, "epp")) {
            char e0[CPW_EPP_MAX] = "", e1[CPW_EPP_MAX] = "";
            tj_text(tj_key(bs, "epp"), e0, sizeof e0);
            tj_text(tj_key(bc, "epp"), e1, sizeof e1);
            if (e1[0] && strcmp(e0, e1)) IT("EPP %s", e1);
        }
        if (tj_has(t, "max")) {   /* a boost change moves every highest clock to the new top: only a core below it is SRS's own setting */
            const char *ms = tj_key(bs, "cores"), *mc = tj_key(bc, "cores"), *x, *y;
            int top = 0, m;
            for (i = 0; is_arr(mc) && i < CT_MAX_CORES && (x = tj_at(mc, i)); i++) if (num(x, "max_mhz", &m) && m > top) top = m;
            for (i = 0; is_arr(mc) && i < CT_MAX_CORES && (x = tj_at(mc, i)); i++) {
                int c, m1, m0 = -1, c2;
                if (!num(x, "core", &c) || !num(x, "max_mhz", &m1)) continue;
                for (j = 0; is_arr(ms) && j < CT_MAX_CORES && (y = tj_at(ms, j)); j++) if (num(y, "core", &c2) && c2 == c) { num(y, "max_mhz", &m0); break; }
                if (m0 >= 0 && m0 != m1 && (b0 == b1 || m1 < top)) IT("core %d highest clock %d MHz", c, m1);
            }
        }
    }
#undef IT
    return k;
}

void ctune_crash_sentence(const char *e, char *b, size_t n)
{
    char it[600];
    if (!n) return;
    if (ctune_earlier_items(e, 1, it, sizeof it)) snprintf(b, n, "The PC went down while SRS had set: %s. After a restart the BIOS values are back.", it);
    else snprintf(b, n, "The PC went down while a CPU session of SRS was open, before it had changed a value. After a restart the BIOS values are back.");
}

/* IR-7: A's earlier-boot sentence (co_run.c cor_earlier_text) gets chain D's kinds through A's hook. The hook is A's (co_run.c); a program that does not
   link co_run.c has no such symbol (weak: then nothing is registered). This constructor is chain D's one call line for it */
void cor_earlier_hook(void (*fn)(const char *earlier_json, char *b, size_t n)) __attribute__((weak));
static void ctd_earlier_words(const char *e, char *b, size_t n) { ctune_earlier_items(e, 0, b, n); }
__attribute__((constructor)) static void ctd_earlier_register(void) { if (cor_earlier_hook) cor_earlier_hook(ctd_earlier_words); }
