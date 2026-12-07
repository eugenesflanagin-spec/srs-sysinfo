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
#include "runenv.h"
#include "tjson.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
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
                     "The driver's command buffer (smu_args) has no lock between programs, so a command of each could mix and change a wrong value. "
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

int ctune_end(ctune_session *s)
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
    rc = ct_call(req, CTU_WAIT_END_MS, &line, s->code, sizeof s->code, s->msg, sizeof s->msg);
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
