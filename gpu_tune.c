/* gpu_tune.c - GPU Tuning (SRS Burner), the window's and command line's side, which never writes to a card itself (see
 * gpu_tune.h): the card's settings from /sys (through burner_card.c), SRS's GPU service srs-burnerd through its socket
 * (its two read questions, and from 3.0 phase 4 the one change request of gtune_send, sent only after the user
 * confirmed the warnings), LACT's state and saved values, the user's agreement, the "Modified from stock" badge, and the
 * text / JSON of "sysreport-search burner status" and the SRS Burner (GPU Tuning) tab.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "gpu_tune.h"
#include "burner_search.h"   /* BS_DEF_LIMIT_C (3.1: the searches' remembered temperature limit) */
#include "burner_expert.h"
#include "bench.h"
#define BURNER_AGREE_TEXT
#include "burner_agree.h"
#include "burner_card.h"
#include "burner_plan.h"
#include "burner_nvplan.h"
#include "burner_warn.h"
#include "cpu_smu.h"
#include "tjson.h"
#include "burner_profile.h"
#include "gpu_tune_run.h"
#include "runenv.h"
#include "srs.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define BD_SOCKET "/run/srs-burnerd.sock"
#define BD_WAIT_MS 800               /* the longest SRS waits for one answer of the service */
#define BD_REPLY_MAX (256 * 1024)
#define BD_WRITE_WAIT_MS 30000        /* a change: the service waits up to 5 s for another change, then writes and reads back */

/* ------------------------------------------------------------------ files */
static const char *t_root(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    char rp[PATH_MAX];
    /* (second Fable check L3) "/" is the real root, not a made-up one: as srs-burnerd's test build, it is refused - also
       when it is spelled otherwise ("//", "/tmp/..", a link to /: 3.2 review) */
    if (!r || r[0] != '/' || !r[1] || strlen(r) >= 200) return "";
    if (realpath(r, rp) && !strcmp(rp, "/")) return "";
    return r;
}

static char *t_path(char *out, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static char *t_path(char *out, size_t n, const char *fmt, ...)
{
    va_list ap;
    size_t l;
    snprintf(out, n, "%s", t_root());
    l = strlen(out);
    va_start(ap, fmt);
    vsnprintf(out + l, n > l ? n - l : 0, fmt, ap);
    va_end(ap);
    return out;
}

/* a small file, whole (malloc), NUL-terminated; NULL = missing or unreadable (*err = errno) */
static char *t_slurp(const char *path, size_t max, size_t *len, int *err)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY);
    char *b;
    size_t n = 0;
    ssize_t r;
    if (err) *err = 0;
    if (fd < 0) { if (err) *err = errno; return NULL; }
    if (!(b = malloc(max + 1))) { close(fd); return NULL; }
    while (n < max && (r = read(fd, b + n, max - n)) > 0) n += (size_t)r;
    close(fd);
    b[n] = 0;
    if (len) *len = n;
    return b;
}

/* the small JSON reader (tjson.c, moved there in 3.0 phase 6): its old names here */
#define t_num tj_decimal
#define js_ws tj_ws
#define js_key tj_key
#define js_at tj_at
#define js_num tj_num
#define js_text tj_text
#define js_true tj_true
#define js_has tj_has
/* [a,b] -> r[0], r[1] (both GTN_NONE unless both are numbers) */
static void js_pair(const char *v, int r[2])
{
    r[0] = r[1] = GTN_NONE;
    if (!v || *js_ws(v) != '[' || !js_num(js_at(v, 0), &r[0]) || !js_num(js_at(v, 1), &r[1])) r[0] = r[1] = GTN_NONE;
}
/* ------------------------------------------------------------------ srs-burnerd's socket: two read requests, one change, the session */
enum { BDQ_STATUS, BDQ_CAPABILITIES };

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* poll one descriptor until the deadline (now_ms() clock). A signal (Stop, Ctrl+C: SIGTERM / SIGINT without
   SA_RESTART) does not count as the end of the wait: the request goes on until its deadline, so a Stop never turns
   into a false "no answer" (3.0 phase 6 review). >0 ready, 0 the deadline passed, -1 an error */
static int poll_until(struct pollfd *pf, long long end)
{
    for (;;) {
        long long left = end - now_ms();
        int r;
        if (left <= 0) return 0;
        r = poll(pf, 1, left > 60000 ? 60000 : (int)left);
        if (r < 0 && errno == EINTR) continue;
        if (r == 0 && now_ms() < end) continue;
        return r;
    }
}

/* One request line to the service, one answer line back (malloc'd in *reply, without the newline). The request texts
   of this file are built only here: the two read questions (bd_ask), the one change request of gtune_send and the three
   session requests (gtune_session_*). 4.0: exported as gtune_bd_send for the CPU requests built in other files; inside
   this file it keeps its 3.x name bd_send.
   0 = an answer line is in *reply; -1 no socket; -2 nobody answers the connection; -3 no (whole) answer in time;
   -4 the request was sent, then no whole answer came in time (a change may or may not have been made) */
#define bd_send gtune_bd_send
int gtune_bd_send(const char *sock, const char *req, int wait_ms, char **reply)
{
    struct sockaddr_un a;
    struct stat st;
    struct pollfd pf;
    char *buf;
    size_t len = 0, want;
    long long end;
    int fd, sent = 0;
    *reply = NULL;
    if (strlen(sock) >= sizeof a.sun_path) return -1;
    if (stat(sock, &st) || !S_ISSOCK(st.st_mode)) return -1;
    if ((fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0)) < 0) return -2;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%s", sock);
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) { close(fd); return -2; }
    end = now_ms() + wait_ms;
    want = strlen(req);
    pf.fd = fd;
    while (len < want) {   /* MSG_NOSIGNAL: a service that answers "not allowed" and hangs up must not kill SRS */
        ssize_t w = send(fd, req + len, want - len, MSG_NOSIGNAL);
        if (w > 0) { len += (size_t)w; sent = 1; continue; }
        if (w < 0 && errno == EPIPE) break;   /* it may have answered before hanging up: read what is there */
        if (w < 0 && errno != EAGAIN && errno != EINTR) { close(fd); return sent ? -4 : -3; }
        pf.events = POLLOUT;
        if (poll_until(&pf, end) <= 0) { close(fd); return sent ? -4 : -3; }
    }
    if (!(buf = malloc(BD_REPLY_MAX + 1))) { close(fd); return sent ? -4 : -3; }
    len = 0;
    for (;;) {
        ssize_t r = recv(fd, buf + len, BD_REPLY_MAX - len, 0);
        if (r > 0) {
            len += (size_t)r;
            if (memchr(buf, '\n', len) || len >= BD_REPLY_MAX) break;
            continue;
        }
        if (r == 0) break;
        if (errno != EAGAIN && errno != EINTR) break;
        pf.events = POLLIN;
        if (poll_until(&pf, end) <= 0) break;
    }
    close(fd);
    buf[len] = 0;
    if (!memchr(buf, '\n', len)) { free(buf); return sent ? -4 : -3; }   /* no whole line: too slow, too long or cut off */
    buf[strcspn(buf, "\n")] = 0;
    *reply = buf;
    return 0;
}

/* Ask the service one of its two read questions (status, gpu_capabilities). Returns as bd_send; -4 counts as -3.
   wake with a card named (wake_pci, 3.0 RTM final fixes p1-F12 / p2-F15): the service wakes that card only and answers
   for it alone; without one the question is the same as before (every card, a sleeping one woken too) */
static int bd_ask_pci(const char *sock, int question, int wake, const char *wake_pci, char **reply)
{
    char req[128];
    int rc;
    *reply = NULL;
    if (question == BDQ_STATUS) snprintf(req, sizeof req, "{\"method\":\"status\"}\n");
    else if (question == BDQ_CAPABILITIES && wake && wake_pci && bc_pci_ok(wake_pci))
        snprintf(req, sizeof req, "{\"method\":\"gpu_capabilities\",\"wake\":true,\"pci\":\"%s\"}\n", wake_pci);
    else if (question == BDQ_CAPABILITIES) snprintf(req, sizeof req, "{\"method\":\"gpu_capabilities\"%s}\n", wake ? ",\"wake\":true" : "");
    else return -3;
    rc = bd_send(sock, req, BD_WAIT_MS, reply);
    return rc == -4 ? -3 : rc;
}
static int bd_ask(const char *sock, int question, int wake, char **reply) { return bd_ask_pci(sock, question, wake, NULL, reply); }

/* the root for the CO read's checks: "" = the real system; NULL = a test without a made-up root (nothing real is looked at) */
static const char *co_root(void)
{
    const char *t = getenv("SRS_TESTING"), *root = t_root();
    int testing = t && !strcmp(t, "1");
    int marker = (t && *t) || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP") || getenv("SRS_TEST_SYSFS_ROOT") ||
                 getenv("SRS_BURNERD_SOCKET");
    if (marker && !(testing && root[0] == '/')) return NULL;
    return root;
}

int gtune_cpu_co_writer(char *name, size_t n)
{
    const char *root = co_root();
    name[0] = 0;
    if (!root) return 0;
    cs_busy_program(root, name, n);
    return name[0] != 0;
}

static void co_add_writer(cs_read *out)
{
    if (!out->busy[0]) gtune_cpu_co_writer(out->busy, sizeof out->busy);   /* the warning travels with the reading */
}

/* 3.2: every CPU core's CO (gpu_tune.h). The request is fixed text: no message ID, no core, no value */
void gtune_cpu_co(cs_read *out)
{
    const char *t = getenv("SRS_TESTING"), *root = t_root(), *env;
    int testing = t && !strcmp(t, "1"), rc;
    char *line = NULL, code[48] = "", err[300] = "";
    /* any sign of a test: only a made-up tree (and only a test socket) - never the real driver or the real service */
    int marker = (t && *t) || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP") || getenv("SRS_TEST_SYSFS_ROOT") ||
                 getenv("SRS_BURNERD_SOCKET");
    if (marker && !(testing && root[0] == '/')) {
        memset(out, 0, sizeof *out);
        out->codename = -1;
        out->state = COS_NOT_ASKED;
        snprintf(out->why, sizeof out->why, "test mode: the real CPU is never read");
        return;
    }
    if (!cs_precheck(root, out)) return;                  /* no driver, a family not read yet: no root needed to say so */
    if (!testing && geteuid() == 0) { cs_smu_read("", out); co_add_writer(out); return; }   /* SRS itself runs as root */
    if (srs_runenv_get()->sandbox) {
        out->state = COS_NOT_ASKED;
        snprintf(out->why, sizeof out->why, "SRS runs inside the %s sandbox, so SRS's GPU service is not asked", srs_runenv_get()->sb_name);
        return;
    }
    env = testing ? getenv("SRS_BURNERD_SOCKET") : NULL;
    if (testing && (!env || env[0] != '/' || !strcmp(env, BD_SOCKET))) {
        out->state = COS_NOT_ASKED;
        snprintf(out->why, sizeof out->why, "test mode: no test socket named, the real service is not asked");
        return;
    }
    rc = bd_send(env ? env : BD_SOCKET, "{\"method\":\"cpu_co_read\"}\n", BD_WAIT_MS * 4, &line);
    if (rc == -1 || rc == -2) {
        out->state = COS_NO_SERVICE;
        snprintf(out->why, sizeof out->why, "SRS's GPU service is not set up or not running");
        return;
    }
    if (rc) {
        out->state = COS_FAILED;
        snprintf(out->why, sizeof out->why, "SRS's GPU service did not answer in time");
        free(line);
        return;
    }
    if (!js_true(js_key(line, "ok"))) {
        js_text(js_key(line, "error"), err, sizeof err);
        js_text(js_key(line, "code"), code, sizeof code);
        if (!strcmp(code, "not-allowed") || !strcmp(code, "not-set-up") || !strcmp(code, "bad-settings")) {
            out->state = COS_NO_SERVICE;
            snprintf(out->why, sizeof out->why, "%s", err[0] ? err : "SRS's GPU service does not serve this user");
        } else if (strstr(err, "unknown method")) {   /* an older service: it cannot read CO yet (it is replaced at its next start) */
            out->state = COS_NO_SERVICE;
            snprintf(out->why, sizeof out->why, "the SRS GPU service running is an older one that cannot read CO; it is replaced at its next start");
        } else {
            out->state = COS_FAILED;
            snprintf(out->why, sizeof out->why, "%s", err[0] ? err : "SRS's GPU service refused");
        }
        free(line);
        return;
    }
    cs_from_json(js_key(line, "result"), out);
    free(line);
    co_add_writer(out);
}

/* the abilities that changing settings will need, which this version's service does not have yet (design 2.10) */
static const struct { const char *cap, *words; } svc_needs[] = {
    { "amd-tuning-v1", "changing AMD settings" },
    { "amd-lact-gate-v1", "the LACT check inside the service" },
    { "amd-sclk-ceiling-v1", "a clock ceiling" },
    { "gpu-reset-events-v1", "the reset watch" },
    { "tuning-session-v1", "tuning sessions with automatic return" },
};

/* where the packages put the service's program (make install-system: SYSPREFIX/lib/srs) */
static void svc_find_program(gtune_svc *s)
{
    static const char *const where[] = { "/usr/lib/srs/srs-burnerd", "/usr/local/lib/srs/srs-burnerd" };
    char p[300];
    size_t k;
    for (k = 0; k < sizeof where / sizeof where[0]; k++)
        if (!access(t_path(p, sizeof p, "%s", where[k]), X_OK)) { s->installed = 1; snprintf(s->program, sizeof s->program, "%s", where[k]); return; }
    snprintf(s->program, sizeof s->program, "%s", where[0]);   /* named in the set-up command all the same */
}

static void svc_read(gtune_status *st, int wake, const char *wake_pci)
{
    /* after an answer that did not come: leave the service alone for a while. gtune_read also runs on the Boot Check
       worker thread (4.3) while the GPU tabs call it on the main thread: read and written as one value (relaxed atomics;
       a race only means one extra or one skipped question) */
    static long long quiet_until;
    long long quiet;
    gtune_svc *sv = &st->svc;
    /* another socket only for SRS's tests (SRS_TESTING=1), like srs-burnerd's own test switches */
    const char *testing = getenv("SRS_TESTING"), *env = testing && !strcmp(testing, "1") ? getenv("SRS_BURNERD_SOCKET") : NULL;
    const char *res, *caps, *gpus, *e;
    char *line = NULL, err[300], svc_name[32];
    size_t k;
    int rc, i;
    svc_find_program(sv);
    sv->proto_major = sv->proto_minor = GTN_NONE;
    /* a test must name its own socket; the real one is never used from a test. A test is: a made-up /sys, the
       private session bus of the GUI tests (tests/private-bus.sh), or the all-items column dump */
    if (!(env && *env) && (t_root()[0] || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP"))) {
        sv->state = GSD_UNCHECKED;
        snprintf(sv->msg, sizeof sv->msg, "test mode: no socket named (SRS_TESTING=1 with SRS_BURNERD_SOCKET), the real service is not asked");
        return;
    }
    if (srs_runenv_get()->sandbox) {   /* Flatpak / strict Snap: the service is outside, SRS does not even try (a snap's
                                          AppArmor profile would log every try as a denial); gtune_can_write says why */
        sv->state = GSD_ABSENT;
        snprintf(sv->msg, sizeof sv->msg, "not asked: SRS runs inside the %s sandbox", srs_runenv_get()->sb_name);
        return;
    }
    snprintf(sv->socket, sizeof sv->socket, "%s", env && *env ? env : BD_SOCKET);
    quiet = __atomic_load_n(&quiet_until, __ATOMIC_RELAXED);
    if (quiet && now_ms() < quiet) {
        sv->state = GSD_BAD;
        sv->silent = 1;
        snprintf(sv->msg, sizeof sv->msg, "SRS's GPU service did not answer a moment ago; SRS asks again in half a minute");
        return;
    }
    rc = bd_ask(sv->socket, BDQ_STATUS, 0, &line);
    if (rc == -1) { sv->state = GSD_ABSENT; return; }
    if (rc == -2) { sv->state = GSD_DOWN; return; }
    if (rc) {
        sv->state = GSD_BAD;
        sv->silent = 1;
        __atomic_store_n(&quiet_until, now_ms() + 30000, __ATOMIC_RELAXED);
        snprintf(sv->msg, sizeof sv->msg, "SRS's GPU service did not answer within %.1f s", BD_WAIT_MS / 1000.0);
        return;
    }
    if (!js_true(js_key(line, "ok"))) {
        js_text(js_key(line, "error"), err, sizeof err);
        js_text(js_key(line, "code"), sv->code, sizeof sv->code);
        sv->state = !strcmp(sv->code, "not-allowed") || !strcmp(sv->code, "not-set-up") || !strcmp(sv->code, "bad-settings") ? GSD_DENIED : GSD_BAD;
        snprintf(sv->msg, sizeof sv->msg, "%s", err[0] ? err : "an answer SRS does not understand");
        free(line);
        return;
    }
    res = js_key(line, "result");
    js_text(js_key(res, "service"), svc_name, sizeof svc_name);
    js_text(js_key(res, "version"), sv->version, sizeof sv->version);
    js_text(js_key(res, "build"), sv->build, sizeof sv->build);
    js_text(js_key(res, "mode"), sv->mode, sizeof sv->mode);
    {
        const char *wl = js_key(res, "writes_locked");
        js_text(js_key(wl, "code"), sv->locked_code, sizeof sv->locked_code);
        js_text(js_key(wl, "why"), sv->locked, sizeof sv->locked);
    }
    js_num(js_key(res, "protocol_major"), &sv->proto_major);
    js_num(js_key(res, "protocol_minor"), &sv->proto_minor);
    sv->test_build = js_true(js_key(res, "test_build"));
    {   /* 3.0 phase 5: the open tuning session, the last automatic return, the reset watch */
        const char *ss = js_key(res, "session"), *lr = js_key(res, "last_return"), *rw = js_key(res, "reset_watch");
        int x;
        if (ss && *js_ws(ss) == '{') {
            sv->sess_have = 1;
            js_text(js_key(ss, "state"), sv->sess_state, sizeof sv->sess_state);
            js_text(js_key(ss, "pci"), sv->sess_pci, sizeof sv->sess_pci);
            sv->sess_yours = js_true(js_key(ss, "yours"));
            js_num(js_key(ss, "owner_uid"), &sv->sess_owner);
            js_num(js_key(ss, "age_s"), &sv->sess_age_s);
            js_num(js_key(ss, "heartbeat_timeout_s"), &sv->sess_timeout_s);
            js_num(js_key(ss, "quiet_wait_s"), &sv->sess_quiet_s);
            js_num(js_key(ss, "return_in_s"), &sv->sess_return_in_s);
            {
                const char *ar = js_key(ss, "auto_return");
                sv->sess_auto_return = !ar || js_true(ar);   /* (an older service: always) */
            }
            js_text(js_key(ss, "auto_return_why"), sv->sess_auto_why, sizeof sv->sess_auto_why);
            sv->sess_override = js_true(js_key(ss, "override_lact"));
            js_num(js_key(ss, "return_tries"), &sv->sess_tries);
            if (sv->sess_tries == GTN_NONE) sv->sess_tries = 0;
            sv->sess_postponed = js_true(js_key(ss, "return_postponed"));
            js_text(js_key(ss, "return_waits_for"), sv->sess_wait_why, sizeof sv->sess_wait_why);
            js_num(js_key(ss, "return_gives_up_in_s"), &sv->sess_gives_up_s);
        }
        if (lr && *js_ws(lr) == '{') {
            sv->ret_have = 1;
            sv->ret_ok = js_true(js_key(lr, "ok"));
            js_text(js_key(lr, "pci"), sv->ret_pci, sizeof sv->ret_pci);
            js_num(js_key(lr, "ago_s"), &sv->ret_ago_s);
            js_text(js_key(lr, "message"), sv->ret_msg, sizeof sv->ret_msg);
            js_text(js_key(lr, "session_id"), sv->ret_sid, sizeof sv->ret_sid);   /* (an older service: none) */
            if (strspn(sv->ret_sid, "0123456789abcdef") != strlen(sv->ret_sid)) sv->ret_sid[0] = 0;
        }
        if (rw && *js_ws(rw) == '{') {
            js_text(js_key(rw, "source"), sv->rw_source, sizeof sv->rw_source);
            sv->rw_listening = js_true(js_key(rw, "listening"));
            js_text(js_key(rw, "why_not"), sv->rw_why, sizeof sv->rw_why);
            js_num(js_key(rw, "events_seen"), &x); sv->rw_seen = x == GTN_NONE ? -1 : x;
            js_num(js_key(rw, "resets"), &x); sv->rw_resets = x == GTN_NONE ? -1 : x;
            js_num(js_key(rw, "events_lost"), &x); sv->rw_lost = x == GTN_NONE ? -1 : x;
            js_num(js_key(rw, "quiet_wait_s"), &sv->rw_quiet_s);
        }
    }
    {   /* 3.0 RTM (owner F6): CoolerControl and the cards' fans, as the service decides it */
        const char *cc = js_key(res, "coolercontrol");
        if (cc && *js_ws(cc) == '{') {
            js_text(js_key(cc, "state"), sv->cc_state, sizeof sv->cc_state);
            js_text(js_key(cc, "devices"), sv->cc_devices, sizeof sv->cc_devices);
            js_text(js_key(cc, "text"), sv->cc_text, sizeof sv->cc_text);
        }
    }
    {   /* 3.0: the start-up profile and the unclean-shutdown note */
        const char *bp = js_key(res, "boot_profile"), *us = js_key(res, "unclean_shutdown");
        for (i = 0; i < GTV_N; i++) sv->boot_v[i] = GTN_NONE;
        if (bp && *js_ws(bp) == '{') {
            const char *v = js_key(bp, "values");
            char st_[8] = "", id[16];
            unsigned *ids[4] = { &sv->boot_vid, &sv->boot_did, &sv->boot_svid, &sv->boot_sdid };
            static const char *const ik[4] = { "vendor_id", "device_id", "subsystem_vendor_id", "subsystem_device_id" };
            sv->boot_have = 1;
            js_text(js_key(bp, "name"), sv->boot_name, sizeof sv->boot_name);
            js_text(js_key(bp, "pci"), sv->boot_pci, sizeof sv->boot_pci);
            js_text(js_key(bp, "state"), st_, sizeof st_);
            sv->boot_on = !strcmp(st_, "on");
            sv->boot_yours = js_true(js_key(bp, "yours"));
            sv->boot_done = js_true(js_key(bp, "done_this_boot"));
            sv->boot_skipped = js_true(js_key(bp, "skipped_this_boot"));
            js_text(js_key(bp, "why_off"), sv->boot_why, sizeof sv->boot_why);
            js_text(js_key(bp, "last"), sv->boot_last, sizeof sv->boot_last);
            for (k = 0; k < 4; k++) { id[0] = 0; js_text(js_key(bp, ik[k]), id, sizeof id); *ids[k] = (unsigned)strtoul(id, NULL, 16); }
            js_num(js_key(v, "voltage_offset_mv"), &sv->boot_v[GTV_VO]);
            js_num(js_key(v, "sclk_offset_mhz"), &sv->boot_v[GTV_SCLK]);
            js_num(js_key(v, "mclk_max_mhz"), &sv->boot_v[GTV_MCLK]);
            js_num(js_key(v, "power_limit_w"), &sv->boot_v[GTV_POWER]);
        }
        if (us && *js_ws(us) == '{') sv->unclean = 1;
    }
    caps = js_key(res, "capabilities");
    sv->has_nvidia = js_has(caps, "nvidia-tuning-v1");
    for (k = 0; k < sizeof svc_needs / sizeof svc_needs[0]; k++)
        if (!js_has(caps, svc_needs[k].cap)) {
            size_t l = strlen(sv->missing);
            snprintf(sv->missing + l, sizeof sv->missing - l, "%s%s", l ? "," : "", svc_needs[k].cap);
        }
    /* res and caps point into line: it is freed only after the last look at them (2.6.0: it was freed one line too
       early, which crashed on a PC with the service running and no AMD card) */
    if (!res || strcmp(svc_name, "srs-burnerd") || sv->proto_major != 1 || !js_has(caps, "gpu-capabilities-v1")) {
        sv->state = GSD_OLD;
        if (strcmp(svc_name, "srs-burnerd")) snprintf(sv->msg, sizeof sv->msg, "the program on the socket is not srs-burnerd");
        else if (sv->proto_major == GTN_NONE) snprintf(sv->msg, sizeof sv->msg, "the service's answer names no protocol version");
        else snprintf(sv->msg, sizeof sv->msg, "the service speaks protocol %d.%d; this SRS knows protocol 1", sv->proto_major, sv->proto_minor == GTN_NONE ? 0 : sv->proto_minor);
        free(line);
        return;
    }
    free(line);
    sv->state = GSD_RUNNING;
    /* the service's view of each card, matched to SRS's cards by PCI address. The service itself leaves a sleeping
       card alone unless asked to wake it (--wake), so one question covers every card */
    if (bd_ask_pci(sv->socket, BDQ_CAPABILITIES, wake, wake_pci, &line)) {
        __atomic_store_n(&quiet_until, now_ms() + 30000, __ATOMIC_RELAXED);
        return;
    }
    if (!js_true(js_key(line, "ok"))) { free(line); return; }
    res = js_key(line, "result");
    js_num(js_key(res, "gpu_count"), &sv->gpu_count);
    gpus = js_key(res, "gpus");
    for (i = 0; (e = js_at(gpus, i)) && i < 64; i++) {
        char pci[40];
        const char *lim = js_key(e, "limits");
        int g;
        js_text(js_key(e, "pci"), pci, sizeof pci);
        for (g = 0; g < st->ngpu; g++) {
            gtune_gpu *u = &st->gpu[g];
            if (u->svc || !u->pci[0] || strcasecmp(pci, u->pci)) continue;
            u->svc = 1;
            js_num(js_key(lim, "voltage_floor_mv"), &u->svc_floor_mv);
            js_num(js_key(lim, "suggested_floor_mv"), &u->svc_suggest_floor_mv);
            js_num(js_key(lim, "sclk_ceiling_mhz"), &u->svc_ceiling_mhz);
            js_num(js_key(lim, "sclk_suggested_cap_mhz"), &u->svc_suggest_cap_mhz);
            js_text(js_key(lim, "voltage_floor_source"), u->svc_floor_source, sizeof u->svc_floor_source);
            js_text(js_key(lim, "sclk_ceiling_source"), u->svc_ceiling_source, sizeof u->svc_ceiling_source);
            js_text(js_key(e, "limits_error"), u->svc_limits_error, sizeof u->svc_limits_error);
            u->svc_allow_lact = js_true(js_key(lim, "allow_lact_override"));
            {   /* 3.0 phase 5: "how it was" (kept by the service), the card's tuning session, the quiet wait after a reset */
                const char *sv5 = js_key(e, "start_values");
                if (sv5 && *js_ws(sv5) == '{') {
                    u->svc_start_known = 1;
                    js_num(js_key(sv5, "voltage_offset_mv"), &u->svc_start[GTV_VO]);
                    js_num(js_key(sv5, "sclk_offset_mhz"), &u->svc_start[GTV_SCLK]);
                    js_num(js_key(sv5, "mclk_max_mhz"), &u->svc_start[GTV_MCLK]);
                    js_num(js_key(sv5, "power_limit_w"), &u->svc_start[GTV_POWER]);
                    js_num(js_key(sv5, "memory_offset_mhz"), &u->svc_start_nv[0]);   /* (3.0, NVIDIA; an older service: none) */
                    js_num(js_key(sv5, "core_lock_min_mhz"), &u->svc_start_nv[1]);
                    js_num(js_key(sv5, "core_lock_max_mhz"), &u->svc_start_nv[2]);
                }
                js_text(js_key(e, "session"), u->svc_session, sizeof u->svc_session);
                js_text(js_key(e, "auto_return"), u->svc_auto_return, sizeof u->svc_auto_return);
                js_text(js_key(e, "auto_return_why"), u->svc_auto_why, sizeof u->svc_auto_why);
                js_num(js_key(e, "reset_wait_s"), &u->svc_reset_wait_s);
                if (u->svc_reset_wait_s == GTN_NONE || u->svc_reset_wait_s < 0) u->svc_reset_wait_s = 0;
            }
            {   /* 3.0, NVIDIA (untested on real cards): NVML's values as the service read them; SRS reads no NVIDIA library itself */
                const char *nv = js_key(e, "nvidia");
                if (nv && *js_ws(nv) == '{' && gtune_is_nvidia(u)) {
                    char w[24] = "", tun[24] = "";
                    const char *co = js_key(nv, "core_offset"), *mo = js_key(nv, "memory_offset"), *cl = js_key(nv, "clock_lock"), *nl = js_key(nv, "limits");
                    const char *pl = js_key(e, "power_limit"), *rm;
                    js_text(js_key(nv, "nvml"), w, sizeof w);
                    u->nv = !strcmp(w, "ok") ? 1 : !strcmp(w, "unavailable") ? -1 : 0;
                    js_text(js_key(nv, "why"), u->nv_why, sizeof u->nv_why);
                    js_text(js_key(nv, "name"), u->nv_name, sizeof u->nv_name);
                    if (u->nv == 1 && u->nv_name[0]) { memcpy(u->name, u->nv_name, sizeof u->nv_name); u->name[sizeof u->nv_name - 1] = 0; }
                    js_num(js_key(co, "current_mhz"), &u->nv_core);
                    js_pair(js_key(co, "range_mhz"), u->nv_r_core);
                    js_num(js_key(mo, "current_mhz"), &u->nv_mem);
                    js_pair(js_key(mo, "range_mhz"), u->nv_r_mem);
                    js_pair(js_key(cl, "range_mhz"), u->nv_clk);
                    js_num(js_key(cl, "srs_min_mhz"), &u->nv_lock[0]);
                    js_num(js_key(cl, "srs_max_mhz"), &u->nv_lock[1]);
                    js_num(js_key(nl, "core_offset_ceiling_mhz"), &u->nv_core_ceiling);
                    js_num(js_key(nl, "core_offset_suggested_cap_mhz"), &u->nv_core_cap);
                    js_num(js_key(nl, "memory_offset_ceiling_mhz"), &u->nv_mem_ceiling);
                    u->svc_allow_lact = js_true(js_key(nl, "allow_lact_override"));
                    js_text(js_key(e, "tuning"), tun, sizeof tun);
                    u->nv_writable = !strcmp(tun, "writable");
                    if ((rm = js_key(nv, "limited_by_mask")) && *js_ws(rm) >= '0' && *js_ws(rm) <= '9') u->nv_reasons = strtoll(js_ws(rm), NULL, 10);
                    if (pl && *js_ws(pl) == '{') {   /* the power limit through NVML (an NVIDIA card has no hwmon limit) */
                        int r[2] = { GTN_NONE, GTN_NONE };
                        js_num(js_key(pl, "current_w"), &u->cap_w);
                        js_pair(js_key(pl, "range_w"), r);
                        u->cap_min_w = r[0]; u->cap_max_w = r[1];
                        js_num(js_key(pl, "default_w"), &u->cap_default_w);
                    }
                }
            }
            break;
        }
    }
    free(line);
}

/* ------------------------------------------------------------------ the card (sysfs, through burner_card.c) */
/* the card's name: libdrm's amdgpu.ids ("7550,\tC0,\tAMD Radeon RX 9070 XT"), else pci.ids, else the IDs */
/* pci.ids for card_name, loaded once per process (4.3: gtune_read also runs on the Boot Check worker thread while the GPU
   tabs call it on the main thread, so the load must not run twice at once); after the load it is only read */
static srs_db g_pciids;
static int g_pciids_loaded;   /* 1 = loaded, -1 = could not be */
static pthread_once_t g_pciids_once = PTHREAD_ONCE_INIT;
static void pciids_load(void) { g_pciids_loaded = srs_db_load(&g_pciids, BUS_PCI) ? -1 : 1; }

static void card_name(gtune_gpu *g)
{
    static const char *const vn[] = { "AMD", "NVIDIA", "Intel", "Graphics card" };
    char p[400], *t;
    int k = g->vendor_id == 0x1002 ? 0 : g->vendor_id == 0x10de ? 1 : g->vendor_id == 0x8086 ? 2 : 3;
    snprintf(g->name, sizeof g->name, "%s %s(%04x:%04x)", vn[k], k == 3 ? "" : "graphics card ", g->vendor_id, g->device_id);
    if (g->vendor_id == 0x1002 && (t = t_slurp(t_path(p, sizeof p, "/usr/share/libdrm/amdgpu.ids"), 512 * 1024, NULL, NULL))) {
        char *l = t;
        while (l && *l) {
            char *nl = strchr(l, '\n'), *a, *c;
            if (nl) *nl = 0;
            if (strtoul(l, &a, 16) == g->device_id && a == l + 4 && *a == ',') {
                a++;
                while (*a == ' ' || *a == '\t') a++;
                if (strtoul(a, &c, 16) == g->revision && *c == ',') {
                    c++;
                    while (*c == ' ' || *c == '\t') c++;
                    if (*c) { snprintf(g->name, sizeof g->name, "%s", c); free(t); return; }
                }
            }
            l = nl ? nl + 1 : NULL;
        }
        free(t);
    }
    if (!t_root()[0]) {   /* pci.ids, the same list the rest of SRS uses (not in tests: the names there are made up) */
        srs_result r;
        char id[16], err[80];
        pthread_once(&g_pciids_once, pciids_load);   /* once per process, whichever thread asks first (Boot Check's worker too) */
        snprintf(id, sizeof id, "%04x:%04x", g->vendor_id, g->device_id);
        if (g_pciids_loaded == 1 && !srs_resolve(&g_pciids, id, MODE_TREE, &r, err, sizeof err) && r.matched >= 0 && r.resolved[0]) snprintf(g->name, sizeof g->name, "%.127s", r.resolved);
    }
}

/* 3.1: the card's own critical temperatures, from its hwmon tempN_label / tempN_crit (millidegrees). Read here, on the user
   side only (burner_card.c is also srs-burnerd's, which does not need them), and not for a card that is asleep. A value
   outside 40 .. 150 C is not believed (-1) */
static void crit_read(gtune_gpu *g, const char *hwmon)
{
    int i;
    g->edge_crit_c = g->junction_crit_c = g->mem_crit_c = -1;
    if (g->asleep || !hwmon[0] || strchr(hwmon, '/') || strchr(g->card, '/')) return;
    for (i = 1; i <= 6; i++) {
        char p[700], lb[32] = "", v[32] = "";
        FILE *f;
        long long mc;
        int *dst;
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/hwmon/%s/temp%d_label", t_root(), g->card, hwmon, i);
        if (!(f = fopen(p, "r"))) continue;
        if (!fgets(lb, sizeof lb, f)) lb[0] = 0;
        fclose(f);
        lb[strcspn(lb, "\n")] = 0;
        dst = !strcmp(lb, "edge") ? &g->edge_crit_c : !strcmp(lb, "junction") ? &g->junction_crit_c : !strcmp(lb, "mem") ? &g->mem_crit_c : NULL;
        if (!dst) continue;
        snprintf(p, sizeof p, "%s/sys/class/drm/%s/device/hwmon/%s/temp%d_crit", t_root(), g->card, hwmon, i);
        if (!(f = fopen(p, "r"))) continue;
        if (fgets(v, sizeof v, f) && sscanf(v, "%lld", &mc) == 1 && mc >= 40000 && mc <= 150000) *dst = (int)(mc / 1000);
        fclose(f);
    }
}

static void cards_read(gtune_status *st, int wake, const char *wake_pci)
{
    bc_card c[GTN_MAXGPU];
    int n = bc_cards_wake(t_root(), c, GTN_MAXGPU, wake, wake_pci), i;
    for (i = 0; i < n; i++) {
        gtune_gpu *g = &st->gpu[st->ngpu++];
        memset(g, 0, sizeof *g);
        memcpy(g->card, c[i].card, sizeof g->card);
        memcpy(g->pci, c[i].pci, sizeof g->pci);
        memcpy(g->driver, c[i].driver, sizeof g->driver);
        g->vendor_id = c[i].vendor_id; g->device_id = c[i].device_id; g->sub_vendor = c[i].sub_vendor;
        g->sub_device = c[i].sub_device; g->revision = c[i].revision;
        g->vendor = c[i].vendor;
        g->asleep = c[i].asleep;
        g->od = c[i].od;
        g->vo_mv = c[i].vo_mv; g->sclk_off_mhz = c[i].sclk_off_mhz; g->mclk_max_mhz = c[i].mclk_max_mhz; g->sclk_max_mhz = c[i].sclk_max_mhz;
        g->mclk_min_mhz = c[i].mclk_min_mhz;
        memcpy(g->r_vo, c[i].r_vo, sizeof g->r_vo);
        memcpy(g->r_sclk, c[i].r_sclk, sizeof g->r_sclk);
        memcpy(g->r_mclk, c[i].r_mclk, sizeof g->r_mclk);
        memcpy(g->r_sclk_abs, c[i].r_sclk_abs, sizeof g->r_sclk_abs);
        g->cap_w = c[i].cap_w; g->cap_min_w = c[i].cap_min_w; g->cap_max_w = c[i].cap_max_w; g->cap_default_w = c[i].cap_default_w;
        g->edge_c = c[i].edge_c; g->junction_c = c[i].junction_c; g->power_w = c[i].power_w;
        g->clock_mhz = c[i].clock_mhz; g->vddgfx_mv = c[i].vddgfx_mv; g->fan_rpm = c[i].fan_rpm;
        crit_read(g, c[i].hwmon);
        g->svc_floor_mv = g->svc_suggest_floor_mv = g->svc_ceiling_mhz = g->svc_suggest_cap_mhz = GTN_NONE;
        g->lact_vo = g->lact_sclk = g->lact_mclk_max = g->lact_cap_w = GTN_NONE;
        g->lact_matches = -1;
        g->nv_core = g->nv_r_core[0] = g->nv_r_core[1] = g->nv_mem = g->nv_r_mem[0] = g->nv_r_mem[1] = GTN_NONE;
        g->nv_clk[0] = g->nv_clk[1] = g->nv_lock[0] = g->nv_lock[1] = GTN_NONE;
        g->nv_core_ceiling = g->nv_core_cap = g->nv_mem_ceiling = GTN_NONE;
        g->svc_start_nv[0] = g->svc_start_nv[1] = g->svc_start_nv[2] = GTN_NONE;
        g->nv_reasons = -1;
        card_name(g);
    }
}

/* ------------------------------------------------------------------ LACT: is it running, and what has it saved */
static void unquote(char *s)
{
    size_t n;
    while (*s == ' ') memmove(s, s + 1, strlen(s));
    n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\r')) s[--n] = 0;
    if (n >= 2 && ((s[0] == '\'' && s[n - 1] == '\'') || (s[0] == '"' && s[n - 1] == '"'))) { memmove(s, s + 1, n - 2); s[n - 2] = 0; }
}

/* LACT's settings file is YAML written by a program: nested maps by indentation, "key: value" lines. This reads only
   that shape (no lists, no flow style); anything else simply yields no values. LACT keeps settings in the top-level
   "gpus:" map and in "profiles.<name>.gpus"; "current_profile" names the one in force. A selected profile with no entry
   for this card means the base values are NOT in force, so nothing is shown for it. The card's key ends with its PCI
   address ("1002:7550-1EAE:8811-0000:03:00.0"). */
static void lact_parse(gtune_status *st, const char *text)
{
    gtune_lact *L = &st->lact;
    int pass;
    for (pass = 0; pass < 2; pass++) {
        char key[8][96], line[400];
        int ind[8], depth = 0;
        const char *p = text;
        while (*p) {
            size_t n = strcspn(p, "\n");
            char *c, *val, k[96];
            int in = 0, g;
            snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), p);
            p += n + (p[n] == '\n');
            while (line[in] == ' ') in++;
            if (!line[in] || line[in] == '#' || line[in] == '-') continue;
            if (line[in] == '\'' || line[in] == '"') {   /* a quoted key may hold a colon */
                char *q = strchr(line + in + 1, line[in]);
                c = q ? strchr(q, ':') : NULL;
            } else {
                c = line + in;   /* the key ends at ": " or at a colon that ends the line (the card's key has colons inside) */
                while ((c = strchr(c, ':')) && c[1] && c[1] != ' ') c++;
            }
            if (!c) continue;
            *c = 0;
            val = c + 1;
            snprintf(k, sizeof k, "%.95s", line + in);
            unquote(k);
            unquote(val);
            while (depth && ind[depth - 1] >= in) depth--;
            if (depth >= 8) continue;
            ind[depth] = in;
            snprintf(key[depth], sizeof key[0], "%s", k);
            depth++;
            if (!pass) {
                if (depth == 1 && !strcmp(k, "current_profile") && *val && strcmp(val, "null") && strcmp(val, "~")) { L->has_profile = 1; snprintf(L->profile, sizeof L->profile, "%s", val); }
                if (depth == 1 && !strcmp(k, "auto_switch_profiles") && !strcmp(val, "true")) L->auto_switch = 1;
                if (depth == 1 && !strcmp(k, "apply_settings_timer")) {   /* (third Fable check L1) */
                    char *e;
                    long t = strtol(val, &e, 10);
                    if (e != val && !*e && t >= 0 && t <= 86400) L->apply_timer = (int)t;
                }
                continue;
            }
            if (!*val) continue;
            {   /* gpus.<card>.<setting...>  or  profiles.<active>.gpus.<card>.<setting...> */
                int base = L->has_profile ? 2 : 0;
                const char *name;
                if (L->has_profile && (depth < 5 || strcmp(key[0], "profiles") || strcmp(key[1], L->profile))) continue;
                if (depth < base + 3 || strcmp(key[base], "gpus")) continue;
                for (g = 0; g < st->ngpu; g++) {
                    gtune_gpu *u = &st->gpu[g];
                    size_t kl = strlen(key[base + 1]), pl = strlen(u->pci);
                    int *dst = NULL;
                    if (!pl || kl < pl || strcasecmp(key[base + 1] + kl - pl, u->pci)) continue;
                    name = key[base + 2];
                    if (depth == base + 3) dst = !strcmp(name, "voltage_offset") ? &u->lact_vo : !strcmp(name, "max_memory_clock") ? &u->lact_mclk_max : !strcmp(name, "power_cap") ? &u->lact_cap_w : NULL;
                    else if (depth == base + 4 && !strcmp(name, "gpu_clock_offsets") && !strcmp(key[base + 3], "0")) dst = &u->lact_sclk;
                    if (dst) {
                        double d = 0;
                        if (t_num(val, &d) != val) { *dst = (int)(d < 0 ? d - 0.5 : d + 0.5); u->lact_have = 1; }
                    }
                }
            }
        }
    }
}

static void lact_fingerprint(gtune_lact *L, const char *now_text);

static void lact_read(gtune_status *st)
{
    gtune_lact *L = &st->lact;
    char *t;
    size_t len = 0;
    int g;
    L->running = bc_lact_running(t_root());
    L->apply_timer = -1;
    t_path(L->config, sizeof L->config, "/etc/lact/config.yaml");
    if ((t = t_slurp(L->config, 1024 * 1024, &len, NULL))) {
        L->config_read = 1;
        sha256_hex(t, len, L->sha256);
        lact_parse(st, t);
        lact_fingerprint(L, t);
        free(t);
    }
    snprintf(L->config, sizeof L->config, "/etc/lact/config.yaml");   /* shown without the test folder */
    for (g = 0; g < st->ngpu; g++) {
        gtune_gpu *u = &st->gpu[g];
        int same = 1, any = 0;
        if (!u->lact_have || u->od != 1) continue;
#define CMP(l, c) if ((l) != GTN_NONE && (c) != GTN_NONE) { any = 1; if ((l) != (c)) same = 0; }
        CMP(u->lact_vo, u->vo_mv) CMP(u->lact_sclk, u->sclk_off_mhz) CMP(u->lact_mclk_max, u->mclk_max_mhz) CMP(u->lact_cap_w, u->cap_w)
#undef CMP
        if (any) u->lact_matches = same;
    }
}

/* ------------------------------------------------------------------ everything */
void gtune_read(gtune_status *st, int wake) { gtune_read_pci(st, wake, NULL); }
void gtune_read_pci(gtune_status *st, int wake, const char *wake_pci)
{
    memset(st, 0, sizeof *st);
    /* SRS's own GUI tests (their private bus, the all-items column dump) show this page too. Unless such a test brings
       a made-up /sys, nothing real is read: not the card, not SRS's GPU service, not LACT's settings file */
    if (!t_root()[0] && (getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP"))) {
        st->testmode = 1;
        st->svc.state = GSD_UNCHECKED;
        st->svc.proto_major = st->svc.proto_minor = GTN_NONE;
        snprintf(st->svc.msg, sizeof st->svc.msg, "test mode: the real graphics card, SRS's GPU service and LACT are not read");
        return;
    }
    cards_read(st, wake, wake_pci);
    svc_read(st, wake, wake_pci);
    lact_read(st);
}

static int has_controls(const gtune_gpu *g) { return g->od == 1 || g->nv == 1; }
int gtune_is_nvidia(const gtune_gpu *g) { return g && g->vendor_id == 0x10de; }

int gtune_pick(const gtune_status *st)
{
    int i;
    for (i = 0; i < st->ngpu; i++) if (has_controls(&st->gpu[i])) return i;
    return st->ngpu ? 0 : -1;
}

int gtune_find_pci(const gtune_status *st, const char *pci)
{
    int i;
    for (i = 0; i < st->ngpu; i++) if (!strcasecmp(st->gpu[i].pci, pci)) return i;
    return -1;
}

/* is ability k missing for this card? The abilities named amd-... are about AMD cards only */
static int missing_for(const gtune_svc *sv, const gtune_gpu *g, size_t k)
{
    if (sv->state != GSD_RUNNING || !strstr(sv->missing, svc_needs[k].cap)) return 0;
    return strncmp(svc_needs[k].cap, "amd-", 4) || !g || !strcmp(g->vendor, "amd");
}

/* the missing abilities, in words ("" = none) */
static void missing_words(const gtune_svc *sv, const gtune_gpu *g, char *out, size_t n)
{
    size_t k, o = 0;
    out[0] = 0;
    for (k = 0; k < sizeof svc_needs / sizeof svc_needs[0]; k++)
        if (missing_for(sv, g, k) && o < n) o += (size_t)snprintf(out + o, n - o, "%s%s", o ? ", " : "", svc_needs[k].words);
}

int gtune_session_block(const gtune_status *st, int idx, char *why, size_t n)
{
    const gtune_svc *sv = &st->svc;
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    if (!g) return 0;
    if (!strcmp(g->svc_session, "other"))
        snprintf(why, n, "another user's tuning session is open on this card (an SRS window or a search of user id %d): only it may change the card now",
                 sv->sess_owner == GTN_NONE ? -1 : sv->sess_owner);
    else if (!strcmp(g->svc_session, "returning"))
        snprintf(why, n, "SRS's GPU service is putting the start values of a tuning session whose window stopped answering back on this card "
                         "(after the quiet wait - or later, while it cannot write them: LACT runs, the card sleeps, a GPU reset; at most "
                         "1 hour); nothing else can be changed until then");
    else if (g->svc_reset_wait_s > 0)
        snprintf(why, n, "the GPU was just reset: SRS's GPU service changes nothing on this card until the kernel has reported no reset for "
                         "15 s (%d s left)", g->svc_reset_wait_s);
    else return 0;
    return 1;
}

int gtune_can_write(const gtune_status *st, int idx, char *why, size_t n)
{
    const gtune_svc *sv = &st->svc;
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    char m[240];
    why[0] = 0;
    if (!g) snprintf(why, n, "no graphics card found");
    /* inside a Flatpak or strict Snap sandbox SRS never asks its GPU service for a change: srs-burnerd runs outside, as
       root, and a sandbox can neither reach it nor ask for the administrator password to set it up (the VM / sandbox
       notice). Reading the card's values works. */
    else if (srs_runenv_get()->sandbox)
        snprintf(why, n, "SRS runs inside the %s sandbox, and every change goes through SRS's GPU service (srs-burnerd), a root service "
                         "outside the sandbox that SRS cannot use from in here. To change settings, use the SRS package for your distribution",
                 srs_runenv_get()->sb_name);
    else if (g->asleep) snprintf(why, n, "the card is asleep (powered down by the kernel)");
    else if (sv->state == GSD_ABSENT && !sv->installed) snprintf(why, n, "SRS's GPU service (srs-burnerd) is not installed");
    else if (sv->state == GSD_ABSENT || sv->state == GSD_DOWN) snprintf(why, n, "SRS's GPU service (srs-burnerd) is not set up or not running");
    else if (sv->state == GSD_DENIED) snprintf(why, n, "SRS's GPU service does not serve this user: %s", sv->msg);
    else if (sv->state == GSD_OLD) snprintf(why, n, "SRS's GPU service is a version this SRS cannot use: %s", sv->msg);
    else if (sv->state != GSD_RUNNING) snprintf(why, n, "%s", sv->msg[0] ? sv->msg : "SRS's GPU service could not be asked");
    else if (!g->svc) snprintf(why, n, "SRS's GPU service has no controls for this card");
    else if (missing_for(sv, g, 0)) {   /* a service without the write path (SRS 3.0 phase 2) */
        missing_words(sv, g, m, sizeof m);
        snprintf(why, n, "this version of SRS's GPU service only reads (not yet: %s)", m);
    } else if (strcmp(sv->mode, "tuning")) snprintf(why, n, "SRS's GPU service has changes locked: %s", sv->locked[0] ? sv->locked : "it gave no reason");
    else if (gtune_is_nvidia(g) && !sv->has_nvidia)   /* (3.0) NVIDIA: only through a service that has it */
        snprintf(why, n, "this version of SRS's GPU service has no NVIDIA support (after an update restart it: sudo systemctl restart srs-burnerd.service)");
    else if (gtune_is_nvidia(g) && g->nv != 1)
        snprintf(why, n, "SRS's GPU service cannot use NVIDIA's management library (NVML) for this card: %s", g->nv_why[0] ? g->nv_why : "it gave no reason");
    else if (gtune_is_nvidia(g) && !g->nv_writable) snprintf(why, n, "SRS's GPU service lists this NVIDIA card as read-only");
    else if (!gtune_is_nvidia(g) && g->od != 1) snprintf(why, n, "this card has no OverDrive table SRS can change");
    else if (gtune_session_block(st, idx, why, n)) { /* (why is said) */ }
    else return 1;   /* the service may change this card, inside its limits (each change is still checked by the service);
                        a session of this user ("yours") may be this window's own: the window and the command line check that */
    return 0;
}

/* the service's mode in words */
static const char *mode_words(const gtune_svc *sv)
{
    if (!strcmp(sv->mode, "tuning")) return "changes allowed, inside its limits";
    if (!strcmp(sv->mode, "read-only")) {
        if (strstr(sv->missing, "amd-tuning-v1")) return "read-only";
        if (!strcmp(sv->locked_code, "no-agreement")) return "changes locked: the agreement is not accepted";
        if (!strcmp(sv->locked_code, "bad-limits")) return "changes locked: its limits file cannot be used";
        return "changes locked";
    }
    return sv->mode[0] ? sv->mode : "mode not given";
}

/* ------------------------------------------------------------------ text (the tab and "gpu-tune status") */
static void val(char *b, size_t n, int v, const char *unit, int sign)
{
    if (v == GTN_NONE) snprintf(b, n, "not available");
    else snprintf(b, n, sign && v ? "%+d %s" : "%d %s", v, unit);
}

static void range(char *b, size_t n, const int r[2], const char *unit, int sign)
{
    if (r[0] == GTN_NONE || r[1] == GTN_NONE) snprintf(b, n, "not available");
    else {   /* signs on offsets, none on a plain 0 */
        char lo[24], hi[24];
        snprintf(lo, sizeof lo, sign && r[0] ? "%+d" : "%d", r[0]);
        snprintf(hi, sizeof hi, sign && r[1] ? "%+d" : "%d", r[1]);
        snprintf(b, n, "%s .. %s %s", lo, hi, unit);
    }
}

/* one line each: SRS's GPU service, LACT */
static void render_programs(srs_out *o, const gtune_status *st)
{
    const gtune_svc *sv = &st->svc;
    const gtune_lact *L = &st->lact;
    char b[400];
    if (srs_runenv_get()->sandbox) snprintf(b, sizeof b, "not used inside the %s sandbox (it runs outside, as root, and comes only with "
                                                         "SRS's distribution packages)", srs_runenv_get()->sb_name);
    else switch (sv->state) {
    case GSD_RUNNING: snprintf(b, sizeof b, "srs-burnerd %s running (%s%s)", sv->version[0] ? sv->version : "(version not given)",
                               mode_words(sv), sv->test_build ? ", TEST BUILD" : ""); break;
    case GSD_ABSENT: snprintf(b, sizeof b, "%s", sv->installed ? "installed, not set up (or not running)" : "not installed"); break;
    case GSD_DOWN: snprintf(b, sizeof b, "set up, but it does not answer (not running)"); break;
    case GSD_DENIED: snprintf(b, sizeof b, "%s", !strcmp(sv->code, "not-set-up") ? "running, but not set up for any user" :
                                             !strcmp(sv->code, "bad-settings") ? "running, but its settings file is not safe, so it lets nobody in" :
                                             "running, but it does not serve this user"); break;
    case GSD_OLD: snprintf(b, sizeof b, "%s running, but a version this SRS cannot use", sv->version[0] ? sv->version : "a service is"); break;
    case GSD_UNCHECKED: snprintf(b, sizeof b, "not asked (test mode)"); break;
    default: snprintf(b, sizeof b, "it gave no usable answer"); break;
    }
    so_kv(o, "GPU Service", srs_runenv_get()->sandbox ? C_ORANGE : sv->state == GSD_RUNNING ? C_GREEN : sv->state == GSD_ABSENT && !sv->installed ? C_GRAY : C_ORANGE, b);
    if (L->running && L->has_profile) snprintf(b, sizeof b, "running, active profile \"%s\"%s", L->profile, L->auto_switch ? " (LACT switches profiles by itself)" : "");
    else if (L->running) snprintf(b, sizeof b, "running%s", L->config_read ? ", no profile selected (its base settings apply)" : "");
    else snprintf(b, sizeof b, "%s", L->config_read ? "not running (settings file found)" : "not running");
    so_kv(o, "LACT", L->running ? C_ORANGE : C_GRAY, b);
    {   /* 3.0 RTM (owner F6): CoolerControl, only when it runs or is set to start (here, or as the service sees it) */
        int run = bc_coolercontrol_running(t_root()), on = bc_coolercontrol_enabled(t_root()), said = sv->state == GSD_RUNNING && sv->cc_state[0];
        const char *how = run > 0 ? "running" : run < 0 ? "may be running (the list of running programs cannot be read)" : on ? "set to start" : "running";
        if (run || on || (said && strcmp(sv->cc_state, "none"))) {
            if (said && !strcmp(sv->cc_state, "reads-only") && run >= 0)
                snprintf(b, sizeof b, "%s, does not control this card's fan (it only reads its temperature)", how);
            else if (said && !strcmp(sv->cc_state, "controls"))
                snprintf(b, sizeof b, "%s, controls a graphics card's fan (device settings for %s): SRS changes no graphics card's fan", how,
                         sv->cc_devices[0] ? sv->cc_devices : "a graphics card");
            else if (said && !strcmp(sv->cc_state, "unknown"))
                snprintf(b, sizeof b, "%s; SRS could not read CoolerControl's settings, so SRS changes no graphics card's fan", how);
            else snprintf(b, sizeof b, "%s; SRS's GPU service did not say whether it controls a graphics card's fan, so SRS changes no graphics "
                          "card's fan", how);
            so_kv(o, "CoolerControl", said && !strcmp(sv->cc_state, "reads-only") && run >= 0 ? C_VALUE : C_ORANGE, b);
        }
    }
}

static int od_or_amd(const gtune_gpu *g) { return g->od == 1 || !strcmp(g->vendor, "amd") || g->nv == 1; }   /* (3.0: or an NVIDIA card the service reads) */

static void vals_text(const int v[GTV_N], char *b, size_t n)
{
    size_t l = 0;
    b[0] = 0;
    if (v[GTV_VO] != GTN_NONE) l += (size_t)snprintf(b + l, n - l, "voltage offset %+d mV", v[GTV_VO]);
    if (v[GTV_SCLK] != GTN_NONE && l < n) l += (size_t)snprintf(b + l, n - l, "%score clock offset %+d MHz", l ? ", " : "", v[GTV_SCLK]);
    if (v[GTV_MCLK] != GTN_NONE && l < n) l += (size_t)snprintf(b + l, n - l, "%smemory clock %d MHz", l ? ", " : "", v[GTV_MCLK]);
    if (v[GTV_POWER] != GTN_NONE && l < n) l += (size_t)snprintf(b + l, n - l, "%spower limit %d W", l ? ", " : "", v[GTV_POWER]);
    if (!l) snprintf(b, n, "no values known");
}

/* 3.0 phase 5: "how it was", the tuning session, the last automatic return, the reset watch (as the service reports) */
static void render_session(srs_out *o, const gtune_status *st, int idx)
{
    const gtune_gpu *g = &st->gpu[idx];
    const gtune_svc *sv = &st->svc;
    char b[1900];
    if (g->svc_start_known) {
        vals_text(g->svc_start, b, sizeof b);
        so_kvf(o, "  How It Was", C_VALUE, "%s (right before SRS's first change since the PC started; Go back to how it was)", b);
    } else so_kv(o, "  How It Was", C_VALUE, "SRS has not changed this card since the PC started");
    {   /* (3.0 phase 6 review 3: every session state reaches its line again - a given-up session showed nothing) */
        if ((!strcmp(g->svc_session, "yours") || !strcmp(g->svc_session, "other")) && !sv->sess_auto_return)
            so_kvf(o, "  Tuning Session", C_RED, "open (%s, %d s) WITHOUT an automatic return (the user confirmed it): %s", !strcmp(g->svc_session, "yours") ?
                   "this user's" : "another user's", sv->sess_age_s == GTN_NONE ? 0 : sv->sess_age_s, sv->sess_auto_why);
        else if (!strcmp(g->svc_session, "yours") || !strcmp(g->svc_session, "other"))
            so_kvf(o, "  Tuning Session", C_ORANGE, "open (%s, %d s): if its window or search stops answering for %d s, the GPU service tries to put back "
                                                    "what the driver's table showed when the session began, after a %d s quiet wait, through all its checks%s",
                   !strcmp(g->svc_session, "yours") ? "this user's" : "another user's", sv->sess_age_s == GTN_NONE ? 0 : sv->sess_age_s,
                   sv->sess_timeout_s == GTN_NONE ? 20 : sv->sess_timeout_s, sv->sess_quiet_s == GTN_NONE ? 15 : sv->sess_quiet_s,
                   sv->sess_override ? " (with \"test anyway\": LACT runs)" : "");
        else if (!strcmp(g->svc_session, "returning") && sv->sess_tries == 0 && sv->sess_postponed && sv->sess_wait_why[0])
            so_kvf(o, "  Tuning Session", C_ORANGE, "given up (its window or search stopped answering); its return is postponed: it waits for %s. "
                                                    "It gives up in %d s at most if that quiet never comes (the card is then left as it is)",
                   sv->sess_wait_why, sv->sess_gives_up_s == GTN_NONE ? 0 : sv->sess_gives_up_s);
        else if (!strcmp(g->svc_session, "returning") && sv->sess_tries > 0)
            so_kvf(o, "  Tuning Session", C_ORANGE, "given up (its window or search stopped answering); its start values could not be put back yet "
                                                    "(%s). Nothing was written; the GPU service tries again after each quiet wait, for %d s more at most",
                   sv->sess_wait_why, sv->sess_gives_up_s == GTN_NONE ? 0 : sv->sess_gives_up_s);
        else if (!strcmp(g->svc_session, "returning"))
            so_kvf(o, "  Tuning Session", C_ORANGE, "given up (its window or search stopped answering): the GPU service puts its start values back in about "
                                                    "%d s", sv->sess_return_in_s == GTN_NONE ? 0 : sv->sess_return_in_s);
        else so_kv(o, "  Tuning Session", C_VALUE, "none open");
    }
    if (!strcmp(g->svc_auto_return, "no"))
        so_kvf(o, "  Automatic Return", C_ORANGE, "NOT possible now for a new tuning session (the window asks you to confirm it): %s", g->svc_auto_why);
    else if (!strcmp(g->svc_auto_return, "test-anyway"))
        so_kv(o, "  Automatic Return", C_VALUE, "only for a session begun with \"test anyway\" (LACT runs)");
    else if (!strcmp(g->svc_auto_return, "yes"))
        so_kv(o, "  Automatic Return", C_VALUE, "possible: a tuning session's start values could be put back through every check");
    if (sv->ret_have && !strcmp(sv->ret_pci, g->pci))
        so_kvf(o, "  Last Automatic Return", sv->ret_ok ? C_GREEN : C_RED, "%s%s (%d min ago)", sv->ret_ok ? "" : "FAILED, CHECK THE CARD: ",
               sv->ret_msg, sv->ret_ago_s == GTN_NONE ? 0 : sv->ret_ago_s / 60);
    if (g->svc_reset_wait_s > 0)
        so_kvf(o, "  GPU Reset", C_ORANGE, "the kernel reported a reset of this card a moment ago: the GPU service changes nothing for %d s more", g->svc_reset_wait_s);
    if (sv->rw_listening)
        so_kvf(o, "  Reset Watch", C_VALUE, "on: %s; %ld reset%s reported since the service started", sv->rw_source, sv->rw_resets < 0 ? 0 : sv->rw_resets,
               sv->rw_resets == 1 ? "" : "s");
    else if (sv->rw_source[0] || sv->rw_why[0])
        so_kvf(o, "  Reset Watch", C_ORANGE, "not available (%s): the GPU service still waits 15 s before an automatic return, but it does not see a GPU reset",
               sv->rw_why[0] ? sv->rw_why : "not started");
    /* 3.0: the start-up profile the service keeps for this card */
    if (sv->boot_have && !strcmp(sv->boot_pci, g->pci)) {
        if (sv->boot_on) so_kvf(o, "  Start-Up Profile", C_ORANGE, "\"%s\": applied once after each start of the PC, after login (skipped while LACT runs or is set to start)%s%s",
                                sv->boot_name, sv->boot_last[0] ? "; last: " : "", sv->boot_last);
        else so_kvf(o, "  Start-Up Profile", C_RED, "\"%s\" is TURNED OFF: %s", sv->boot_name, sv->boot_why[0] ? sv->boot_why : "(no reason given)");
    } else if (sv->state == GSD_RUNNING && g->od == 1) so_kv(o, "  Start-Up Profile", C_VALUE, "none (nothing is applied when the PC starts)");
    if (sv->unclean) so_kv(o, "  Unclean Shutdown", C_ORANGE, "when the GPU service started, it found that the PC went down without shutting down after SRS had "
                                                             "changed a graphics card (a start-up profile that is on is skipped once, in this start, and stays on)");
}

static void render_card(srs_out *o, const gtune_status *st, int idx)
{
    static const int tabs[] = { 250 };
    const gtune_gpu *g = &st->gpu[idx];
    const gtune_svc *sv = &st->svc;
    const gtune_lact *L = &st->lact;
    char b[700], a[80], c[240];
    so_tabs(o, tabs, 1);
    so_head(o, g->name);
    so_kvf(o, "Card", C_VALUE, "%s, PCI %s, driver %s", g->card, g->pci[0] ? g->pci : "-", g->driver[0] ? g->driver : "none");
    {   /* the "Modified from stock" line (design 4.5): from the card's own values, whoever set them; it cannot be hidden */
        int m = gtune_badge(st, idx, b, sizeof b);
        if (m > 0) so_kvf(o, "Modified From Stock", C_ORANGE, "MODIFIED FROM STOCK: %s", b);
        else if (m == 0) so_kv(o, "Modified From Stock", C_VALUE, "no - factory settings (voltage, core clock offset and power limit)");
    }
    render_programs(o, st);
    if (g->svc && g->od == 1)
        so_kvf(o, "Settings Back End", C_VALUE, "SRS's GPU service (srs-burnerd), AMD OverDrive%s", !strcmp(sv->mode, "tuning") ? "" :
               strstr(sv->missing, "amd-tuning-v1") ? ", read-only" : ", changes locked");
    if (g->svc && gtune_is_nvidia(g) && g->nv == 1)
        so_kvf(o, "Settings Back End", C_VALUE, "SRS's GPU service (srs-burnerd), NVIDIA NVML%s", !strcmp(sv->mode, "tuning") ? "" : ", changes locked");
    if (gtune_is_nvidia(g))   /* (3.0) said on every NVIDIA card, plainly */
        so_kv(o, "NVIDIA Support", C_ORANGE, "UNTESTED - no NVIDIA card was ever used to build or test it (only a stand-in library). "
                                            "Please report what you see");
    so_par(o);

    if (g->asleep) {
        so_note(o, "This card is asleep (powered down by the kernel to save energy). SRS did not wake it, so its settings are not "
                   "shown. Start a program on it, or use: sysreport-search gpu-tune status --wake");
        so_par(o);
        return;
    }

    so_b(o, C_VALUE, "Now On The Card"); so_par(o);
    if (g->od == 1) {
        val(b, sizeof b, g->vo_mv, "mV", 1);
        so_kv(o, "  Voltage Offset", C_VALUE, b);
        if (g->sclk_off_mhz != GTN_NONE || g->sclk_max_mhz == GTN_NONE) { val(b, sizeof b, g->sclk_off_mhz, "MHz", 1); so_kv(o, "  Core Clock Offset", C_VALUE, b); }
        if (g->sclk_max_mhz != GTN_NONE) { val(b, sizeof b, g->sclk_max_mhz, "MHz", 0); so_kv(o, "  Core Clock (Highest)", C_VALUE, b); }
        val(b, sizeof b, g->mclk_max_mhz, "MHz", 0);
        so_kv(o, "  Memory Clock (Highest)", C_VALUE, b);
    }
    if (g->cap_w != GTN_NONE) {
        val(b, sizeof b, g->cap_w, "W", 0);
        so_kv(o, "  Power Limit", C_VALUE, b);
    }
    if (g->od != 1) {
        if (g->od == 2) so_note(o, "  This card uses the older OverDrive table (clock and voltage points). SRS does not support it yet.");
        else if (g->od == -1) so_note(o, "  The card's OverDrive table is there but cannot be read by this user.");
        else if (!strcmp(g->vendor, "amd"))
            so_note(o, "  This card has no OverDrive controls SRS can use here. On AMD cards OverDrive is switched on with the kernel "
                       "option amdgpu.ppfeaturemask; without it the driver shows no tuning table.");
        else if (!strcmp(g->vendor, "nvidia") && g->nv == 1) {   /* (3.0) NVML's values, as SRS's GPU service read them */
            val(b, sizeof b, g->nv_core, "MHz", 1); so_kv(o, "  Core Clock Offset", C_VALUE, b);
            val(b, sizeof b, g->nv_mem, "MHz", 1); so_kv(o, "  Memory Clock Offset", C_VALUE, b);
            if (g->nv_lock[0] != GTN_NONE) so_kvf(o, "  Core Clock Lock", C_ORANGE, "%d .. %d MHz (set by SRS in this start of the PC; NVML cannot read a lock back)", g->nv_lock[0], g->nv_lock[1]);
            else so_kv(o, "  Core Clock Lock", C_VALUE, "none set by SRS (NVML cannot say whether another program set one)");
            if (g->nv_reasons >= 0) { gtune_nv_reasons(g->nv_reasons, c, sizeof c); so_kv(o, "  Limited By", C_VALUE, c[0] ? c : "nothing right now"); }
        } else if (!strcmp(g->vendor, "nvidia")) {
            if (g->nv < 0) {
                snprintf(b, sizeof b, "  SRS's GPU service cannot read this NVIDIA card: %s. Nothing else changes: the rest of SRS works as before.", g->nv_why[0] ? g->nv_why : "no reason given");
                so_note(o, b);
            } else so_note(o, "  NVIDIA cards are tuned only through SRS's GPU service (srs-burnerd), which uses NVIDIA's own management library "
                              "(NVML, part of the NVIDIA driver). For tuning, SRS's window and command line never load NVML: they ask the service. "
                              "(The Big Top's GPU tabs and gpu-top read an NVIDIA card through NVML themselves, read only.)");
        }
        else so_note(o, "  Tuning this kind of card is not supported yet. The page stays read-only.");
    }
    if (L->running && g->lact_have) {
        if (g->lact_matches == 1) snprintf(b, sizeof b, "LACT%s%s%s (the card is at LACT's saved values)", L->has_profile ? " profile \"" : "", L->has_profile ? L->profile : "", L->has_profile ? "\"" : "");
        else if (g->lact_matches == 0) snprintf(b, sizeof b, "not LACT's saved values right now (see LACT's Saved Values below)");
        else b[0] = 0;
        if (b[0]) so_kv(o, "  Set By", g->lact_matches == 1 ? C_VALUE : C_ORANGE, b);
    }
    so_par(o);

    if (g->edge_c >= 0 || g->junction_c >= 0 || g->power_w >= 0 || g->clock_mhz >= 0) {
        so_b(o, C_VALUE, "Readings Right Now"); so_par(o);
        if (g->junction_c >= 0 || g->edge_c >= 0) {
            if (g->edge_c >= 0) snprintf(a, sizeof a, "%.0f C edge", g->edge_c); else a[0] = 0;
            if (g->junction_c >= 0) snprintf(c, sizeof c, "%s%.0f C hotspot", a[0] ? ", " : "", g->junction_c); else c[0] = 0;
            so_kvf(o, "  Temperature", C_VALUE, "%s%s", a, c);
        }
        if (g->power_w >= 0) so_kvf(o, "  Power Draw", C_VALUE, "%.0f W", g->power_w);
        if (g->clock_mhz >= 0) so_kvf(o, "  Core Clock", C_VALUE, "%.0f MHz", g->clock_mhz);
        if (g->vddgfx_mv >= 0) so_kvf(o, "  Core Voltage", C_VALUE, "%.0f mV", g->vddgfx_mv);
        if (g->fan_rpm >= 0) so_kvf(o, "  Fan", C_VALUE, "%.0f RPM", g->fan_rpm);
        so_par(o);
    }

    if (gtune_is_nvidia(g) && g->nv == 1) {   /* (3.0) SRS's NVIDIA limits: new and conservative (design 4.8) */
        so_b(o, C_VALUE, "Limits (NVIDIA, untested)"); so_par(o);
        if (g->nv_core_ceiling != GTN_NONE) {
            so_kvf(o, "  Highest Allowed Core Clock Offset", C_VALUE, "%+d MHz (SRS's NVIDIA ceiling)", g->nv_core_ceiling);
            so_kvf(o, "  Suggested Core Clock Offset Cap", C_VALUE, "%+d MHz (going past it asks you to type the number)", g->nv_core_cap);
            so_kvf(o, "  Highest Allowed Memory Clock Offset", C_VALUE, "%+d MHz", g->nv_mem_ceiling);
        }
        if (g->cap_default_w != GTN_NONE) so_kvf(o, "  Highest Allowed Power Limit", C_VALUE, "%d W: the factory limit (SRS never sets more on an NVIDIA card)", g->cap_default_w);
        so_kv(o, "  Voltage / Clock Curve", C_VALUE, "shown only (sysreport-search burner curve); SRS does not change it");
        if (g->nv_r_core[0] != GTN_NONE) { range(b, sizeof b, g->nv_r_core, "MHz", 1); so_kv(o, "  NVML Range, Core Clock Offset", C_VALUE, b); }
        if (g->nv_r_mem[0] != GTN_NONE) { range(b, sizeof b, g->nv_r_mem, "MHz", 1); so_kv(o, "  NVML Range, Memory Clock Offset", C_VALUE, b); }
        if (g->nv_clk[0] != GTN_NONE) { range(b, sizeof b, g->nv_clk, "MHz", 0); so_kv(o, "  Supported Core Clocks (lock)", C_VALUE, b); }
        if (g->cap_min_w != GTN_NONE && g->cap_max_w != GTN_NONE)
            so_kvf(o, "  NVML Range, Power Limit", C_VALUE, g->cap_default_w != GTN_NONE ? "%d .. %d W (factory setting %d W)" : "%d .. %d W (factory setting not reported)",
                   g->cap_min_w, g->cap_max_w, g->cap_default_w);
        so_par(o);
    }
    if (g->od == 1) {
        so_b(o, C_VALUE, "Limits"); so_par(o);
        if (g->svc_floor_mv != GTN_NONE) {
            so_kvf(o, "  Lowest Allowed Voltage Offset", C_VALUE, "%+d mV (the GPU service's floor%s)", g->svc_floor_mv,
                   !strcmp(g->svc_floor_source, "default") ? ", its default" : "");
            if (g->svc_suggest_floor_mv != GTN_NONE)
                so_kvf(o, "  Deepest Suggested Voltage Offset", C_VALUE, "%+d mV (searches suggest nothing deeper, and a start-up profile holds "
                       "nothing deeper; %s)", g->svc_suggest_floor_mv, g->svc_suggest_floor_mv < BP_SUGGESTED_FLOOR_MV ?
                       "it follows the floor the administrator moved below -110 mV" : "-110 mV unless the administrator moves the floor deeper");
            if (g->sclk_off_mhz != GTN_NONE && g->svc_ceiling_mhz != GTN_NONE)
                so_kvf(o, "  Highest Allowed Core Clock Offset", C_VALUE, "%+d MHz (the GPU service's ceiling%s)", g->svc_ceiling_mhz,
                       !strcmp(g->svc_ceiling_source, "default") ? ", its default" : "");
            if (g->sclk_off_mhz != GTN_NONE && g->svc_suggest_cap_mhz != GTN_NONE)
                so_kvf(o, "  Suggested Core Clock Offset Cap", C_VALUE, "%+d MHz (going past it will ask first)", g->svc_suggest_cap_mhz);
        } else so_kv(o, "  Lowest Allowed Voltage Offset", C_GRAY, "kept by SRS's GPU service (not known without it)");
        if (g->r_vo[0] != GTN_NONE) { range(b, sizeof b, g->r_vo, "mV", 1); so_kv(o, "  Driver Range, Voltage Offset", C_VALUE, b); }
        if (g->r_sclk[0] != GTN_NONE) { range(b, sizeof b, g->r_sclk, "MHz", 1); so_kv(o, "  Driver Range, Core Clock Offset", C_VALUE, b); }
        if (g->r_sclk_abs[0] != GTN_NONE) { range(b, sizeof b, g->r_sclk_abs, "MHz", 0); so_kv(o, "  Driver Range, Core Clock", C_VALUE, b); }
        if (g->r_mclk[0] != GTN_NONE) { range(b, sizeof b, g->r_mclk, "MHz", 0); so_kv(o, "  Driver Range, Memory Clock", C_VALUE, b); }
        if (g->cap_min_w != GTN_NONE && g->cap_max_w != GTN_NONE) {
            if (g->cap_default_w != GTN_NONE) so_kvf(o, "  Driver Range, Power Limit", C_VALUE, "%d .. %d W (factory setting %d W)", g->cap_min_w, g->cap_max_w, g->cap_default_w);
            else so_kvf(o, "  Driver Range, Power Limit", C_VALUE, "%d .. %d W", g->cap_min_w, g->cap_max_w);
        }
        so_note(o, "  The driver range is what the card's driver accepts, not what is safe. SRS's GPU service keeps its own, tighter limits.");
        so_par(o);
    }

    if (g->lact_have) {
        snprintf(b, sizeof b, "LACT's Saved Values (%s%s%s)", L->has_profile ? "profile \"" : "base settings", L->has_profile ? L->profile : "", L->has_profile ? "\"" : "");
        so_b(o, C_VALUE, b); so_par(o);
        if (g->lact_vo != GTN_NONE) { val(b, sizeof b, g->lact_vo, "mV", 1); so_kv(o, "  Voltage Offset", g->vo_mv != GTN_NONE && g->vo_mv != g->lact_vo ? C_ORANGE : C_VALUE, b); }
        if (g->lact_sclk != GTN_NONE) { val(b, sizeof b, g->lact_sclk, "MHz", 1); so_kv(o, "  Core Clock Offset", g->sclk_off_mhz != GTN_NONE && g->sclk_off_mhz != g->lact_sclk ? C_ORANGE : C_VALUE, b); }
        if (g->lact_mclk_max != GTN_NONE) { val(b, sizeof b, g->lact_mclk_max, "MHz", 0); so_kv(o, "  Memory Clock (Highest)", g->mclk_max_mhz != GTN_NONE && g->mclk_max_mhz != g->lact_mclk_max ? C_ORANGE : C_VALUE, b); }
        if (g->lact_cap_w != GTN_NONE) { val(b, sizeof b, g->lact_cap_w, "W", 0); so_kv(o, "  Power Limit", g->cap_w != GTN_NONE && g->cap_w != g->lact_cap_w ? C_ORANGE : C_VALUE, b); }
        if (g->lact_matches == 0) so_t(o, C_ORANGE, "  The card is not at these values right now: something else changed it after LACT applied them."), so_par(o);
        so_note(o, "  Read from LACT's settings file; SRS never changes that file and never contacts LACT's service.");
        so_par(o);
    }
    if (L->running) {
        so_t(o, C_ORANGE, "LACT is running and owns this card's settings. SRS will not change LACT's saved settings.");
        so_par(o);
        so_par(o);
    }

    so_b(o, C_VALUE, "Changing Settings"); so_par(o);
    {
        char why[400];
        int can = gtune_can_write(st, idx, why, sizeof why), agreed = gtune_agreement_get(NULL, 0);
        so_note(o, "This report only shows. SRS's window and command line never write to a graphics card themselves: a change goes "
                   "through SRS's own GPU service (srs-burnerd), which checks it against its limits. Changes are made on the SRS "
                   "Burner tab (Try a setting) or with sysreport-search burner apply / restore, after a warning for every change.");
        if (can) so_kv(o, "  The GPU Service", C_GREEN, "can change this card, inside its limits");
        else if (sv->state == GSD_RUNNING && g->svc && !strcmp(sv->mode, "tuning")) so_kv(o, "  The GPU Service", C_ORANGE, why);
        else so_kv(o, "  The GPU Service", C_ORANGE, "cannot change this card now (below: why, and what to do)");
        /* no date: this report is saved and shared (only the window and "burner agree --show" say when) */
        if (agreed) so_kv(o, "  Your Agreement", C_VALUE, "accepted (GPU tuning at your own risk)");
        else so_kv(o, "  Your Agreement", C_ORANGE, "not accepted yet: Unlock GPU tuning... on the SRS Burner tab, or sysreport-search burner agree");
        if (srs_runenv_get()->vm)   /* the VM / sandbox notice: only a card passed through to the virtual machine is a real one */
            so_kvf(o, "  Virtual Machine", C_ORANGE, "SRS runs in a virtual machine (%s): an emulated or virtual graphics card has nothing to "
                   "change; a card passed through to the virtual machine is changed like on a real PC, by SRS's GPU service installed in the "
                   "virtual machine (not tested)", srs_runenv_get()->vm_name);
        if (sv->state == GSD_RUNNING && g->svc && od_or_amd(g)) render_session(o, st, idx);
        if (od_or_amd(g)) {   /* 3.0 phase 6: a search that runs, and a step of an earlier search that never finished */
            int pid, v, ended;
            char run[64], when[40];
            if (gtr_running(&pid, run, sizeof run)) so_kvf(o, "  Search", C_ORANGE, "running (%s, process %d): the card is held until it ends", run, pid);
            {   /* (3.0 phase 8: every search has its own note; the undervolt's keeps the key "Last Search") */
                int ax;
                for (ax = 0; ax < BS_AX_N; ax++) {
                    const bs_axis *A = &bs_axes[ax];
                    char key[40], val[40], vb[16];
                    const char *side = A->dir < 0 ? "above" : "below";
                    if (!gtr_crash_get(g->pci, ax, &v, when, sizeof when, &ended)) continue;
                    snprintf(key, sizeof key, ax == BS_AX_VOLTAGE ? "  Last Search" : ax == BS_AX_CLOCK ? "  Last Overclock Search" :
                             ax == BS_AX_VRAM ? "  Last VRAM Search" : "  Last Efficiency Search");
                    snprintf(val, sizeof val, "%s %s", bs_val(ax, v, vb, sizeof vb), A->unit);
                    if (v == BS_UNKNOWN)
                        so_kvf(o, key, C_RED, "did not finish, at a value SRS cannot read (its note is damaged); no search starts until it is "
                               "forgotten (burner search forget-crash%s%s)", ax == BS_AX_VOLTAGE ? "" : " ", ax == BS_AX_VOLTAGE ? "" : A->id);
                    else if (ended == GTR_ENDED_STOPPED)
                        so_kvf(o, key, C_RED, "was stopped while the card was on %s (began %s), and the card was not confirmed back on its "
                               "start values; the next search stops %s it (burner search forget-crash forgets it)", val, when, side);
                    else if (ended == GTR_ENDED_PAUSED)   /* (3.0 phase 8 triple check) */
                        so_kvf(o, key, C_RED, "did not finish: it waited at the suggested cap with the card on %s (began %s; that value had "
                               "passed its step); the next search stops %s it (burner search forget-crash forgets it)", val, when, side);
                    else if (ended == GTR_ENDED_UNCONFIRMED)
                        so_kvf(o, key, C_RED, "ended while the card was on %s (began %s), and the card was not confirmed back on its start "
                               "values; the next search stops %s it (burner search forget-crash forgets it)", val, when, side);
                    else
                        so_kvf(o, key, C_RED, "did not finish: the step at %s was running (began %s); the next search stops %s it "
                               "(burner search forget-crash forgets it)", val, when, side);
                }
            }
        }
        so_par(o);
    }
    if (L->changed) {   /* the LACT fingerprint (design 4.7): SRS never writes LACT's file, so somebody else changed it */
        snprintf(b, sizeof b, "LACT's saved settings (%s) changed after SRS's last change of this card (SRS never writes that file). "
                              "The copy from before: %s.", L->config, L->backup);
        so_t(o, C_RED, b); so_par(o);
        if (L->diff[0]) { so_m(o, C_VALUE, L->diff); so_par(o); }
        so_note(o, "If you did not change it in LACT, compare the two files; to go back, copy the backup over LACT's file as root and "
                   "restart LACT's service (SRS does neither by itself).");
        so_par(o);
    }
    if (srs_runenv_get()->sandbox) {   /* Flatpak / strict Snap: no set-up advice, it cannot work from here */
        snprintf(b, sizeof b, "SRS runs inside the %s sandbox. SRS Burner shows this card's values here, but it cannot change them: every "
                              "change goes through SRS's GPU service (srs-burnerd), a root service that runs outside the sandbox and comes "
                              "only with SRS's distribution packages (Arch, Debian / Ubuntu, Fedora / openSUSE). A sandbox cannot use it and "
                              "cannot ask for the administrator password to set it up, so Try a setting and Find a safe undervolt are not "
                              "available here. For them, install the SRS package for your distribution.", srs_runenv_get()->sb_name);
        so_t(o, C_ORANGE, b);
        so_par(o);
    } else if (sv->state == GSD_ABSENT && !sv->installed) {
        so_t(o, C_DEF, "SRS's GPU service (srs-burnerd) is not on this system. It comes with SRS's distribution packages (Arch, "
                       "Debian / Ubuntu, Fedora / openSUSE) and with make install-system; the AppImage does not have it yet. "
                       "Reading works without it.");
        so_par(o);
    } else if (sv->state == GSD_ABSENT) {
        so_t(o, C_DEF, "SRS's GPU service is installed but not set up. Installing SRS never switches it on. Setting it up needs "
                       "the administrator password once; it lets this user ask the service:");
        so_par(o);
        snprintf(b, sizeof b, "  pkexec %s --setup", sv->program);
        so_m(o, C_VALUE, b); so_par(o);
        so_note(o, "Changes stay locked until the GPU tuning agreement is accepted (it is shown first): add " BURNER_ACCEPT_OPT " to that "
                   "command. Reading works without the service.");
    } else if (sv->state == GSD_DOWN) {
        so_t(o, C_ORANGE, "The GPU service's socket is there, but nobody answers. To start it again:");
        so_par(o);
        so_m(o, C_VALUE, "  sudo systemctl restart srs-burnerd.socket"); so_par(o);
    } else if (sv->state == GSD_DENIED) {
        snprintf(b, sizeof b, "SRS's GPU service answered: \"%s\".", sv->msg);
        so_t(o, C_ORANGE, b); so_par(o);
        so_t(o, C_DEF, "The service serves only the users it was set up for. To let this user in, run as this user "
                       "(administrator password):");
        so_par(o);
        snprintf(b, sizeof b, "  pkexec %s --setup", sv->program);
        so_m(o, C_VALUE, b); so_par(o);
    } else if (sv->state == GSD_OLD) {
        snprintf(b, sizeof b, "This GPU service cannot be used by this SRS: %s. The window and the service come in the same SRS "
                              "package; after an update restart the service: sudo systemctl restart srs-burnerd.service", sv->msg);
        so_t(o, C_ORANGE, b); so_par(o);
    } else if (sv->state == GSD_BAD) {
        so_t(o, C_ORANGE, sv->msg[0] ? sv->msg : "SRS's GPU service gave no usable answer."); so_par(o);
    } else if (sv->state == GSD_RUNNING) {
        if (sv->version[0] && strcmp(sv->version, SRS_VERSION)) {
            snprintf(b, sizeof b, "The GPU service is from SRS %s; this window is SRS %s. After an update restart the service: "
                                  "sudo systemctl restart srs-burnerd.service", sv->version, SRS_VERSION);
            so_t(o, C_ORANGE, b); so_par(o);
        }
        if (!g->svc) so_note(o, "SRS's GPU service has no controls for this card.");
        if (strcmp(sv->mode, "tuning") && sv->locked[0]) { so_t(o, C_ORANGE, sv->locked); so_par(o); }
        so_note(o, "Find a safe undervolt, Find a safe overclock, Find best efficiency, Find best VRAM speed and profiles are on the SRS Burner tab, and every change they make goes through this service.");
    }
    so_par(o);
}

void gtune_render(srs_out *o, const gtune_status *st, int idx)
{
    int i;
    so_siv_header(o, "SRS Burner (GPU Tuning) - status: what the card is set to (this report changes nothing)");
    if (!st->ngpu) {
        static const int tabs[] = { 250 };
        so_tabs(o, tabs, 1);
        if (st->testmode) so_note(o, "Test mode: the real graphics card, SRS's GPU service and LACT are not read.");
        else so_note(o, "No graphics card found (nothing under /sys/class/drm with a PCI device).");
        so_par(o);
        render_programs(o, st);
        return;
    }
    for (i = 0; i < st->ngpu; i++) if (idx < 0 || idx == i) render_card(o, st, i);
    if (idx >= 0 && st->ngpu > 1) {
        char b[160];
        snprintf(b, sizeof b, "%d more graphics card%s: --all shows every card, --pci ADDR one of them.", st->ngpu - 1, st->ngpu == 2 ? "" : "s");
        so_note(o, b);
    }
    so_board_footer(o);
}

void gtune_section(srs_out *o)
{
    gtune_status *st = calloc(1, sizeof *st);
    if (!st) return;
    gtune_read(st, 0);
    gtune_render(o, st, -1);
    free(st);
}

/* ------------------------------------------------------------------ JSON ("gpu-tune status --json") */
static void j_str(FILE *f, const char *s) { srs_json_str(f, s); }   /* always valid JSON, see core.c */
static void j_int(FILE *f, const char *k, int v) { if (v == GTN_NONE) fprintf(f, "\"%s\":null", k); else fprintf(f, "\"%s\":%d", k, v); }
static void j_pair(FILE *f, const char *k, int a, int b) { if (a == GTN_NONE || b == GTN_NONE) fprintf(f, "\"%s\":null", k); else fprintf(f, "\"%s\":[%d,%d]", k, a, b); }
static void j_dbl(FILE *f, const char *k, double v) { if (v < 0) fprintf(f, "\"%s\":null", k); else fprintf(f, "\"%s\":%.0f", k, v); }
static void j_kstr(FILE *f, const char *k, const char *s) { fprintf(f, "\"%s\":", k); if (s && *s) j_str(f, s); else fputs("null", f); }

static void json_card(FILE *f, const gtune_status *st, int idx)
{
    static const char *const dstate[] = { "not-running", "not-answering", "not-allowed", "no-answer", "unusable-version", "running", "not-checked" };
    const gtune_gpu *g = &st->gpu[idx];
    const gtune_svc *sv = &st->svc;
    const gtune_lact *L = &st->lact;
    char why[400];
    size_t k;
    int can = gtune_can_write(st, idx, why, sizeof why), first = 1, od = g->od == 1;
    fputs("{\"gpu\":{", f);
    j_kstr(f, "name", g->name); fputc(',', f);
    j_kstr(f, "pci", g->pci); fputc(',', f);
    j_kstr(f, "driver", g->driver); fputc(',', f);
    j_kstr(f, "card", g->card);
    fprintf(f, ",\"vendor\":\"%s\",\"asleep\":%s,\"overdrive\":\"%s\",\"backend\":%s", g->vendor, g->asleep ? "true" : "false",
            g->od == 1 ? "offsets" : g->od == 2 ? "older-table" : g->od == -1 ? "not-readable" : "none",   /* offsets: a voltage offset */
            g->svc && od ? "\"srs-burnerd-amd\"" : g->svc && g->nv == 1 ? "\"srs-burnerd-nvidia\"" : "null");
    fputs("},\"now\":{", f);
    j_int(f, "voltage_offset_mv", g->vo_mv); fputc(',', f);
    j_int(f, "sclk_offset_mhz", g->sclk_off_mhz); fputc(',', f);
    j_int(f, "sclk_max_mhz", g->sclk_max_mhz); fputc(',', f);
    j_int(f, "mclk_max_mhz", g->mclk_max_mhz); fputc(',', f);
    j_int(f, "power_cap_w", g->cap_w);
    fputs("},\"live\":{", f);
    j_dbl(f, "edge_c", g->edge_c); fputc(',', f);
    j_dbl(f, "junction_c", g->junction_c); fputc(',', f);
    j_dbl(f, "power_w", g->power_w); fputc(',', f);
    j_dbl(f, "clock_mhz", g->clock_mhz); fputc(',', f);
    j_dbl(f, "vddgfx_mv", g->vddgfx_mv); fputc(',', f);
    j_dbl(f, "fan_rpm", g->fan_rpm);
    fputs("},\"ranges\":{", f);
    j_pair(f, "voltage_offset_mv", g->r_vo[0], g->r_vo[1]); fputc(',', f);
    j_pair(f, "sclk_offset_mhz", g->r_sclk[0], g->r_sclk[1]); fputc(',', f);
    j_pair(f, "sclk_mhz", g->r_sclk_abs[0], g->r_sclk_abs[1]); fputc(',', f);
    j_pair(f, "mclk_mhz", g->r_mclk[0], g->r_mclk[1]); fputc(',', f);
    j_pair(f, "power_cap_w", g->cap_min_w, g->cap_max_w); fputc(',', f);
    j_int(f, "power_cap_default_w", g->cap_default_w);
    /* the limits come from SRS's GPU service; without it they are null (never a guess) */
    fputs("},\"limits\":{", f);
    j_int(f, "voltage_floor_mv", g->svc_floor_mv); fputc(',', f);
    j_kstr(f, "voltage_floor_source", g->svc_floor_mv != GTN_NONE ? g->svc_floor_source : ""); fputc(',', f);
    j_int(f, "suggest_floor_mv", g->svc_suggest_floor_mv); fputc(',', f);
    j_int(f, "sclk_ceiling_mhz", g->svc_ceiling_mhz); fputc(',', f);
    j_kstr(f, "sclk_ceiling_source", g->svc_ceiling_mhz != GTN_NONE ? g->svc_ceiling_source : ""); fputc(',', f);
    j_int(f, "sclk_suggested_cap_mhz", g->svc_suggest_cap_mhz);
    fputs("},\"nvidia\":", f);   /* (3.0, untested on real cards: from SRS's GPU service only) */
    if (gtune_is_nvidia(g)) {
        fprintf(f, "{\"untested\":true,\"nvml\":\"%s\",", g->nv == 1 ? "ok" : g->nv < 0 ? "unavailable" : "not-known");
        j_kstr(f, "why", g->nv_why); fputc(',', f);
        j_int(f, "core_offset_mhz", g->nv_core); fputc(',', f);
        j_pair(f, "core_offset_range_mhz", g->nv_r_core[0], g->nv_r_core[1]); fputc(',', f);
        j_int(f, "memory_offset_mhz", g->nv_mem); fputc(',', f);
        j_pair(f, "memory_offset_range_mhz", g->nv_r_mem[0], g->nv_r_mem[1]); fputc(',', f);
        j_pair(f, "supported_core_clocks_mhz", g->nv_clk[0], g->nv_clk[1]); fputc(',', f);
        j_pair(f, "srs_core_lock_mhz", g->nv_lock[0], g->nv_lock[1]); fputc(',', f);
        j_int(f, "core_offset_ceiling_mhz", g->nv_core_ceiling); fputc(',', f);
        j_int(f, "core_offset_suggested_cap_mhz", g->nv_core_cap); fputc(',', f);
        j_int(f, "memory_offset_ceiling_mhz", g->nv_mem_ceiling);
        fputs(",\"power_ceiling\":\"factory\",\"curve\":\"read only\"}", f);
    } else fputs("null", f);
    fprintf(f, ",\"service\":{\"installed\":%s,", sv->installed ? "true" : "false");
    j_kstr(f, "program", sv->program);
    fprintf(f, ",\"state\":\"%s\",", dstate[sv->state >= 0 && sv->state <= GSD_UNCHECKED ? sv->state : GSD_BAD]);
    j_kstr(f, "version", sv->version); fputc(',', f);
    j_kstr(f, "build", sv->build); fputc(',', f);
    j_kstr(f, "mode", sv->mode); fputc(',', f);
    if (sv->proto_major == GTN_NONE) fputs("\"protocol\":null,", f);
    else fprintf(f, "\"protocol\":\"%d.%d\",", sv->proto_major, sv->proto_minor == GTN_NONE ? 0 : sv->proto_minor);
    j_kstr(f, "message", sv->msg); fputc(',', f);
    j_kstr(f, "code", sv->code);
    fprintf(f, ",\"test_build\":%s,\"serves_this_card\":%s,\"missing_capabilities\":[", sv->test_build ? "true" : "false", g->svc ? "true" : "false");
    for (k = 0; k < sizeof svc_needs / sizeof svc_needs[0]; k++)
        if (missing_for(sv, g, k)) { fprintf(f, "%s\"%s\"", first ? "" : ",", svc_needs[k].cap); first = 0; }
    fprintf(f, "]},\"lact\":{\"running\":%s,", L->running ? "true" : "false");
    j_kstr(f, "active_profile", L->has_profile ? L->profile : ""); fputc(',', f);
    if (g->lact_have) {
        fputs("\"active_values\":{", f);
        j_int(f, "voltage_offset_mv", g->lact_vo); fputc(',', f);
        j_int(f, "sclk_offset_mhz", g->lact_sclk); fputc(',', f);
        j_int(f, "mclk_max_mhz", g->lact_mclk_max); fputc(',', f);
        j_int(f, "power_cap_w", g->lact_cap_w);
        fputs("},", f);
    } else fputs("\"active_values\":null,", f);
    fprintf(f, "\"matches_card\":%s,", g->lact_matches == 1 ? "true" : g->lact_matches == 0 ? "false" : "null");
    j_kstr(f, "config_sha256", L->config_read ? L->sha256 : "");
    fprintf(f, ",\"changed_since_srs_change\":%s,", L->changed ? "true" : "false");
    j_kstr(f, "backup", L->backup);
    /* 3.0 phase 5: as SRS's GPU service reports them */
    fputs("},\"how_it_was\":", f);
    if (g->svc_start_known) {
        fputc('{', f);
        j_int(f, "voltage_offset_mv", g->svc_start[GTV_VO]); fputc(',', f);
        j_int(f, "sclk_offset_mhz", g->svc_start[GTV_SCLK]); fputc(',', f);
        j_int(f, "mclk_max_mhz", g->svc_start[GTV_MCLK]); fputc(',', f);
        j_int(f, "power_cap_w", g->svc_start[GTV_POWER]);
        fputc('}', f);
    } else fputs("null", f);
    fputs(",\"session\":", f);
    if (sv->sess_have && !strcmp(sv->sess_pci, g->pci)) {
        fputs("{\"state\":", f); j_str(f, sv->sess_state);
        fprintf(f, ",\"yours\":%s,", sv->sess_yours ? "true" : "false");
        j_int(f, "owner_uid", sv->sess_owner); fputc(',', f);
        j_int(f, "age_s", sv->sess_age_s); fputc(',', f);
        j_int(f, "return_in_s", sv->sess_return_in_s);
        fprintf(f, ",\"auto_return\":%s,\"override_lact\":%s,", sv->sess_auto_return ? "true" : "false", sv->sess_override ? "true" : "false");
        j_int(f, "return_tries", sv->sess_tries); fputc(',', f);
        fprintf(f, "\"return_postponed\":%s,", sv->sess_postponed ? "true" : "false");
        j_kstr(f, "return_waits_for", sv->sess_wait_why);
        fputc('}', f);
    } else fputs("null", f);
    fputs(",\"auto_return\":", f);
    if (g->svc_auto_return[0]) { j_str(f, g->svc_auto_return); fputc(',', f); j_kstr(f, "auto_return_why", g->svc_auto_why); }
    else fputs("null,\"auto_return_why\":null", f);
    fputs(",\"last_return\":", f);
    if (sv->ret_have && !strcmp(sv->ret_pci, g->pci)) {
        fprintf(f, "{\"ok\":%s,", sv->ret_ok ? "true" : "false");
        j_int(f, "ago_s", sv->ret_ago_s);
        fputs(",\"message\":", f); j_str(f, sv->ret_msg);
        fputc('}', f);
    } else fputs("null", f);
    fprintf(f, ",\"reset_watch\":{\"listening\":%s,", sv->rw_listening ? "true" : "false");
    j_kstr(f, "source", sv->rw_source); fputc(',', f);
    j_kstr(f, "why_not", sv->rw_listening ? "" : sv->rw_why);
    fprintf(f, ",\"events_seen\":%ld,\"resets\":%ld,\"events_lost\":%ld,\"writes_wait_s\":%d", sv->rw_seen, sv->rw_resets, sv->rw_lost, g->svc_reset_wait_s);
    fprintf(f, "},\"can_write\":%s,\"why_not\":", can ? "true" : "false");
    j_str(f, why);
    {
        char bd[300];
        int m = gtune_badge(st, idx, bd, sizeof bd);
        fprintf(f, ",\"modified_from_stock\":%s,\"badge\":", m > 0 ? "true" : m == 0 ? "false" : "null");
        j_str(f, bd);
        fprintf(f, ",\"agreement_accepted\":%s", gtune_agreement_get(NULL, 0) ? "true" : "false");
    }
    fputc('}', f);
}

void gtune_json(FILE *f, const gtune_status *st, int idx)
{
    int i, first = 1;
    if (idx >= 0) { json_card(f, st, idx); fputc('\n', f); return; }
    fputc('[', f);
    for (i = 0; i < st->ngpu; i++) { if (!first) fputc(',', f); first = 0; json_card(f, st, i); }
    fputs("]\n", f);
}

/* ------------------------------------------------------------------ "burner plan": what the service would write */
/* the limits a check is made with: the service's own (the truth while it runs), else its file, else the defaults.
   1 = no usable limits (why): every change is refused */
static int plan_limits(const gtune_status *st, const gtune_gpu *u, bp_limits *Lp, char *why, size_t wn, const char **from)
{
    bp_limits L;
    char lpath[300], *txt;
    int locked = 0;
    const char *lim_from = "the defaults (the service was not asked and has no limits file)";
    if (wn) why[0] = 0;
    bp_limits_default(&L);
    if (st->svc.state == GSD_RUNNING && u->svc && u->svc_floor_mv != GTN_NONE && u->svc_ceiling_mhz != GTN_NONE) {
        L.floor_mv = u->svc_floor_mv;
        L.ceiling_mhz = u->svc_ceiling_mhz;
        if (u->svc_suggest_cap_mhz != GTN_NONE) L.suggested_cap_mhz = u->svc_suggest_cap_mhz;
        if (u->svc_suggest_floor_mv != GTN_NONE) L.suggested_floor_mv = u->svc_suggest_floor_mv;
        snprintf(L.floor_source, sizeof L.floor_source, "%s", u->svc_floor_source[0] ? u->svc_floor_source : "default");
        snprintf(L.ceiling_source, sizeof L.ceiling_source, "%s", u->svc_ceiling_source[0] ? u->svc_ceiling_source : "default");
        L.allow_lact_override = u->svc_allow_lact;
        lim_from = "SRS's GPU service";
    } else if (st->svc.state == GSD_RUNNING && u->svc && u->svc_limits_error[0]) {
        locked = 1;
        snprintf(why, wn, "%s", u->svc_limits_error);
        lim_from = "none: the service's limits file cannot be used";
    } else if ((txt = t_slurp(t_path(lpath, sizeof lpath, "/etc/srs-burner/limits.conf"), 8192, NULL, NULL))) {
        if (bp_limits_parse(txt, &L, why, wn)) { locked = 1; lim_from = "none: /etc/srs-burner/limits.conf cannot be used"; }
        else lim_from = "/etc/srs-burner/limits.conf (the service was not asked)";
        free(txt);
    }
    *Lp = L;
    if (from) *from = lim_from;
    return locked;
}

int gtune_limits_now(const gtune_status *st, int idx, bp_limits *L, char *why, size_t wn, const char **from)
{
    static gtune_gpu none;
    return plan_limits(st, st && idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : &none, L, why, wn, from);
}

int gtune_limit_argv(const char *pkexec, const char *program, int which, int value, int risk, char *spec, size_t sn,
                     const char **argv, size_t max)
{
    size_t n = 0;
    int dflt;
    if (sn) spec[0] = 0;
    if (max < 7 || sn < 40 || !program || program[0] != '/' || (pkexec && pkexec[0] != '/')) return -1;
    if (which == BP_LIM_FLOOR) { if (value > 0 || value < BP_LOWEST_FLOOR_MV) return -1; dflt = value == BP_DEFAULT_FLOOR_MV; }
    else if (which == BP_LIM_CEILING) { if (value < 0 || value > BP_HIGHEST_CEILING_MHZ) return -1; dflt = value == BP_DEFAULT_CEILING_MHZ; }
    else if (which == BP_LIM_LACT) { if (value != 0 && value != 1) return -1; dflt = value == 0; }
    else return -1;
    if (bp_limit_loosens(which, value) && !risk) return -2;   /* the typed confirmation first: nothing is sent without it */
    if (dflt) snprintf(spec, sn, "%s=default", bp_limit_names[which]);
    else snprintf(spec, sn, "%s=%d", bp_limit_names[which], value);
    if (pkexec) argv[n++] = pkexec;
    argv[n++] = program;
    argv[n++] = "--set-limit";
    argv[n++] = spec;
    if (bp_limit_loosens(which, value)) argv[n++] = "--i-accept-the-risk";
    argv[n] = NULL;
    return (int)n;
}

/* the last line of a text that is not blank ("" = none) */
static void last_line(const char *t, char *b, size_t n)
{
    const char *e, *s;
    if (n) b[0] = 0;
    if (!t) return;
    e = t + strlen(t);
    while (e > t && isspace((unsigned char)e[-1])) e--;
    for (s = e; s > t && s[-1] != '\n'; s--) { }
    snprintf(b, n, "%.*s", (int)(e - s), s);
}

int gtune_limit_result(int exit, int via_pkexec, const char *out, const char *err, char *b, size_t n)
{
    char lo[600], le[600];
    last_line(out, lo, sizeof lo);
    last_line(err, le, sizeof le);
    if (exit == 0) { snprintf(b, n, "changed: %s", lo[0] ? lo : "srs-burnerd said nothing more"); return 0; }
    if (via_pkexec && (exit == 126 || exit == 127)) { snprintf(b, n, "not changed: the administrator password was not given"); return 1; }
    if (exit < 0) { snprintf(b, n, "not changed: %s could not be started", via_pkexec ? "pkexec" : "srs-burnerd"); return 1; }
    snprintf(b, n, "not changed (srs-burnerd ended with %d): %s", exit, le[0] ? le : lo[0] ? lo : "it gave no reason");
    return 1;
}

static void plan_val(char *b, size_t n, int v, const char *unit, int sign) { val(b, n, v, unit, sign); }

/* 3.0, NVIDIA (untested on real cards): the card as the service read it through NVML, in the planner's own form */
static void nv_card_of(const gtune_gpu *u, bc_card *c)
{
    memset(c, 0, sizeof *c);
    bc_nv_clear(c);
    snprintf(c->card, sizeof c->card, "%s", u->card);
    snprintf(c->pci, sizeof c->pci, "%s", u->pci);
    snprintf(c->driver, sizeof c->driver, "%s", u->driver);
    c->vendor = "nvidia";
    c->vendor_id = u->vendor_id; c->device_id = u->device_id; c->sub_vendor = u->sub_vendor; c->sub_device = u->sub_device;
    c->asleep = u->asleep;
    c->vo_mv = c->sclk_off_mhz = c->mclk_max_mhz = c->mclk_min_mhz = c->sclk_max_mhz = c->sclk_min_mhz = BC_NONE;
    c->r_vo[0] = c->r_vo[1] = c->r_sclk[0] = c->r_sclk[1] = c->r_mclk[0] = c->r_mclk[1] = c->r_sclk_abs[0] = c->r_sclk_abs[1] = BC_NONE;
    c->nv = u->nv;
    snprintf(c->nv_why, sizeof c->nv_why, "%s", u->nv_why[0] ? u->nv_why : u->nv ? "" : "SRS's GPU service was not asked (it is not running?)");
    c->nv_core_off = u->nv_core; c->nv_r_core[0] = u->nv_r_core[0]; c->nv_r_core[1] = u->nv_r_core[1];
    c->nv_mem_off = u->nv_mem; c->nv_r_mem[0] = u->nv_r_mem[0]; c->nv_r_mem[1] = u->nv_r_mem[1];
    c->nv_clk_min = u->nv_clk[0]; c->nv_clk_max = u->nv_clk[1];
    c->nv_lock_min = u->nv_lock[0]; c->nv_lock_max = u->nv_lock[1];
    c->cap_w = u->cap_w; c->cap_min_w = u->cap_min_w; c->cap_max_w = u->cap_max_w; c->cap_default_w = u->cap_default_w;
    c->edge_c = c->junction_c = c->power_w = c->clock_mhz = c->vddgfx_mv = c->fan_rpm = -1;
    c->cap_uw = -1;
}

static int nv_plan_show(FILE *f, int json, const gtune_status *st, const gtune_gpu *u, const bp_want *w)
{
    bc_card c;
    bp_limits L;
    bn_limits N;
    bn_plan p;
    const char *code = NULL, *lim_from;
    char msg[1200], why[300], t[120], tool[80];
    int i, rc, lact = bc_lact_running(t_root()), locked;
    nv_card_of(u, &c);
    locked = plan_limits(st, u, &L, why, sizeof why, &lim_from);
    bn_limits_of(&L, &N);
    rc = bn_make(&c, &L, w, lact, &p, &code, msg, sizeof msg);
    if (!rc && !stat(t_path(t, sizeof t, "/run/tux-burnerd.sock"), &(struct stat){ 0 })) {
        rc = -1; code = "other-service";
        snprintf(msg, sizeof msg, "Tux Burner's service (tux-burnerd) is running too; the service refuses every change while it runs. "
                                  "Switch it off with Switch them off... on the SRS Burner tab's Try a setting page (its files are kept)");
    }
    if (!rc && bc_nv_tool_running(t_root(), tool, sizeof tool)) {
        rc = -1; code = "other-service";
        snprintf(msg, sizeof msg, "%s", tool[0] ? tool : "the list of running programs cannot be read");
        snprintf(msg + strlen(msg), sizeof msg - strlen(msg), "%s; the service refuses every change then", tool[0] ? " is running" : "");
    }
    if (!rc && locked) { rc = -1; code = "bad-limits"; snprintf(msg, sizeof msg, "the service refuses every change: %s", why); }
    if (!rc && st->svc.state == GSD_RUNNING && strcmp(st->svc.mode, "tuning")) {
        rc = -1; code = st->svc.locked_code[0] ? st->svc.locked_code : "locked";
        snprintf(msg, sizeof msg, "the checks pass, but the service refuses every change now: %s", st->svc.locked[0] ? st->svc.locked : "changes are locked");
    }
    if (json) {
        fputs("{\"nothing_written\":true,\"vendor\":\"nvidia\",\"untested\":true,", f);
        j_kstr(f, "card", u->card); fputc(',', f);
        j_kstr(f, "pci", u->pci); fputc(',', f);
        fprintf(f, "\"lact_running\":%s,\"limits\":{\"core_offset_ceiling_mhz\":%d,\"core_offset_suggested_cap_mhz\":%d,\"memory_offset_ceiling_mhz\":%d,"
                   "\"power_ceiling\":\"factory\"},\"refused\":", lact ? "true" : "false", N.core_ceiling, N.core_cap, N.mem_ceiling);
        if (rc) { fputs("{", f); j_kstr(f, "code", code); fputc(',', f); j_kstr(f, "error", msg); fputs("}", f); }
        else fputs("null", f);
        fputs(",\"calls\":[", f);
        for (i = 0; !rc && i < p.n; i++) { bn_op_text(&p.op[i], t, sizeof t); fprintf(f, "%s", i ? "," : ""); j_str(f, t); }
        fputs("],", f);
        j_kstr(f, "note", rc ? "" : p.note);
        fputs("}\n", f);
    } else {
        srs_out o;
        so_text_init(&o, f);
        so_siv_header(&o, "SRS Burner plan - NOTHING IS WRITTEN (this only shows what SRS's GPU service would do)");
        so_kvf(&o, "Card", C_VALUE, "%s, %s, PCI %s (NVIDIA)", u->name, u->card, u->pci);
        so_kv(&o, "NVIDIA Support", C_ORANGE, "UNTESTED on real cards (no NVIDIA card was ever used); please report what you see");
        so_kvf(&o, "Limits", C_VALUE, "core clock offset up to %+d MHz (typed number past %+d MHz), memory clock offset up to %+d MHz, power "
               "limit never above factory%s", N.core_ceiling, N.core_cap, N.mem_ceiling, u->cap_default_w != GTN_NONE ? "" : " (not reported)");
        so_kv(&o, "LACT", lact ? C_ORANGE : C_VALUE, lact ? "running: the service refuses a change unless --override-lact (a test only)" : "not running");
        so_par(&o);
        if (rc) { so_t(&o, C_ORANGE, "The service would REFUSE this:"); so_par(&o); so_t(&o, C_DEF, msg); so_par(&o); }
        else if (!p.n) { so_t(&o, C_DEF, p.note[0] ? p.note : "nothing to write"); so_par(&o); }
        else {
            so_t(&o, C_DEF, "The service would ask NVIDIA's driver (NVML), in this order:");
            so_par(&o);
            for (i = 0; i < p.n; i++) { bn_op_text(&p.op[i], t, sizeof t); snprintf(msg, sizeof msg, "  %d. %s", i + 1, t); so_m(&o, C_VALUE, msg); so_par(&o); }
            so_t(&o, C_DEF, "Then it reads the offsets and the power limit back. A clock lock cannot be read back (NVML has no call for it). If a "
                            "value does not read as written, it puts the earlier values back (never one outside its limits) and says so.");
            so_par(&o);
            if (p.note[0]) { so_note(&o, p.note); so_par(&o); }
        }
        so_note(&o, "This command changes nothing. To make a change: sysreport-search burner apply (the same values; it shows a warning "
                    "for every change and asks first), or Try a setting on the SRS Burner tab.");
    }
    return rc ? 1 : 0;
}

int gtune_plan(FILE *f, int json, const char *pci, const bp_want *w, int wake)
{
    gtune_status *st = calloc(1, sizeof *st);
    bc_card cards[BC_MAXGPU], *g = NULL;
    bp_limits L;
    bp_plan p;
    const char *code = NULL, *lim_from = "the defaults (the service was not asked and has no limits file)";
    char msg[1200], why[300], path[300], b1[40], b2[40];
    int n, i, idx, lact, rc, locked = 0, keep = 0;
    char keepmsg[800] = "";
    const gtune_gpu *u;
    if (!st) return 2;
    gtune_read_pci(st, wake, pci);
    idx = pci && pci[0] ? gtune_find_pci(st, pci) : gtune_pick(st);
    if (idx < 0) {
        fprintf(stderr, "burner plan: %s\n", pci && pci[0] ? "no graphics card at that PCI address (see gpu-tune status --all)" : "no graphics card found");
        free(st);
        return 2;
    }
    u = &st->gpu[idx];
    if (gtune_is_nvidia(u)) { rc = nv_plan_show(f, json, st, u, w); free(st); return rc; }   /* (3.0) through the service's NVML values */
    n = bc_cards_wake(t_root(), cards, BC_MAXGPU, wake, u->pci);   /* (the picked card only is woken) */
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, u->pci)) g = &cards[i];
    if (!g) { fprintf(stderr, "burner plan: the card at PCI %s could not be read again\n", u->pci); free(st); return 2; }
    {   /* the service's own sleep test for a write: only "active" counts as awake (also unreadable = asleep) */
        bc_card_dirs d;
        if (bc_open_dirs(t_root(), g, &d)) g->asleep = 1;
        else { if (bc_dirs_asleep(&d)) g->asleep = 1; bc_close_dirs(&d); }
    }
    locked = plan_limits(st, u, &L, why, sizeof why, &lim_from);
    lact = bc_lact_running(t_root());
    rc = bp_make(g, &L, w, lact, &p, &code, msg, sizeof msg);
    if (!rc && w->reset && (keep = gtune_reset_keeps_fan(st, idx))) {
        /* 3.0 RTM final fixes (p1-F7): the service's own rule (burnerd_write.c) - while LACT or CoolerControl controls the
           fan, no driver reset ("r", it resets the fan too): the offsets line by line, one commit, the factory power limit */
        bp_plan k = p;
        int j;
        k.n = 0;
        k.nc = 0;
        if (g->vo_mv != BC_NONE && g->r_vo[0] != BC_NONE && g->r_vo[0] <= 0 && g->r_vo[1] >= 0) { snprintf(k.w[k.n].text, sizeof k.w[k.n].text, "vo 0"); k.w[k.n++].file = BPF_OD; }
        if (g->sclk_off_mhz != BC_NONE && g->r_sclk[0] != BC_NONE && g->r_sclk[0] <= 0 && g->r_sclk[1] >= 0) { snprintf(k.w[k.n].text, sizeof k.w[k.n].text, "s 0"); k.w[k.n++].file = BPF_OD; }
        if (k.n) { snprintf(k.w[k.n].text, sizeof k.w[k.n].text, "c"); k.w[k.n++].file = BPF_OD; }
        for (j = 0; j < p.n; j++) if (p.w[j].file == BPF_POWER && k.n < BP_MAX_WRITES) k.w[k.n++] = p.w[j];
        k.note[0] = 0;
        snprintf(keepmsg, sizeof keepmsg, "%s controls this card's fan, so the driver's own reset (\"r\", which resets the fan too) is not used: the "
                 "voltage and core clock offsets are set back line by line and the factory power limit is written. The fan and the memory "
                 "clock (on RDNA 3 cards also the lowest and highest core clock) are not written (on Linux before 7.3.9 the commit can "
                 "still put the memory clock back to factory while the driver's file shows the old value). To reset them too: quit %s (and turn "
                 "its service off), then use sysreport-search burner restore stock again. The commit sends the driver's table as it "
                 "is, so the service refuses (fan-staged) while that table holds fan values SRS cannot vouch for.", keep == 1 ? "LACT" : "CoolerControl",
                 keep == 1 ? "LACT" : "CoolerControl");
        p = k;
    }
    {   /* the service's other refusal that does not depend on the values: another GPU service (burnerd_write.c) */
        struct stat sb;
        char tp[300];
        if (!rc && !stat(t_path(tp, sizeof tp, "/run/tux-burnerd.sock"), &sb)) {
            rc = -1;
            code = "other-service";
            snprintf(msg, sizeof msg, "Tux Burner's service (tux-burnerd) is running too; the service refuses every change while it runs. "
                                      "SRS 3.0 replaces Tux Burner: switch it off with Switch them off... on the SRS Burner tab's Try a setting "
                                      "page (its files are kept), or: sudo systemctl disable --now tux-burnerd.service");
        } else if (!rc && bc_corectrl_running(t_root())) {
            int cc = bc_corectrl_running(t_root());
            rc = -1;
            code = "other-service";
            if (cc < 0) snprintf(msg, sizeof msg, "the list of running programs (/proc) cannot be read, so SRS cannot tell whether CoreCtrl's helper "
                                                  "runs; the service refuses every change then");
            else snprintf(msg, sizeof msg, "CoreCtrl's helper is running; the service refuses every change while it runs. Quit CoreCtrl first");
        }
    }
    if (!rc && locked) { rc = -1; code = "bad-limits"; snprintf(msg, sizeof msg, "the service refuses every change: %s", why); }
    if (!rc && st->svc.state == GSD_RUNNING && strcmp(st->svc.mode, "tuning")) {
        rc = -1;
        code = st->svc.locked_code[0] ? st->svc.locked_code : "locked";
        snprintf(msg, sizeof msg, "the checks pass, but the service refuses every change now: %s", st->svc.locked[0] ? st->svc.locked : "changes are locked");
    }
    if (json) {
        fputs("{\"nothing_written\":true,", f);
        j_kstr(f, "card", g->card); fputc(',', f);
        j_kstr(f, "pci", g->pci); fputc(',', f);
        fprintf(f, "\"lact_running\":%s,\"service\":", lact ? "true" : "false");
        j_str(f, st->svc.state == GSD_RUNNING ? (strcmp(st->svc.mode, "tuning") ? "running, changes locked" : "running, changes allowed") : "not asked or not running");
        fputs(",\"limits\":{", f);
        fprintf(f, "\"voltage_floor_mv\":%d,\"sclk_ceiling_mhz\":%d,\"sclk_suggested_cap_mhz\":%d,\"suggested_floor_mv\":%d,", L.floor_mv, L.ceiling_mhz, L.suggested_cap_mhz, L.suggested_floor_mv);
        j_kstr(f, "from", lim_from);
        fputs("},\"refused\":", f);
        if (rc) { fputs("{", f); j_kstr(f, "code", code); fputc(',', f); j_kstr(f, "error", msg); fputs("}", f); }
        else fputs("null", f);
        fputs(",\"writes\":[", f);
        for (i = 0; !rc && i < p.n; i++) {
            if (p.w[i].file == BPF_OD) snprintf(path, sizeof path, "/sys/class/drm/%s/device/pp_od_clk_voltage", g->card);
            else snprintf(path, sizeof path, "/sys/class/drm/%s/device/hwmon/%s/power1_cap", g->card, g->hwmon);
            fprintf(f, "%s{", i ? "," : "");
            j_kstr(f, "file", path); fputc(',', f);
            j_kstr(f, "text", p.w[i].text);
            fputs("}", f);
        }
        fputs("],\"also_committed\":{", f);
        for (i = 0; !rc && i < p.nc; i++) { fprintf(f, "%s", i ? "," : ""); j_int(f, p.carry[i].key, p.carry[i].value); }
        fputs("},", f);
        j_kstr(f, "note", rc ? "" : p.note);
        fputs(",\"fan_left_as_is\":", f);   /* (p1-F7) why the fan and the memory clock stay as they are, or null */
        if (!rc && keepmsg[0]) j_str(f, keepmsg); else fputs("null", f);
        fputs("}\n", f);
    } else {
        srs_out o;
        so_text_init(&o, f);
        so_siv_header(&o, "SRS Burner plan - NOTHING IS WRITTEN (this only shows what SRS's GPU service would do)");
        so_kvf(&o, "Card", C_VALUE, "%s, %s, PCI %s", u->name, g->card, g->pci);
        so_kv(&o, "GPU Service", C_VALUE, st->svc.state == GSD_RUNNING ? (strcmp(st->svc.mode, "tuning") ? "running, changes locked" : "running, changes allowed")
                                                                       : "not asked or not running (the plan uses the same checks the service uses)");
        so_kv(&o, "LACT", lact ? C_ORANGE : C_VALUE, lact ? "running: the service refuses a change unless --override-lact (a test only)" : "not running");
        so_kvf(&o, "Limits", C_VALUE, "voltage floor %d mV (%s), core clock ceiling %+d MHz (%s), suggested cap %+d MHz; from %s",
               L.floor_mv, L.floor_source, L.ceiling_mhz, L.ceiling_source, L.suggested_cap_mhz, lim_from);
        if (g->cap_max_w != BC_NONE)
            so_kvf(&o, "Power Ceiling", C_VALUE, "never above the card's own maximum, %d W%s", g->cap_max_w,
                   g->cap_default_w != BC_NONE ? "" : " (the factory limit is not reported)");
        if (w->reset) so_kv(&o, "Asked", C_VALUE, "back to factory settings");
        if (w->has_mclk) { plan_val(b1, sizeof b1, w->mclk_max_mhz, "MHz", 0); plan_val(b2, sizeof b2, g->mclk_max_mhz, "MHz", 0); so_kvf(&o, "Memory Clock", C_VALUE, "%s (now %s)", b1, b2); }
        if (w->has_sclk) { plan_val(b1, sizeof b1, w->sclk_off_mhz, "MHz", 1); plan_val(b2, sizeof b2, g->sclk_off_mhz, "MHz", 1); so_kvf(&o, "Core Clock Offset", C_VALUE, "%s (now %s)", b1, b2); }
        if (w->has_vo) { plan_val(b1, sizeof b1, w->vo_mv, "mV", 1); plan_val(b2, sizeof b2, g->vo_mv, "mV", 1); so_kvf(&o, "Voltage Offset", C_VALUE, "%s (now %s)", b1, b2); }
        if (w->has_power) {   /* (RTM review L35: a factory limit the card does not report is said so, never -2147483648 W) */
            char b3[40];
            plan_val(b1, sizeof b1, w->power_w, "W", 0); plan_val(b2, sizeof b2, g->cap_w, "W", 0);
            if (g->cap_default_w != BC_NONE) snprintf(b3, sizeof b3, "%d W", g->cap_default_w); else snprintf(b3, sizeof b3, "not reported");
            so_kvf(&o, "Power Limit", C_VALUE, "%s (now %s, factory %s)", b1, b2, b3);
        }
        so_par(&o);
        if (rc) {
            so_t(&o, C_ORANGE, "The service would REFUSE this:");
            so_par(&o);
            so_t(&o, C_DEF, msg);
            so_par(&o);
        } else if (!p.n) {
            so_t(&o, C_DEF, p.note[0] ? p.note : "nothing to write");
            so_par(&o);
        } else {
            so_t(&o, C_DEF, "The service would write, in this order (the kernel's own commands):");
            so_par(&o);
            for (i = 0; i < p.n; i++) {
                if (p.w[i].file == BPF_OD) snprintf(path, sizeof path, "/sys/class/drm/%s/device/pp_od_clk_voltage", g->card);
                else snprintf(path, sizeof path, "/sys/class/drm/%s/device/hwmon/%s/power1_cap", g->card, g->hwmon);
                snprintf(msg, sizeof msg, "  echo '%s' > %s", p.w[i].text, path);
                so_m(&o, C_VALUE, msg); so_par(&o);
            }
            so_t(&o, C_DEF, "Then it reads every value back. If a value does not read as written, it puts the earlier values back "
                            "(never one outside its limits) and says so. If the commit resets the power limit (older kernels do), it stages "
                            "the values again, writes the earlier limit and commits once more. A power limit is written before the commit, "
                            "never after it: on Linux before 7.3.9 a power limit written after an undervolt could silently drop the undervolt.");
            so_par(&o);
            if (p.nc) {   /* amdgpu's commit sends its whole staged table, not only these values */
                char ct[400];
                bp_carry_text(p.carry, p.nc, ct, sizeof ct);
                snprintf(msg, sizeof msg, "The commit also sends the driver's other values as its table shows them now (all inside SRS's limits; "
                                          "the service checks them again right before it commits): %s.", ct);
                so_t(&o, C_DEF, msg);
                so_par(&o);
            }
            if (p.note[0]) { so_note(&o, p.note); so_par(&o); }
            if (keepmsg[0]) { so_t(&o, C_ORANGE, keepmsg); so_par(&o); }
        }
        if (w->has_power && g->cap_default_w != BC_NONE && w->power_w > g->cap_default_w) {
            so_t(&o, C_ORANGE, "Above the factory power limit: this can overheat or damage the graphics card, its power cables and connectors, "
                               "and the power supply. A PCIe 8-pin cable is rated for 150 W, the slot for 75 W. Warranty may not cover it. "
                               "This is your decision and your responsibility.");
            so_par(&o);
        }
        if (w->has_vo && w->vo_mv < 0)
            so_note(&o, "A lower voltage can make the card unstable: the screen can freeze, programs can crash, the PC can restart and results can be silently wrong."), so_par(&o);
        so_note(&o, "This command changes nothing. To make a change: sysreport-search burner apply (the same values; it shows a warning "
                    "for every change and asks first), or Try a setting on the SRS Burner tab.");
    }
    free(st);
    return rc ? 1 : 0;
}

/* ================================================================== 3.0 phase 4: the agreement, the badge, changes */

/* ------------------------------------------------------------------ the user's agreement (SRSDEF.ini, shared with the GUI) */
#define AGREE_KEY "GPU Tuning Agreement"

static const char *ini_path(char *b, size_t n)
{
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (x && *x == '/') snprintf(b, n, "%s/srs/SRSDEF.ini", x);
    else snprintf(b, n, "%s/.config/srs/SRSDEF.ini", h && *h ? h : ".");
    return b;
}
const char *gtune_ini_path(char *b, size_t n) { return ini_path(b, n); }

/* is line k (leading blanks skipped) the key (not a longer one), and where is its value */
static const char *key_line(const char *k, const char *key)
{
    size_t kl = strlen(key);
    const char *e = k + kl;
    if (strncmp(k, key, kl)) return NULL;
    while (*e == ' ' || *e == '\t') e++;
    return *e == '=' ? e + 1 : NULL;
}

/* "<version>, <date>" or "<version>": the version (digits only, then blanks and a comma or the end), else 0 (3.0 phase 12
   triple check: "01x, z" is no version) */
static int ver_strict(const char *val, char *date, size_t n)
{
    const char *p = val, *q;
    long v = 0;
    while (*p == ' ' || *p == '\t') p++;
    for (q = p; *q >= '0' && *q <= '9' && q - p < 6; q++) v = v * 10 + (*q - '0');
    if (q == p || (*q >= '0' && *q <= '9')) return 0;
    while (*q == ' ' || *q == '\t') q++;
    if (*q && *q != ',') return 0;
    if (*q == ',' && date && n) {
        char d[40] = "";
        sscanf(q + 1, " %39s", d);
        snprintf(date, n, "%s", d);
    }
    return v > 0 ? (int)v : 0;
}

/* "KEY = <version>, <date>" of [SRSDEF]: the version (0 = none), date the date. Whole lines of any length (RTM review
   L37: a line read in 1023-byte pieces had a tail that was looked at as a line of its own) */
static int ver_get(const char *key, char *date, size_t n)
{
    char path[1100], *l = NULL;
    size_t cap = 0;
    FILE *f;
    int in = 0, v = 0;
    if (date && n) date[0] = 0;
    if (!(f = fopen(ini_path(path, sizeof path), "r"))) return 0;
    while (getline(&l, &cap, f) >= 0) {
        char *k = l;
        const char *val;
        l[strcspn(l, "\r\n")] = 0;
        while (*k == ' ' || *k == '\t') k++;
        if (*k == '[') { in = !strncmp(k, "[SRSDEF]", 8); continue; }
        if (in && (val = key_line(k, key))) {
            char d[40] = "";
            v = ver_strict(val, d, sizeof d);
            if (date && n) snprintf(date, n, "%s", v ? d : "");
        }
    }
    free(l);
    fclose(f);
    return v;
}

/* 3.1 (the owner's request): the searches' temperature limit, shared by the four search pages and Quick tune and
   remembered for the user: SRSDEF.ini [SRSDEF] "Search Temperature Limit = C". Missing or not a whole number 50..110:
   the default (BS_DEF_LIMIT_C). A value above 100 is only ever saved after the window's typed confirmation; the runner
   checks it against the card again (gtr_search). */
#define SEARCH_LIMIT_KEY "Search Temperature Limit"
int gtune_search_limit_get(void)
{
    char path[1100], *l = NULL;
    size_t cap = 0;
    FILE *f;
    int in = 0, v = BS_DEF_LIMIT_C;
    if (!(f = fopen(ini_path(path, sizeof path), "r"))) return v;
    while (getline(&l, &cap, f) >= 0) {
        char *k = l;
        const char *val;
        l[strcspn(l, "\r\n")] = 0;
        while (*k == ' ' || *k == '\t') k++;
        if (*k == '[') { in = !strncmp(k, "[SRSDEF]", 8); continue; }
        if (in && (val = key_line(k, SEARCH_LIMIT_KEY))) {
            char *e;
            long n = strtol(val, &e, 10);
            while (*e == ' ') e++;
            v = e != val && !*e && n >= 50 && n <= 110 ? (int)n : BS_DEF_LIMIT_C;
        }
    }
    free(l);
    fclose(f);
    return v;
}
static int ini_write(const char *key, const char *value);
int gtune_search_limit_set(int c)
{
    char b[16];
    if (c < 50 || c > 110) return -1;
    snprintf(b, sizeof b, "%d", c);
    return ini_write(SEARCH_LIMIT_KEY, b);
}

/* "GPU Tuning Agreement = <version>, <date>": read as strictly as the expert key (RTM review L36: "1x, z" or "1.9" counted
   as version 1 = accepted) */
int gtune_agreement_get(char *date, size_t n)
{
    int v = ver_get(AGREE_KEY, date, n);
    if (v != BURNER_AGREEMENT_VERSION && date && n) date[0] = 0;
    return v == BURNER_AGREEMENT_VERSION ? v : 0;   /* an older text counts as not accepted */
}

/* rewrite SRSDEF.ini with the key set to value (NULL = removed); every other line kept as it is. RTM review L37: whole
   lines of any length are copied as they are (no newline put into a long one, no key test on its tail), and the file is
   replaced only when every read and write worked - else the old file stays and -1 */
static int ini_write(const char *key, const char *value);
static int agree_write(const char *value) { return ini_write(AGREE_KEY, value); }
static int ini_write(const char *key, const char *value)
{
    char path[1100], tmp[1200], dir[1100], *l = NULL, *sl;
    size_t cap = 0;
    ssize_t len;
    FILE *f, *o;
    int in = 0, done = 0, seen = 0, fd, bad = 0;
    ini_path(path, sizeof path);
    {   /* 3.0 phase 12 triple check: a settings file that is a symbolic link (or not a plain file) is never replaced */
        struct stat ls;
        if (!lstat(path, &ls) && !S_ISREG(ls.st_mode)) {
            fprintf(stderr, "SRS: %s is %s; SRS does not replace it, so nothing was written. Change the setting \"%s\" by hand in the "
                            "file it points to, or make it a plain file.\n", path, S_ISLNK(ls.st_mode) ? "a symbolic link" : "not a plain file", key);
            return -1;
        }
    }
    snprintf(dir, sizeof dir, "%s", path);
    if ((sl = strrchr(dir, '/'))) {   /* mkdir -p */
        char *q;
        *sl = 0;
        for (q = dir + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(dir, 0755); *q = '/'; }
        mkdir(dir, 0755);
    }
    snprintf(tmp, sizeof tmp, "%s.%ld.tmp", path, (long)getpid());
    if ((fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644)) < 0) return -1;
    if (!(o = fdopen(fd, "w"))) { close(fd); unlink(tmp); return -1; }
    if ((f = fopen(path, "r"))) {
        while ((len = getline(&l, &cap, f)) >= 0) {
            char *k = l;
            while (*k == ' ' || *k == '\t') k++;
            if (*k == '[') {
                if (in && !done && value) { fprintf(o, "%s=%s\n", key, value); done = 1; }
                in = !strncmp(k, "[SRSDEF]", 8);
                seen |= in;
            } else if (in && key_line(k, key)) {
                if (!done && value) fprintf(o, "%s=%s\n", key, value);
                done = 1;
                continue;
            }
            if (len > 0 && fwrite(l, 1, (size_t)len, o) != (size_t)len) bad = 1;
            if (len > 0 && l[len - 1] != '\n') fputc('\n', o);   /* the last line without its newline */
        }
        if (ferror(f)) bad = 1;
        fclose(f);
    } else if (errno != ENOENT) bad = 1;   /* a file that is there but cannot be read is never replaced */
    free(l);
    if (!done && value) {
        if (!seen) fprintf(o, "[SRSDEF]\n");
        fprintf(o, "%s=%s\n", key, value);
    }
    if (fflush(o) || ferror(o)) bad = 1;
    if (fclose(o) || bad || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

int gtune_agreement_set(void)
{
    char v[64];
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(v, sizeof v, "%d, %04d-%02d-%02d", BURNER_AGREEMENT_VERSION, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    return agree_write(v) || gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION ? -1 : 0;
}

int gtune_agreement_withdraw(void) { return agree_write(NULL); }

/* 4.0 (A-T9): the same strict reader and the same careful writer for another key of [SRSDEF] (cpu_tune.c's CPU agreement); nothing about
   the GPU agreement or any other key changes. get: the version of "KEY = V, DATE" (0 = none or not a version), date its day; put: write
   the value (NULL = remove the key), 0 = written, -1 = not */
int gtune_ini_ver_get(const char *key, char *date, size_t n) { return ver_get(key, date, n); }
int gtune_ini_put(const char *key, const char *value)
{
    if (!key || strpbrk(key, "\r\n=[") || (value && strpbrk(value, "\r\n"))) return -1;   /* never a line of its own */
    return ini_write(key, value);
}

/* 3.0: Options > Show expert GPU pages (burner_expert.h): "Expert GPU Pages = <version>, <date>" */
#define EXPERT_KEY "Expert GPU Pages"
int gtune_expert_get(char *date, size_t n) { return ver_get(EXPERT_KEY, date, n) == BE_EXPERT_VERSION ? BE_EXPERT_VERSION : 0; }
int gtune_expert_set(void)
{
    char v[64];
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(v, sizeof v, "%d, %04d-%02d-%02d", BE_EXPERT_VERSION, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    return ini_write(EXPERT_KEY, v) || gtune_expert_get(NULL, 0) != BE_EXPERT_VERSION ? -1 : 0;
}
int gtune_expert_withdraw(void) { return ini_write(EXPERT_KEY, NULL); }

const char *gtune_agreement_par(int i, const char **head)
{
    if (i < 0 || i >= (int)(sizeof burner_agreement / sizeof burner_agreement[0]) || !burner_agreement[i].text) return NULL;
    if (head) *head = burner_agreement[i].head;
    return burner_agreement[i].text;
}

/* ------------------------------------------------------------------ "Modified from stock" */
int gtune_badge(const gtune_status *st, int idx, char *b, size_t n)
{
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    size_t o = 0;
    int mod = 0;
    if (n) b[0] = 0;
#define ADD(...) do { if (o < n) o += (size_t)snprintf(b + o, n - o, __VA_ARGS__); } while (0)
    if (g && !g->asleep && gtune_is_nvidia(g) && g->nv == 1) {   /* (3.0) NVIDIA: NVML's values against factory (offsets 0, the default power limit) */
        if (g->nv_core != GTN_NONE && g->nv_core) { ADD("%sclock %+d MHz", mod ? ", " : "", g->nv_core); mod = 1; }
        if (g->nv_mem != GTN_NONE && g->nv_mem) { ADD("%smemory %+d MHz", mod ? ", " : "", g->nv_mem); mod = 1; }
        if (g->cap_w != GTN_NONE && g->cap_default_w != GTN_NONE && g->cap_w != g->cap_default_w) { ADD("%spower %d W (factory %d W)", mod ? ", " : "", g->cap_w, g->cap_default_w); mod = 1; }
        if (g->nv_lock[0] != GTN_NONE) { ADD("%sclock locked %d .. %d MHz (by SRS)", mod ? ", " : "", g->nv_lock[0], g->nv_lock[1]); mod = 1; }
        if (!mod) snprintf(b, n, "Factory settings");
        return mod;
    }
    if (!g || g->asleep || g->od != 1) {
        snprintf(b, n, "not known (%s)", !g ? "no card" : g->asleep ? "the card is asleep" : gtune_is_nvidia(g) ? "SRS's GPU service cannot read this NVIDIA card" :
                 "no OverDrive table to compare");
        return -1;
    }
    if (g->vo_mv != GTN_NONE && g->vo_mv) { ADD("%svoltage %+d mV", mod ? ", " : "", g->vo_mv); mod = 1; }
    if (g->sclk_off_mhz != GTN_NONE && g->sclk_off_mhz) { ADD("%sclock %+d MHz", mod ? ", " : "", g->sclk_off_mhz); mod = 1; }
    if (g->cap_w != GTN_NONE && g->cap_default_w != GTN_NONE && g->cap_w != g->cap_default_w) {
        ADD("%spower %d W (factory %d W)", mod ? ", " : "", g->cap_w, g->cap_default_w);
        mod = 1;
    }
    if (mod && st->lact.running && g->lact_matches == 1) ADD(" (set by LACT)");
    else if (mod && st->lact.running && g->lact_matches == 0) ADD(" (LACT is running; these are not its saved values)");
    if (!mod) snprintf(b, n, "Factory settings");
#undef ADD
    return mod;
}

int gtune_badge_pci(const char *pci, char *b, size_t n)
{
    gtune_status *st;
    int idx, m;
    if (n) b[0] = 0;
    if (!pci || !*pci || (!t_root()[0] && (getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP")))) return -1;
    if (!(st = calloc(1, sizeof *st))) return -1;
    cards_read(st, 0, NULL);   /* the card's own files and LACT's file only: the GPU service is not asked */
    lact_read(st);
    idx = gtune_find_pci(st, pci);
    m = idx < 0 ? -1 : gtune_badge(st, idx, b, n);
    free(st);
    return m;
}

/* ------------------------------------------------------------------ "how it was" (kept by SRS's GPU service, 3.0 phase 5) */
static void boot_id(char *b, size_t n)
{
    char p[300], *t = t_slurp(t_path(p, sizeof p, "/proc/sys/kernel/random/boot_id"), 64, NULL, NULL);
    snprintf(b, n, "%s", t ? t : "");
    b[strcspn(b, " \r\n")] = 0;
    free(t);
}

int gtune_start_get(const gtune_gpu *g, int v[GTV_N])
{
    int i;
    for (i = 0; i < GTV_N; i++) v[i] = g->svc_start_known ? g->svc_start[i] : GTN_NONE;
    return g->svc_start_known;
}

int gtune_nv_start_want(const gtune_gpu *g, bp_want *w, char *skipped, size_t n)
{
    memset(w, 0, sizeof *w);
    if (n) skipped[0] = 0;
    if (!g->svc_start_known || !gtune_is_nvidia(g)) return 0;
    if (g->svc_start[GTV_SCLK] != GTN_NONE && g->svc_start[GTV_SCLK] != g->nv_core) { w->has_sclk = 1; w->sclk_off_mhz = g->svc_start[GTV_SCLK]; }
    if (g->svc_start_nv[0] != GTN_NONE && g->svc_start_nv[0] != g->nv_mem) { w->has_nvmem = 1; w->nvmem_off_mhz = g->svc_start_nv[0]; }
    if (g->svc_start[GTV_POWER] != GTN_NONE && g->svc_start[GTV_POWER] != g->cap_w) {
        /* a power limit above factory (another program's) is never written by SRS on an NVIDIA card: the rest goes back
           without it, as for an AMD voltage below the floor */
        if (g->cap_default_w != GTN_NONE && g->svc_start[GTV_POWER] > g->cap_default_w)
            snprintf(skipped, n, "The power limit was %d W, above this card's factory limit (%d W): on NVIDIA cards SRS never sets a power "
                     "limit above factory, so it cannot write it back. The other values are put back.", g->svc_start[GTV_POWER], g->cap_default_w);
        else { w->has_power = 1; w->power_w = g->svc_start[GTV_POWER]; }
    }
    if (g->svc_start_nv[1] != g->nv_lock[0] || g->svc_start_nv[2] != g->nv_lock[1]) {
        if (g->svc_start_nv[1] == GTN_NONE) w->unlock = 1;
        else { w->has_lock = 1; w->lock_min_mhz = g->svc_start_nv[1]; w->lock_max_mhz = g->svc_start_nv[2]; }
    }
    if (w->has_sclk && w->sclk_off_mhz > (g->nv_core_cap != GTN_NONE ? g->nv_core_cap : BN_CORE_SUGGESTED_MHZ)) w->past_suggested_cap = 1;   /* the card's own earlier value */
    return 1;
}

void gtune_nv_reasons(long long m, char *b, size_t n)
{
    /* NVML's clock event reasons (nvml.h): 0x1 GPU idle, 0x2 application clocks, 0x4 software power cap, 0x8 hardware slowdown,
       0x10 sync boost, 0x20 software thermal slowdown, 0x40 hardware thermal slowdown, 0x80 hardware power brake */
    static const struct { long long bit; const char *w; } r[] = { { 0x4, "power (the power limit)" }, { 0x20, "temperature" }, { 0x40, "temperature (hardware)" },
                                                                 { 0x80, "power (the power supply's brake)" }, { 0x8, "a hardware slowdown" },
                                                                 { 0x2, "a clock setting (applications clocks)" }, { 0x10, "sync boost" }, { 0x1, "idle" } };
    size_t o = 0, k;
    if (n) b[0] = 0;
    if (m < 0) return;
    for (k = 0; k < sizeof r / sizeof r[0]; k++)
        if ((m & r[k].bit) && o < n) o += (size_t)snprintf(b + o, n - o, "%s%s", o ? ", " : "", r[k].w);
}

int gtune_nv_curve(const gtune_status *st, int idx, double *mv, double *mhz, int max, int *shaped, char *why, size_t n)
{
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    char req[200], *line = NULL;
    const char *res, *pts, *e;
    int i, got = 0;
    *shaped = -1;
    if (n) why[0] = 0;
    if (!g || !gtune_is_nvidia(g)) { snprintf(why, n, "not an NVIDIA card"); return -1; }
    if (st->svc.state != GSD_RUNNING || !st->svc.socket[0] || !st->svc.has_nvidia) { snprintf(why, n, "SRS's GPU service is not running, or has no NVIDIA support"); return -1; }
    snprintf(req, sizeof req, "{\"method\":\"gpu_vf_snapshot\",\"pci\":\"%s\"}\n", g->pci);
    if (bd_send(st->svc.socket, req, 10000, &line) || !line) { free(line); snprintf(why, n, "SRS's GPU service gave no answer"); return -1; }
    if (!js_true(js_key(line, "ok"))) { js_text(js_key(line, "error"), why, n); free(line); return -1; }
    res = js_key(line, "result");
    e = js_key(res, "shaped");
    *shaped = js_true(e) ? 1 : e && !strncmp(js_ws(e), "false", 5) ? 0 : -1;
    pts = js_key(res, "points");
    for (i = 0; got < max && (e = js_at(pts, i)); i++) {
        double v = -1, c = -1;
        const char *a = js_key(e, "voltage_mv"), *b = js_key(e, "clock_mhz");
        if (a && tj_decimal(js_ws(a), &v) != js_ws(a) && b && tj_decimal(js_ws(b), &c) != js_ws(b) && v > 0 && v < 100000 && c > 0 && c < 100000) {
            mv[got] = v; mhz[got] = c; got++;   /* (only plausible numbers: a volt .. 100 V, a MHz .. 100 GHz) */
        }
    }
    free(line);
    if (!got) { snprintf(why, n, "the service gave no points"); return -1; }
    return got;
}

/* ------------------------------------------------------------------ the LACT fingerprint (design 4.7) */
/* ~/.local/share/srs/lact-backups (XDG_DATA_HOME/srs/lact-backups); shown with ~ for the home folder (reports are shared) */
static const char *backup_dir(char *b, size_t n, char *shown, size_t sn)
{
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (x && *x == '/') snprintf(b, n, "%s/srs/lact-backups", x);
    else snprintf(b, n, "%s/.local/share/srs/lact-backups", h && *h ? h : ".");
    if (shown) {
        size_t hl = h ? strlen(h) : 0;
        if (hl && !strncmp(b, h, hl) && b[hl] == '/') snprintf(shown, sn, "~%s", b + hl);
        else snprintf(shown, sn, "%s", b);
    }
    return b;
}

/* the record of the last copy: boot = ID, sha256 = HEX, file = NAME. 1 = read */
static int backup_last(char *boot, size_t bn, char *sha, size_t sn, char *file, size_t fn)
{
    char d[1000], p[1100], *t;
    const char *q;
    int got = 0;
    snprintf(p, sizeof p, "%s/last", backup_dir(d, sizeof d, NULL, 0));
    boot[0] = sha[0] = file[0] = 0;
    if (!(t = t_slurp(p, 4096, NULL, NULL))) return 0;
    for (q = t; *q; q += strcspn(q, "\n"), q += *q == '\n') {
        char v[300];
        if (sscanf(q, "boot = %299[^\n]", v) == 1) snprintf(boot, bn, "%s", v);
        else if (sscanf(q, "sha256 = %299[^\n]", v) == 1) snprintf(sha, sn, "%s", v);
        else if (sscanf(q, "file = %299[^\n/]", v) == 1) { snprintf(file, fn, "%s", v); got = 1; }
    }
    free(t);
    return got && strlen(sha) == 64;
}

static int write_private(const char *path, const char *body, size_t l)
{
    char tmp[1200];
    int fd;
    snprintf(tmp, sizeof tmp, "%s.%ld.tmp", path, (long)getpid());
    if ((fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600)) < 0) return -1;
    if (write(fd, body, l) != (ssize_t)l || fsync(fd) || close(fd)) { unlink(tmp); return -1; }
    if (rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

int gtune_lact_backup(void)
{
    char d[1000], p[1100], cfg[300], sha[65], boot[64], lb[64], ls[80], lf[300], name[80], rec[600], *t, *q;
    size_t len = 0;
    time_t now = time(NULL);
    struct tm tm;
    if (!(t = t_slurp(t_path(cfg, sizeof cfg, "/etc/lact/config.yaml"), 1024 * 1024, &len, NULL))) return 0;   /* no LACT file: nothing to keep */
    sha256_hex(t, len, sha);
    boot_id(boot, sizeof boot);
    backup_dir(d, sizeof d, NULL, 0);
    if (backup_last(lb, sizeof lb, ls, sizeof ls, lf, sizeof lf) && !strcmp(ls, sha)) {
        snprintf(p, sizeof p, "%s/%s", d, lf);
        if (!access(p, R_OK)) {
            if (strcmp(lb, boot)) {   /* the same file as the last copy: only this boot is noted */
                size_t rl = (size_t)snprintf(rec, sizeof rec, "# SRS: the copy of LACT's settings file made at SRS's last change\nboot = %s\nsha256 = %s\nfile = %s\n", boot, sha, lf);
                snprintf(p, sizeof p, "%s/last", d);
                write_private(p, rec, rl);
            }
            free(t);
            return 0;
        }
    }
    for (q = d + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(d, 0755); *q = '/'; }
    mkdir(d, 0700);
    localtime_r(&now, &tm);
    strftime(name, sizeof name, "config-%Y%m%d-%H%M%S.yaml", &tm);
    snprintf(p, sizeof p, "%s/%s", d, name);
    if (write_private(p, t, len)) { free(t); return -1; }
    free(t);
    {
        size_t rl = (size_t)snprintf(rec, sizeof rec, "# SRS: the copy of LACT's settings file made at SRS's last change\nboot = %s\nsha256 = %s\nfile = %s\n", boot, sha, name);
        snprintf(p, sizeof p, "%s/last", d);
        return write_private(p, rec, rl);
    }
}

/* did LACT's file change after SRS's last change of this boot? (L->changed, backup, a few lines of difference) */
static void lact_fingerprint(gtune_lact *L, const char *now_text)
{
    char d[1000], shown[1000], p[1100], lb[64], ls[80], lf[300], boot[64], *old;
    size_t o = 0;
    int k, pass;
    if (!L->config_read || !backup_last(lb, sizeof lb, ls, sizeof ls, lf, sizeof lf)) return;
    boot_id(boot, sizeof boot);
    if (strcmp(lb, boot) || !strcmp(ls, L->sha256)) return;   /* another boot, or the same file */
    backup_dir(d, sizeof d, shown, sizeof shown);
    snprintf(p, sizeof p, "%s/%s", d, lf);
    L->changed = 1;
    snprintf(L->backup, sizeof L->backup, "%s/%s", shown, lf);
    if (!(old = t_slurp(p, 1024 * 1024, NULL, NULL))) return;
    /* the lines only in the copy (-) and only in the file now (+), at most four of each */
    for (pass = 0; pass < 2; pass++) {
        const char *a = pass ? now_text : old, *bb = pass ? old : now_text, *q;
        for (k = 0, q = a; *q && k < 4; q += strcspn(q, "\n"), q += *q == '\n') {
            size_t l = strcspn(q, "\n");
            const char *r;
            int found = 0;
            if (!l) continue;
            for (r = bb; *r; r += strcspn(r, "\n"), r += *r == '\n') if (strcspn(r, "\n") == l && !strncmp(r, q, l)) { found = 1; break; }
            if (found) continue;
            {   /* shown without its indentation (the YAML's nesting is not needed to see what changed) */
                size_t sp = strspn(q, " \t");
                if (sp > l) sp = l;
                if (o < sizeof L->diff) o += (size_t)snprintf(L->diff + o, sizeof L->diff - o, "%s%c %.*s", o ? "\n" : "", pass ? '+' : '-',
                                                              (int)(l - sp > 90 ? 90 : l - sp), q + sp);
            }
            k++;
        }
    }
    free(old);
}

/* ------------------------------------------------------------------ a change, through srs-burnerd */
static void res_values(const char *v, int out[GTV_N])
{
    js_num(js_key(v, "voltage_offset_mv"), &out[GTV_VO]);
    js_num(js_key(v, "sclk_offset_mhz"), &out[GTV_SCLK]);
    js_num(js_key(v, "mclk_max_mhz"), &out[GTV_MCLK]);
    js_num(js_key(v, "power_limit_w"), &out[GTV_POWER]);
}

static void res_code(gtune_result *r, const char *code, const char *error)
{
    snprintf(r->code, sizeof r->code, "%s", code);
    if (error) snprintf(r->error, sizeof r->error, "%s", error);
    snprintf(r->words, sizeof r->words, "%s", bw_refusal_words(code));
}

int gtune_send(const gtune_status *st, int idx, const bp_want *w, const char *session, gtune_result *r)
{
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    char req[800], *line = NULL, why[400];
    size_t l;
    int rc, i;
    memset(r, 0, sizeof *r);
    for (i = 0; i < GTV_N; i++) r->before[i] = r->after[i] = GTN_NONE;
    for (i = 0; i < 3; i++) r->nv_before[i] = r->nv_after[i] = GTN_NONE;
    if (!g) { res_code(r, "no-card", "no graphics card"); return 2; }
    if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) {
        res_code(r, "no-agreement-user", "this user has not accepted the GPU tuning agreement");
        return 2;
    }
    if (st->svc.state != GSD_RUNNING || !st->svc.socket[0]) {
        gtune_can_write(st, idx, why, sizeof why);
        res_code(r, "no-service", why[0] ? why : "SRS's GPU service is not running");
        return 2;
    }
    if (!w->reset && !w->has_vo && !w->has_sclk && !w->has_mclk && !w->has_power && !w->has_nvmem && !w->has_lock && !w->unlock) {
        r->ok = 1; snprintf(r->note, sizeof r->note, "nothing to change"); return 0;
    }
    if (session && (strlen(session) != 32 || strspn(session, "0123456789abcdef") != 32)) { res_code(r, "bad-request", "not a tuning session's name"); return 2; }
    /* (3.0, NVIDIA) a clock lock (or its removal) is a request of its own: with other values, those go first, then the lock */
    if (!w->reset && (w->has_lock || w->unlock) && (w->has_vo || w->has_sclk || w->has_mclk || w->has_power || w->has_nvmem)) {
        bp_want a = *w, k;
        gtune_result r2;
        int rc1;
        a.has_lock = a.unlock = 0;
        memset(&k, 0, sizeof k);
        k.has_lock = w->has_lock; k.lock_min_mhz = w->lock_min_mhz; k.lock_max_mhz = w->lock_max_mhz; k.unlock = w->unlock; k.override_lact = w->override_lact;
        if ((rc1 = gtune_send(st, idx, &a, session, r))) {
            /* 3.0 phase 11 triple check: removing SRS's lock is always the safe direction (and part of Go back to how it
               was): it is still sent; a new lock after refused values is not */
            if (k.unlock && r->sent && !r->unknown) {
                int rc2 = gtune_send(st, idx, &k, session, &r2);
                snprintf(r->note, sizeof r->note, "%s", !rc2 ? "the clock lock was still removed" : "removing the clock lock did not work either");
            } else snprintf(r->note, sizeof r->note, "the clock lock was not sent, because the other values were not changed");
            return rc1;
        }
        if ((rc1 = gtune_send(st, idx, &k, session, &r2))) {
            int keep[GTV_N], kept[GTV_N], nvk[3];
            memcpy(keep, r->before, sizeof keep);
            memcpy(kept, r->after, sizeof kept);
            memcpy(nvk, r->nv_after, sizeof nvk);
            *r = r2;
            memcpy(r->before, keep, sizeof keep);
            memcpy(r->after, kept, sizeof kept);   /* (what the card reads: the other values stayed) */
            memcpy(r->nv_after, nvk, sizeof nvk);
            r->partial = 1;
            r->changed = 1;
            snprintf(r->note, sizeof r->note, "the other values were changed and STAY on the card; only the clock lock was not set");
            return rc1;
        }
        memcpy(r->after, r2.after, sizeof r->after);
        memcpy(r->nv_after, r2.nv_after, sizeof r->nv_after);
        r->changed = r->changed || r2.changed;
        return 0;
    }
    /* the request: the card by its PCI address and its four ids (the service compares them), the values, the flags */
    l = (size_t)snprintf(req, sizeof req, "{\"method\":\"%s\",\"pci\":\"%s\",\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\","
                         "\"subsystem_vendor_id\":\"0x%04x\",\"subsystem_device_id\":\"0x%04x\"",
                         w->reset ? "gpu_reset_defaults" : w->has_lock ? "gpu_apply_locked_core_clock" : w->unlock ? "gpu_reset_locked_core_clock" :
                         "gpu_apply_settings", g->pci, g->vendor_id & 0xffff, g->device_id & 0xffff, g->sub_vendor & 0xffff, g->sub_device & 0xffff);
#define ADD(...) do { if (l < sizeof req) l += (size_t)snprintf(req + l, sizeof req - l, __VA_ARGS__); } while (0)
    if (!w->reset && w->has_lock) ADD(",\"core_lock_min_mhz\":%d,\"core_lock_max_mhz\":%d", w->lock_min_mhz, w->lock_max_mhz);
    else if (!w->reset && !w->unlock) {
        if (w->has_vo) ADD(",\"voltage_offset_mv\":%d", w->vo_mv);
        if (w->has_sclk) ADD(",\"sclk_offset_mhz\":%d", w->sclk_off_mhz);
        if (w->has_mclk) ADD(",\"mclk_max_mhz\":%d", w->mclk_max_mhz);
        if (w->has_power) ADD(",\"power_limit_w\":%d", w->power_w);
        if (w->has_nvmem) ADD(",\"memory_offset_mhz\":%d", w->nvmem_off_mhz);
        if (w->past_suggested_cap) ADD(",\"past_suggested_cap\":true");
        if (w->above_factory_power) ADD(",\"above_factory_power\":true");
    }
    if (w->override_lact) ADD(",\"override_lact\":true");
    if (session) ADD(",\"session\":\"%s\"", session);
    ADD("}\n");
#undef ADD
    if (l >= sizeof req) { res_code(r, "bad-request", "the request would be too long"); return 2; }
    gtune_lact_backup();   /* the LACT fingerprint: a copy of LACT's settings file before the change (design 4.7) */
    rc = bd_send(st->svc.socket, req, BD_WRITE_WAIT_MS, &line);
    if (rc == -1 || rc == -2) { res_code(r, "no-service", "SRS's GPU service does not answer the connection"); return 2; }
    r->sent = 1;
    if (rc) {
        r->unknown = 1;
        res_code(r, "timeout", "SRS's GPU service gave no whole answer within 30 s");
        return 1;
    }
    if (!js_true(js_key(line, "ok"))) {
        char code[32] = "", err[sizeof r->error];
        js_text(js_key(line, "code"), code, sizeof code);
        js_text(js_key(line, "error"), err, sizeof err);
        res_code(r, code[0] ? code : "unknown", err[0] ? err : "an answer SRS does not understand");
        free(line);
        return 1;
    }
    {
        const char *res = js_key(line, "result");
        res_values(js_key(res, "before"), r->before);
        res_values(js_key(res, "after"), r->after);
        js_num(js_key(js_key(res, "before"), "memory_offset_mhz"), &r->nv_before[0]);   /* (3.0, NVIDIA; null on AMD) */
        js_num(js_key(js_key(res, "before"), "core_lock_min_mhz"), &r->nv_before[1]);
        js_num(js_key(js_key(res, "before"), "core_lock_max_mhz"), &r->nv_before[2]);
        js_num(js_key(js_key(res, "after"), "memory_offset_mhz"), &r->nv_after[0]);
        js_num(js_key(js_key(res, "after"), "core_lock_min_mhz"), &r->nv_after[1]);
        js_num(js_key(js_key(res, "after"), "core_lock_max_mhz"), &r->nv_after[2]);
        r->changed = js_true(js_key(res, "changed"));
        js_text(js_key(res, "note"), r->note, sizeof r->note);
    }
    r->ok = 1;
    free(line);
    return 0;
}

/* ------------------------------------------------------------------ 3.0: the start-up profile */
static int boot_ask(const gtune_status *st, const char *req, int wait_ms, gtune_boot_answer *a, int need_agreement)
{
    char *line = NULL, why[400];
    int rc;
    memset(a, 0, sizeof *a);
    if (need_agreement && gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) {
        snprintf(a->code, sizeof a->code, "no-agreement-user");
        snprintf(a->msg, sizeof a->msg, "you have not accepted the GPU tuning agreement (sysreport-search burner agree)");
        return 2;
    }
    if (st->svc.state != GSD_RUNNING || !st->svc.socket[0]) {
        gtune_can_write(st, gtune_pick(st), why, sizeof why);
        snprintf(a->code, sizeof a->code, "no-service");
        snprintf(a->msg, sizeof a->msg, "%s", why[0] ? why : "SRS's GPU service is not running");
        return 2;
    }
    rc = bd_send(st->svc.socket, req, wait_ms, &line);
    if (rc == -1 || rc == -2) { snprintf(a->code, sizeof a->code, "no-service"); snprintf(a->msg, sizeof a->msg, "SRS's GPU service does not answer the connection"); return 2; }
    if (rc) { snprintf(a->code, sizeof a->code, "timeout"); snprintf(a->msg, sizeof a->msg, "SRS's GPU service gave no whole answer in time: SRS cannot say what happened"); return 1; }
    if (!js_true(js_key(line, "ok"))) {
        js_text(js_key(line, "code"), a->code, sizeof a->code);
        js_text(js_key(line, "error"), a->msg, sizeof a->msg);
        if (!a->msg[0]) snprintf(a->msg, sizeof a->msg, "an answer SRS does not understand");
        free(line);
        return 1;
    }
    {
        const char *res = js_key(line, "result");
        js_text(js_key(res, "outcome"), a->outcome, sizeof a->outcome);
        js_text(js_key(res, "code"), a->code, sizeof a->code);
        js_text(js_key(res, "message"), a->msg, sizeof a->msg);
        if (!strcmp(a->outcome, "skipped") || !strcmp(a->outcome, "off") || !strcmp(a->outcome, "failed")) {
            const char *w = js_key(res, "write");
            char err[900] = "";
            js_text(js_key(w, "error"), err, sizeof err);
            if (err[0]) { size_t l = strlen(a->msg); snprintf(a->msg + l, sizeof a->msg - l, " - the GPU service said: %s", err); }
        }
    }
    free(line);
    return 0;
}

int gtune_boot_set(const gtune_status *st, int idx, const char *name, const int v[GTV_N], gtune_boot_answer *a)
{
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    char req[800];
    size_t l;
    memset(a, 0, sizeof *a);
    if (!g || !name || strpbrk(name, "\"\\\n")) { snprintf(a->code, sizeof a->code, "bad-request"); snprintf(a->msg, sizeof a->msg, "no card or no name"); return 2; }
    l = (size_t)snprintf(req, sizeof req, "{\"method\":\"set_boot_profile\",\"pci\":\"%s\",\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\","
                         "\"subsystem_vendor_id\":\"0x%04x\",\"subsystem_device_id\":\"0x%04x\",\"name\":\"%s\"",
                         g->pci, g->vendor_id & 0xffff, g->device_id & 0xffff, g->sub_vendor & 0xffff, g->sub_device & 0xffff, name);
#define ADD(...) do { if (l < sizeof req) l += (size_t)snprintf(req + l, sizeof req - l, __VA_ARGS__); } while (0)
    if (v[GTV_VO] != GTN_NONE) ADD(",\"voltage_offset_mv\":%d", v[GTV_VO]);
    if (v[GTV_SCLK] != GTN_NONE) ADD(",\"sclk_offset_mhz\":%d", v[GTV_SCLK]);
    if (v[GTV_MCLK] != GTN_NONE) ADD(",\"mclk_max_mhz\":%d", v[GTV_MCLK]);
    if (v[GTV_POWER] != GTN_NONE) ADD(",\"power_limit_w\":%d", v[GTV_POWER]);
    ADD("}\n");
#undef ADD
    if (l >= sizeof req) { snprintf(a->code, sizeof a->code, "bad-request"); snprintf(a->msg, sizeof a->msg, "the request would be too long"); return 2; }
    return boot_ask(st, req, BD_WAIT_MS * 4, a, 1);
}

int gtune_boot_clear(const gtune_status *st, gtune_boot_answer *a)
{
    return boot_ask(st, "{\"method\":\"clear_boot_profile\"}\n", BD_WAIT_MS * 4, a, 0);   /* turning it off never needs the agreement */
}

int gtune_lact_startup(void)
{
    return (bc_lact_running(t_root()) ? 1 : 0) | (bc_lact_enabled(t_root()) ? 2 : 0);
}

int gtune_boot_apply(const gtune_status *st, gtune_boot_answer *a)
{
    /* the LACT fingerprint, as before every change - but only when this request can change the card: not when the
       service will answer "off", "already" or "lact-skipped" (no change is noted for a boot without one). A copy that
       cannot be made does not stop the request: the copy is SRS's own record, not a guard */
    if (st->svc.boot_have && st->svc.boot_on && !st->svc.boot_done && !st->svc.boot_skipped && !gtune_lact_startup()) gtune_lact_backup();
    return boot_ask(st, "{\"method\":\"apply_boot_profile\"}\n", BD_WRITE_WAIT_MS, a, 1);
}

char *gtune_sys_file(const char *path, size_t max, size_t *len, int *err)
{
    char p[400];
    if (err) *err = 0;
    if (len) *len = 0;
    if (!t_root()[0] && (getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP"))) { if (err) *err = ENOENT; return NULL; }
    return t_slurp(t_path(p, sizeof p, "%s", path), max, len, err);
}

int gtune_lact_name_taken(const char *name, const char *want, char *key, size_t kn, int *other, char *why, size_t wn)
{
    size_t yl = 0;
    int err = 0, r;
    char *yaml = gtune_sys_file("/etc/lact/config.yaml", 1024 * 1024, &yl, &err);
    if (key && kn) key[0] = 0;
    if (other) *other = 0;
    if (wn) why[0] = 0;
    if (!yaml) {
        if (!err || err == ENOENT) return 0;   /* no LACT file: no name is taken */
        snprintf(why, wn, "LACT's settings file /etc/lact/config.yaml is there but cannot be read, so SRS cannot check that the name is new");
        return -1;
    }
    r = bpf_lact_has(yaml, name, want, key, kn, other);
    free(yaml);
    if (r < 0) snprintf(why, wn, "/etc/lact/config.yaml is not written the way LACT writes its settings file (or is not LACT's), so SRS cannot "
                                 "tell which profile names it has");
    return r;
}

int gtune_lact_fan(const char *want, char *out, size_t n)
{
    size_t yl = 0;
    int err = 0, r;
    char *yaml = gtune_sys_file("/etc/lact/config.yaml", 1024 * 1024, &yl, &err);
    if (n) out[0] = 0;
    if (!yaml) return !err || err == ENOENT ? 0 : -1;
    r = bpf_lact_fan_block(yaml, want, out, n);
    free(yaml);
    return r;
}

/* ------------------------------------------------------------------ "burner events" (3.0 phase 5) */
int gtune_events(FILE *f, int json, const char *pci)
{
    gtune_status *st = calloc(1, sizeof *st);
    char req[160], *line = NULL, t[200];
    const char *res, *ev, *e, *rw;
    int rc, i, x;
    if (!st) return 1;
    svc_read(st, 0, NULL);
    if (st->svc.state != GSD_RUNNING) {
        fprintf(stderr, "burner events: SRS's GPU service cannot be asked (%s)\n", st->svc.msg[0] ? st->svc.msg :
                st->svc.state == GSD_ABSENT ? "it is not set up or not running" : "it does not answer");
        free(st);
        return 1;
    }
    snprintf(req, sizeof req, "{\"method\":\"gpu_reset_events\"%s%s%s}\n", pci && pci[0] ? ",\"pci\":\"" : "", pci && pci[0] ? pci : "", pci && pci[0] ? "\"" : "");
    rc = bd_send(st->svc.socket, req, BD_WAIT_MS * 3, &line);
    free(st);
    if (rc || !js_true(js_key(line, "ok"))) {
        if (line) js_text(js_key(line, "error"), t, sizeof t); else snprintf(t, sizeof t, "no answer");
        fprintf(stderr, "burner events: %s\n", t);
        free(line);
        return 1;
    }
    if (json) { fprintf(f, "%s\n", line); free(line); return 0; }
    res = js_key(line, "result");
    rw = js_key(res, "reset_watch");
    js_text(js_key(rw, "source"), t, sizeof t);
    if (js_true(js_key(rw, "listening"))) fprintf(f, "Reset watch: on (%s)\n", t);
    else { char w2[200]; js_text(js_key(rw, "why_not"), w2, sizeof w2); fprintf(f, "Reset watch: NOT available (%s)\n", w2); }
    js_num(js_key(rw, "events_seen"), &x);
    fprintf(f, "Device events seen since the service started: %d (any device; shows that the kernel's events arrive)\n", x == GTN_NONE ? 0 : x);
    js_num(js_key(rw, "writes_wait_s"), &x);
    if (x != GTN_NONE && x > 0) fprintf(f, "Changes wait: %d s more (15 s after the last reset)\n", x);
    ev = js_key(res, "events");
    for (i = 0; (e = js_at(ev, i)); i++) {
        char kind[24], p2[20], wd[48], task[32];
        double ago = 0;
        js_text(js_key(e, "kind"), kind, sizeof kind);
        js_text(js_key(e, "pci"), p2, sizeof p2);
        js_text(js_key(e, "wedged"), wd, sizeof wd);
        js_text(js_key(e, "task"), task, sizeof task);
        { const char *a = js_key(e, "ago_s"); if (a) t_num(js_ws(a), &ago); }
        if (!i) fputs("\n", f);
        fprintf(f, "  %7.0f s ago  %-13s %s%s%s%s\n", ago, kind, p2[0] ? "PCI " : "every card", p2, wd[0] ? "  WEDGED=" : "", wd);
        if (task[0]) fprintf(f, "                 the kernel names the program: %s\n", task);
    }
    if (!i) fprintf(f, "No GPU reset seen since the service started.\n");
    free(line);
    return 0;
}

/* ------------------------------------------------------------------ the window's tuning session (3.0 phase 5) */
/* need_running: only begin asks for a status snapshot that found the service running (a service of another protocol, or
   one that refuses this user, never gets a session). A heartbeat and an end go to the socket whatever the snapshot says
   (RTM review M5: a snapshot taken during one slow status answer, or in the half minute after one, stopped every
   heartbeat, and the service then gave the session up and put the start values back in the middle of a game);
   bd_send itself says when nothing answers */
static int sess_ask(const gtune_status *st, gtune_session *s, const char *req, int wait_ms, char **line, int need_running)
{
    int rc;
    *line = NULL;
    if ((need_running && st->svc.state != GSD_RUNNING) || !st->svc.socket[0]) {
        snprintf(s->code, sizeof s->code, "no-service");
        snprintf(s->msg, sizeof s->msg, "SRS's GPU service is not running");
        return 2;
    }
    rc = bd_send(st->svc.socket, req, wait_ms, line);
    if (rc) {
        snprintf(s->code, sizeof s->code, rc == -1 || rc == -2 ? "no-service" : "timeout");
        snprintf(s->msg, sizeof s->msg, rc == -1 || rc == -2 ? "SRS's GPU service does not answer the connection" : "SRS's GPU service gave no answer in time");
        return rc == -1 || rc == -2 ? 2 : 1;
    }
    if (!js_true(js_key(*line, "ok"))) {
        js_text(js_key(*line, "code"), s->code, sizeof s->code);
        js_text(js_key(*line, "error"), s->msg, sizeof s->msg);
        if (!s->msg[0]) snprintf(s->msg, sizeof s->msg, "an answer SRS does not understand");
        free(*line);
        *line = NULL;
        return 1;
    }
    s->code[0] = s->msg[0] = 0;
    return 0;
}

int gtune_session_begin(const gtune_status *st, int idx, gtune_session *s, int override_lact, int accept_no_return)
{
    return gtune_session_begin_up(st, idx, s, override_lact, accept_no_return, 0);
}

int gtune_session_begin_up(const gtune_status *st, int idx, gtune_session *s, int override_lact, int accept_no_return, int mclk_up_only)
{
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    char req[440], *line;
    int rc;
    memset(s, 0, sizeof *s);
    if (!g) { snprintf(s->code, sizeof s->code, "no-card"); snprintf(s->msg, sizeof s->msg, "no graphics card"); return 2; }
    snprintf(req, sizeof req, "{\"method\":\"tuning_session_begin\",\"pci\":\"%s\",\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\","
             "\"subsystem_vendor_id\":\"0x%04x\",\"subsystem_device_id\":\"0x%04x\"%s%s%s}\n", g->pci, g->vendor_id & 0xffff, g->device_id & 0xffff,
             g->sub_vendor & 0xffff, g->sub_device & 0xffff, override_lact ? ",\"override_lact\":true" : "",
             accept_no_return ? ",\"accept_no_return\":true" : "", mclk_up_only ? ",\"memory_clock_up_only\":true" : "");
    if ((rc = sess_ask(st, s, req, BD_WRITE_WAIT_MS, &line, 1))) return rc;
    js_text(js_key(js_key(line, "result"), "session"), s->token, sizeof s->token);
    js_text(js_key(js_key(line, "result"), "id"), s->sid, sizeof s->sid);   /* the public id (an older service: none) */
    if (strspn(s->sid, "0123456789abcdef") != strlen(s->sid)) s->sid[0] = 0;
    {
        const char *ar = js_key(js_key(line, "result"), "auto_return");
        const char *kd = js_key(js_key(line, "result"), "kept_on_disk");
        s->no_return = ar && !js_true(ar);
        s->kept = !kd || js_true(kd);   /* the service could note the session in its state folder (a restart keeps it) */
        if (s->no_return) js_text(js_key(js_key(line, "result"), "auto_return_why"), s->no_return_why, sizeof s->no_return_why);
    }
    free(line);
    if (strlen(s->token) != 32 || strspn(s->token, "0123456789abcdef") != 32) {
        snprintf(s->code, sizeof s->code, "bad-request");
        snprintf(s->msg, sizeof s->msg, "SRS's GPU service gave no session name SRS understands");
        s->token[0] = 0;
        return 1;
    }
    snprintf(s->pci, sizeof s->pci, "%s", g->pci);
    s->open = 1;
    gtune_lact_backup();   /* the LACT fingerprint: a copy before the session's first change */
    return 0;
}

int gtune_session_heartbeat(const gtune_status *st, gtune_session *s)
{
    char req[200], *line;
    int rc;
    s->answered = 0;
    if (!s->open) return 1;
    snprintf(req, sizeof req, "{\"method\":\"tuning_session_heartbeat\",\"session\":\"%s\"}\n", s->token);
    rc = sess_ask(st, s, req, BD_WAIT_MS * 3, &line, 0);
    if (!rc && line) {   /* answered: the session is open (its state word, when the service gives one, says so too) */
        char state[16] = "";
        js_text(js_key(js_key(line, "result"), "state"), state, sizeof state);
        s->answered = !state[0] || !strcmp(state, "open");
    }
    free(line);
    if (rc == 1 && (!strcmp(s->code, "no-session") || !strcmp(s->code, "session-returning") || !strcmp(s->code, "not-yours"))) { s->open = 0; return 1; }
    return 0;   /* a slow or absent answer is not taken as the end: the service decides (it gives the session up itself) */
}

int gtune_session_end(const gtune_status *st, gtune_session *s, int restore_start)
{
    char req[200], *line;
    int rc;
    if (!s->open) return 0;
    snprintf(req, sizeof req, "{\"method\":\"tuning_session_end\",\"session\":\"%s\",\"restore\":\"%s\"}\n", s->token, restore_start ? "start" : "keep");
    rc = sess_ask(st, s, req, restore_start ? BD_WRITE_WAIT_MS : BD_WAIT_MS * 3, &line, 0);
    s->pending = 0;
    if (!rc && line && js_true(js_key(js_key(line, "result"), "pending"))) {   /* the service returns by itself after its quiet wait */
        s->pending = 1;
        js_num(js_key(js_key(line, "result"), "in_s"), &s->pending_s);
    }
    free(line);
    if (!rc || (rc == 1 && (!strcmp(s->code, "no-session") || !strcmp(s->code, "session-returning")))) s->open = 0;
    return rc;
}

int gtune_plan_check(const gtune_status *st, int idx, const bp_want *w, char *code, size_t cn, char *msg, size_t mn)
{
    FILE *f;
    char *b = NULL;
    size_t l = 0;
    int rc;
    const char *ref;
    if (cn) code[0] = 0;
    if (mn) msg[0] = 0;
    if (idx < 0 || idx >= st->ngpu) return 2;
    if (!(f = open_memstream(&b, &l))) return 2;
    rc = gtune_plan(f, 1, st->gpu[idx].pci, w, 0);
    fclose(f);
    if (rc == 1 && b && (ref = js_key(b, "refused"))) {
        js_text(js_key(ref, "code"), code, cn);
        js_text(js_key(ref, "error"), msg, mn);
    }
    free(b);
    return rc;
}

int gtune_export_check(const gtune_status *st, int idx, const bp_want *w, char *code, size_t cn, char *msg, size_t mn)
{
    bc_card cards[BC_MAXGPU], *g = NULL;
    bp_limits L;
    bp_plan p;
    bp_want x = *w;
    const char *c = NULL;
    char why[300], m[1200];
    int n, i;
    if (cn) code[0] = 0;
    if (mn) msg[0] = 0;
    if (idx < 0 || idx >= st->ngpu) { snprintf(code, cn, "no-card"); snprintf(msg, mn, "the card is not in this PC"); return 2; }
    n = bc_cards(t_root(), cards, BC_MAXGPU, 0);
    for (i = 0; i < n; i++) if (!strcmp(cards[i].pci, st->gpu[idx].pci)) g = &cards[i];
    if (!g) { snprintf(code, cn, "no-card"); snprintf(msg, mn, "the card at PCI %s could not be read again", st->gpu[idx].pci); return 2; }
    if (g->asleep) {   /* its ranges and its factory power limit were not read (reading would wake it): nothing can be tested */
        snprintf(code, cn, "asleep");
        snprintf(msg, mn, "the card is asleep (powered down to save energy), so SRS cannot read its ranges and its factory power limit to "
                          "test the values against. Use the card (start a program on it) and try again");
        return 1;
    }
    if (plan_limits(st, &st->gpu[idx], &L, why, sizeof why, NULL)) {
        snprintf(code, cn, "bad-limits");
        snprintf(msg, mn, "SRS's limits cannot be read (%s), so the values cannot be tested against them", why);
        return 1;
    }
    /* never a confirmation flag: a file cannot carry a typed confirmation. LACT running does not matter here (LACT is
       the one that would apply the entry), so the planner is asked as if it did not run */
    x.override_lact = x.past_suggested_cap = x.above_factory_power = 0;
    if (!bp_make(g, &L, &x, 0, &p, &c, m, sizeof m)) return 0;
    snprintf(code, cn, "%s", c ? c : "refused");
    /* "foreign-value": the profile's own values passed, but the card's table holds NOW a value the profile does not name
       and that is outside SRS's limits (LACT's own, usually). LACT 0.10.1 does not take it from its other settings into
       the profile (a profile's gpus: replaces the main one: RTM review M22), but SRS does not know whether the card
       keeps it when LACT switches, and SRS itself would refuse this change on this card as it is: refused like every
       other refusal (never less careful) */
    if (c && !strcmp(c, "foreign-value")) {
        snprintf(msg, mn, "%.700s. SRS does not know whether the card keeps that value beside the profile's own when LACT switches to it (then "
                          "the card would run a combination SRS refuses), and SRS would refuse the same change on the card as it is now. Put that value inside "
                          "SRS's limits first (in LACT, or with Go back to factory settings), or save a profile that names it too", m);
        return 1;
    }
    if (c && !strcmp(c, "needs-confirmation") && x.has_sclk && x.sclk_off_mhz > L.suggested_cap_mhz)
        snprintf(msg, mn, "core clock offset %+d MHz is above the suggested limit (%+d MHz). In SRS that needs a typed confirmation at every "
                          "change, which a file for LACT cannot carry: SRS does not write it into a LACT entry", x.sclk_off_mhz, L.suggested_cap_mhz);
    else if (c && !strcmp(c, "needs-confirmation"))
        snprintf(msg, mn, "power limit %d W is above the card's factory limit (%d W). SRS never hands another program more power than "
                          "factory: it does not write it into a LACT entry. Save the profile again without the power limit, or with one at "
                          "or below factory", x.power_w, g->cap_default_w);
    else snprintf(msg, mn, "%s", m);
    return 1;
}

/* ------------------------------------------------------------------ "Go back to LACT's settings" */
/* in a test: the first "lact" on PATH, but only a stand-in - never a program installed on the system (the real LACT is
   /usr/bin/lact on many PCs; it is never run by a test, not even for --help). 1 = found (path in p) */
static int lact_test_standin(char *p, size_t n, char *why, size_t wn)
{
    static const char *const sys[] = { "/usr/", "/bin/", "/sbin/", "/lib", "/opt/", "/snap/", "/var/lib/flatpak/", "/nix/", NULL };
    static const char *const real[] = { "/usr/bin/lact", "/usr/local/bin/lact", NULL };
    const char *path = getenv("PATH"), *a, *e;
    for (a = path; a && *a; a = *e ? e + 1 : e) {
        char cand[PATH_MAX], rp[PATH_MAX];
        struct stat sc, sr;
        size_t k;
        e = strchr(a, ':');
        if (!e) e = a + strlen(a);
        if (a[0] != '/' || (size_t)(e - a) + 6 >= sizeof cand) continue;   /* only absolute folders */
        snprintf(cand, sizeof cand, "%.*s/lact", (int)(e - a), a);
        if (access(cand, X_OK) || !realpath(cand, rp) || stat(rp, &sc)) continue;
        for (k = 0; sys[k]; k++)
            if (!strncmp(rp, sys[k], strlen(sys[k]))) {
                snprintf(why, wn, "test mode: the first lact on PATH (%s) is a program installed on the system; the real LACT is never "
                         "run in a test (put a stand-in named lact first on PATH)", rp);
                return 0;
            }
        for (k = 0; real[k]; k++)
            if (!stat(real[k], &sr) && sr.st_dev == sc.st_dev && sr.st_ino == sc.st_ino) {
                snprintf(why, wn, "test mode: %s is LACT's own program; the real LACT is never run in a test", cand);
                return 0;
            }
        snprintf(p, n, "%s", rp);
        return 1;
    }
    snprintf(why, wn, "test mode: no stand-in named lact on PATH; the real LACT is never run in a test");
    return 0;
}

int gtune_lact_can_reapply(const gtune_status *st, char *why, size_t n)
{
    if (n) why[0] = 0;
    if (!st->lact.running) { snprintf(why, n, "LACT is not running, so there are no LACT settings to go back to"); return 0; }
    if (!st->lact.config_read) {
        snprintf(why, n, "SRS could not read LACT's settings file, so it does not know which profile is in force, and it does not "
                         "guess one. Use LACT's own window to apply its settings again");
        return 0;
    }
    if (!st->lact.has_profile || !st->lact.profile[0]) {
        snprintf(why, n, "LACT has no profile selected (its base settings apply), so SRS has no profile name to give LACT's command, "
                         "and it does not guess one. Use LACT's own window to apply its settings again");
        return 0;
    }
    return 1;
}

int gtune_lact_reapply(const gtune_status *st, char *out, size_t n)
{
    const char *testing = getenv("SRS_TESTING");
    const char *prog = NULL, *profile = st->lact.profile;
    char standin[PATH_MAX];
    int pfd[2], status = 0;
    pid_t pid;
    size_t o = 0;
    long long end;
    if (n) out[0] = 0;
    if (!gtune_lact_can_reapply(st, out, n)) return -1;   /* never a guessed profile name */
    if (t_root()[0] || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP") || (testing && !strcmp(testing, "1"))) {
        if (!lact_test_standin(standin, sizeof standin, out, n)) return -1;
        prog = standin;
    } else {
        static const char *const where[] = { "/usr/bin/lact", "/usr/local/bin/lact" };
        size_t k;
        for (k = 0; k < sizeof where / sizeof where[0] && !prog; k++) if (!access(where[k], X_OK)) prog = where[k];
        if (!prog) { snprintf(out, n, "LACT's command (lact) is not in /usr/bin or /usr/local/bin"); return -1; }
    }
    if (pipe2(pfd, O_CLOEXEC)) { snprintf(out, n, "cannot start %s", prog); return -1; }
    if ((pid = fork()) < 0) { close(pfd[0]); close(pfd[1]); snprintf(out, n, "cannot start %s", prog); return -1; }
    if (!pid) {
        int nul = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (nul >= 0) dup2(nul, 0);
        dup2(pfd[1], 1);
        dup2(pfd[1], 2);
        execl(prog, prog, "cli", "profile", "set", "--", profile, (char *)NULL);   /* "--": a name that starts with "-" stays a name */
        _exit(127);
    }
    close(pfd[1]);
    o = (size_t)snprintf(out, n, "%s cli profile set -- %s: ", prog, profile);
    end = now_ms() + 30000;
    for (;;) {
        struct pollfd pf = { pfd[0], POLLIN, 0 };
        char buf[512];
        ssize_t r;
        int left = (int)(end - now_ms());
        if (left <= 0 || poll(&pf, 1, left) <= 0) { kill(pid, SIGKILL); break; }
        if ((r = read(pfd[0], buf, sizeof buf)) <= 0) break;
        if (o < n) { size_t c = (size_t)r < n - o - 1 ? (size_t)r : n - o - 1; memcpy(out + o, buf, c); o += c; out[o] = 0; }
    }
    close(pfd[0]);
    waitpid(pid, &status, 0);
    for (o = 0; out[o]; o++) if (out[o] == '\n' || out[o] == '\r' || out[o] == '\t') out[o] = ' ';
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

/* ------------------------------------------------------------------ the reset watch, for a search (3.0 phase 6) */
int gtune_svc_watch(const gtune_status *st, gtune_svc_count *c)
{
    char *line = NULL;
    const char *rw;
    int x;
    memset(c, 0, sizeof *c);
    c->resets = c->seen = -1;
    if (st->svc.state != GSD_RUNNING || !st->svc.socket[0] || bd_ask(st->svc.socket, BDQ_STATUS, 0, &line) || !js_true(js_key(line, "ok"))) {
        free(line);
        return -1;
    }
    rw = js_key(js_key(line, "result"), "reset_watch");
    if (js_num(js_key(rw, "resets"), &x) && x >= 0) c->resets = x;
    if (js_num(js_key(rw, "events_lost"), &x) && x >= 0 && c->resets >= 0) c->resets += x;   /* lost events count as resets of every card */
    if (js_num(js_key(rw, "events_seen"), &x) && x >= 0) c->seen = x;
    js_text(js_key(rw, "start_id"), c->start_id, sizeof c->start_id);   /* (an older service: none) */
    if (strspn(c->start_id, "0123456789abcdef") != strlen(c->start_id)) c->start_id[0] = 0;
    c->listening = js_true(js_key(rw, "listening"));
    free(line);
    return c->resets >= 0 ? 0 : -1;
}

int gtune_svc_events_since(const gtune_status *st, const char *pci, double since_boot_s, int *mine, int *others, int *kept)
{
    char req[120], *line = NULL;
    int i, s0 = since_boot_s > 0 ? (int)since_boot_s : 0;
    *mine = *others = *kept = 0;
    if (st->svc.state != GSD_RUNNING || !st->svc.socket[0]) return -1;
    snprintf(req, sizeof req, "{\"method\":\"gpu_reset_events\",\"since_boot_s\":%d}\n", s0);
    if (bd_send(st->svc.socket, req, BD_WAIT_MS * 3, &line)) { free(line); return -1; }
    i = bs_reset_events(line, pci, since_boot_s, mine, others, kept);   /* (burner_search.c: unit-tested) */
    free(line);
    return i;
}

int gtune_session_outcome(const gtune_status *st, const char *pci, const char *sid, int wait_s, char *msg, size_t n)
{
    gtune_status *t = calloc(1, sizeof *t);
    long long end = now_ms() + (long long)wait_s * 1000;
    int rc = -1;
    if (n) msg[0] = 0;
    if (!t) return -1;
    for (;;) {
        memset(&t->svc, 0, sizeof t->svc);
        t->testmode = st->testmode;
        svc_read(t, 0, NULL);
        if (t->svc.state == GSD_RUNNING && (!t->svc.sess_have || strcmp(t->svc.sess_pci, pci))) {
            /* the outcome of THIS session's return: the card's last return, and (when both sides name it) the same session
               id. None (the service restarted and forgot it), or another session's: SRS cannot say (3.0 triple check:
               before, no outcome at all counted as a return that worked) */
            if (t->svc.ret_have && !strcmp(t->svc.ret_pci, pci) && (!sid || !sid[0] || !t->svc.ret_sid[0] || !strcmp(sid, t->svc.ret_sid))) {
                rc = t->svc.ret_ok ? 1 : 0;
                snprintf(msg, n, "%s", t->svc.ret_msg);
            } else snprintf(msg, n, "SRS's GPU service shows no outcome of this session's return (it may have restarted since, or another "
                                     "session's return replaced it), so SRS cannot say whether the start values are back");
            break;
        }
        if (now_ms() >= end) { snprintf(msg, n, "SRS's GPU service has not finished putting the card back yet"); break; }
        { struct timespec ts = { 0, 300000000L }; nanosleep(&ts, NULL); }
    }
    free(t);
    return rc;
}

int gtune_factory_w(const char *pci, unsigned vid, unsigned did, unsigned svid, unsigned sdid)
{
    gtune_status *st = calloc(1, sizeof *st);
    int i, f = GTN_NONE;
    if (!st) return GTN_NONE;
    gtune_read(st, 0);
    if (pci && (i = gtune_find_pci(st, pci)) >= 0) {
        const gtune_gpu *g = &st->gpu[i];
        if ((g->vendor_id & 0xffff) == (vid & 0xffff) && (g->device_id & 0xffff) == (did & 0xffff) && (g->sub_vendor & 0xffff) == (svid & 0xffff) &&
            (g->sub_device & 0xffff) == (sdid & 0xffff) && !g->asleep)
            f = g->cap_default_w;
    }
    free(st);
    return f;
}

/* ------------------------------------------------------------------ 3.0: the fan (read only here) */
const char *gtune_test_root(void) { return t_root(); }

int gtune_reset_keeps_fan(const gtune_status *st, int idx)
{
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    char p[600];
    struct stat sb;
    if (!g || gtune_is_nvidia(g)) return 0;
    t_path(p, sizeof p, "/sys/class/drm/%s/device/gpu_od/fan_ctrl", g->card);
    if (stat(p, &sb) || !S_ISDIR(sb.st_mode)) return 0;   /* (the service's fan_dir: no fan files, nothing to keep) */
    if (bc_lact_fan_running(t_root()) || bc_lact_enabled(t_root())) return 1;   /* (-1, cannot tell, counts as running) */
    if (gtune_cc_owns_fan(st, NULL, 0)) return 2;
    return 0;
}

/* 3.0 RTM (owner F6): only SRS's GPU service can read CoolerControl's settings (root, mode 0600), so the window and the
   command line take its word: the fan may be changed only when it says "reads-only" (CoolerControl runs but sets no
   graphics card's fan). Its "controls" or "unknown", or no word from it while CoolerControl runs here, keep the fan
   blocked - never relaxed on this side alone */
int gtune_cc_owns_fan(const gtune_status *st, char *why, size_t n)
{
    int run = bc_coolercontrol_running(t_root()), on = bc_coolercontrol_enabled(t_root());
    const gtune_svc *sv = &st->svc;
    int said = sv->state == GSD_RUNNING && sv->cc_state[0];
    if (n) why[0] = 0;
    if (!run && !on && (!said || !strcmp(sv->cc_state, "none") || !strcmp(sv->cc_state, "reads-only"))) return 0;
    if (run >= 0 && said && !strcmp(sv->cc_state, "reads-only")) return 0;
    if (said && sv->cc_text[0] && (!strcmp(sv->cc_state, "controls") || !strcmp(sv->cc_state, "unknown"))) snprintf(why, n, "%s", sv->cc_text);
    else if (run < 0) snprintf(why, n, "SRS cannot read the list of running programs, so it cannot tell whether CoolerControl runs");
    else snprintf(why, n, "CoolerControl %s, and SRS's GPU service %s whether CoolerControl's settings set a graphics card's fan (only the "
                  "service can read them), so SRS does not change the fan: CoolerControl can drive this card's fan, and two programs must "
                  "not set the same fan. Leave the fan to CoolerControl, or quit it and turn its service off first (that also ends its "
                  "control of your other fans)", run > 0 ? "is running" : on ? "is set to start with the PC" : "runs (says SRS's GPU service)",
                  sv->state == GSD_RUNNING ? "did not say" : "cannot be asked");
    return 1;
}

int gtune_fan_read(const gtune_status *st, int idx, gtune_fan *f)
{
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    bc_card cards[BC_MAXGPU];
    char p[600], *t;
    size_t l;
    int err, n, i, k;
    memset(f, 0, sizeof *f);
    f->pwm = f->pwm_max = -1;
    f->pwm_mode = -1;
    f->rpm = -1;
    f->curve.t_lo = f->curve.t_hi = f->curve.s_lo = f->curve.s_hi = BF_NONE;
    f->zero.v = f->stop.v = BF_NONE;
    if (!g) return -1;
    f->lact_running = bc_lact_fan_running(t_root());   /* (the fan's own test: its socket or a lact* process; 3.0 phase 10 triple check) */
    f->lact_enabled = bc_lact_enabled(t_root());
    f->cc_running = bc_coolercontrol_running(t_root());
    f->cc_enabled = bc_coolercontrol_enabled(t_root());
    f->cc_owns = gtune_cc_owns_fan(st, f->cc_why, sizeof f->cc_why);   /* (owner F6: the service's word) */
    /* never woken for this. RTM review L42: the snapshot g may be old (the page's last refresh, a read before a change that
       waited, a read before the "Type yes" prompt), so the card's runtime state is looked at again right before the fan
       files are opened, as the expert pages do (3.0 phase 12) */
    if (g->asleep || bc_card_asleep(t_root(), g->card)) { f->asleep = 1; return 0; }
    {
        static const struct { const char *file, *head, *key; int which; } F[] = {
            { "fan_curve", NULL, NULL, 0 },
            { "fan_zero_rpm_enable", "FAN_ZERO_RPM_ENABLE", "ZERO_RPM_ENABLE", 1 },
            { "fan_zero_rpm_stop_temperature", "FAN_ZERO_RPM_STOP_TEMPERATURE", "ZERO_RPM_STOP_TEMPERATURE", 2 } };
        for (k = 0; k < 3; k++) {
            int *state = F[k].which == 0 ? &f->curve_state : F[k].which == 1 ? &f->zero_state : &f->stop_state;
            t_path(p, sizeof p, "/sys/class/drm/%s/device/gpu_od/fan_ctrl/%s", g->card, F[k].file);
            if (!(t = t_slurp(p, 4096, &l, &err))) { *state = err == ENOENT ? 0 : -1; continue; }
            *state = 1;
            if (F[k].which == 0 && bf_parse_curve(t, &f->curve)) *state = -1;
            else if (F[k].which && bf_parse_value(t, F[k].head, F[k].key, F[k].which == 1 ? &f->zero : &f->stop)) *state = -1;
            free(t);
        }
    }
    n = bc_cards(t_root(), cards, BC_MAXGPU, 0);
    for (i = 0; i < n; i++) {
        if (strcmp(cards[i].pci, g->pci) || !cards[i].hwmon[0]) continue;
        {
            static const char *const nm[] = { "pwm1", "pwm1_max", "fan1_input" };
            for (k = 0; k < 3; k++) {
                t_path(p, sizeof p, "/sys/class/drm/%s/device/hwmon/%s/%s", g->card, cards[i].hwmon, nm[k]);
                if ((t = t_slurp(p, 64, &l, &err))) {
                    char *e;
                    long v = strtol(t, &e, 10);
                    if (e != t && v >= 0 && v < 1000000) {
                        if (k == 0) f->pwm = (int)v; else if (k == 1) f->pwm_max = (int)v; else f->rpm = (double)v;
                    }
                    free(t);
                }
            }
            t_path(p, sizeof p, "/sys/class/drm/%s/device/hwmon/%s/pwm1_enable", g->card, cards[i].hwmon);
            f->pwm_enable = !access(p, F_OK);
            if (f->pwm_enable) {
                f->pwm_mode = -2;
                if ((t = t_slurp(p, 16, &l, &err))) {
                    char *e;
                    long v = strtol(t, &e, 10);
                    if (e != t && (*e == '\n' || !*e) && v >= 0 && v <= 9) f->pwm_mode = (int)v;
                    free(t);
                }
            }
        }
        break;
    }
    return 0;
}

int gtune_fan_can(const gtune_status *st, int idx, const gtune_fan *f, char *why, size_t n)
{
    if (n) why[0] = 0;
    if (idx < 0 || idx >= st->ngpu) { snprintf(why, n, "no graphics card"); return 0; }
    if (strcmp(st->gpu[idx].vendor, "amd")) { snprintf(why, n, "SRS changes the fan of AMD cards only"); return 0; }
    if (st->gpu[idx].asleep || (f && f->asleep)) { snprintf(why, n, "the card is powered down (asleep); SRS never wakes it for a change"); return 0; }
    if (f->curve_state != 1) {
        snprintf(why, n, f->curve_state < 0 ? "the card's fan curve file cannot be read as amdgpu prints it" :
                 "this card's driver offers no OverDrive fan curve (amdgpu on RDNA 3 and RDNA 4 cards has one)");
        return 0;
    }
    if (f->lact_running || f->lact_enabled) {
        snprintf(why, n, "LACT %s: LACT controls this card's fan, so SRS never changes it (also not with \"test anyway\"). Change the fan "
                 "in LACT, or stop LACT's service and turn it off at start-up first (that also ends LACT's own settings for the card)",
                 f->lact_running < 0 ? "may be running (the list of running programs cannot be read)" : f->lact_running ? "is running" : "is set to start with the PC");
        return 0;
    }
    if (f->cc_owns) {   /* (owner F6: only while CoolerControl's settings set a graphics card's fan, or cannot be read) */
        snprintf(why, n, "%s", f->cc_why[0] ? f->cc_why : "CoolerControl may control this card's fan, so SRS does not change it");
        return 0;
    }
    if (!gtune_can_write(st, idx, why, n)) return 0;
    return 1;
}

int gtune_fan_curve_ok(const gtune_fan *f, char *why, size_t n)
{
    if (n) why[0] = 0;
    if (bf_check_curve_zero(f->zero_state, &f->zero, f->stop_state, &f->stop, why, n)) return 0;
    if (f->pwm_mode == 1 || f->pwm_mode == 0 || f->pwm_mode == -2 || f->pwm_mode > 2) {
        snprintf(why, n, f->pwm_mode == -2 ? "the card's hwmon pwm1_enable cannot be read, so SRS cannot tell whether a fan program holds the fan at "
                                             "a fixed speed" :
                 f->pwm_mode == 1 ? "the card's fan is on a fixed speed set by a fan program (hwmon pwm1_enable = 1, manual: fancontrol, fan2go or "
                                    "the like): its firmware does not follow a fan curve then. Put the fan back to automatic in that program first" :
                 f->pwm_mode == 0 ? "the card's fan runs at full speed with no control (hwmon pwm1_enable = 0): its firmware does not follow a fan "
                                    "curve then. Put the fan back to automatic in the program that set it first" :
                                    "the card's hwmon pwm1_enable shows a mode SRS does not know, so SRS does not set a curve");
        return 0;
    }
    return 1;
}

void gtune_fan_words(const gtune_fan *f, char *b, size_t n)
{
    char c[300];
    size_t o = 0;
    if (n) b[0] = 0;
#define ADD(...) do { if (o < n) o += (size_t)snprintf(b + o, n - o, __VA_ARGS__); } while (0)
    if (f->asleep) { ADD("the card is asleep (powered down to save energy): its fan files were not read, and it was not woken"); return; }
    if (f->curve_state == 1) ADD("fan curve (hotspot): %s", bf_points_words(f->curve.p, f->curve.n, c, sizeof c));
    else ADD("fan curve: %s", f->curve_state < 0 ? "cannot be read" : "none (the driver offers no OverDrive fan curve)");
    if (f->zero_state == 1) {
        ADD("; fans may stop when cool: %s", f->zero.v ? "on" : "off");
        if (f->zero.v && f->stop_state == 1) ADD(" (below %d C)", f->stop.v);
    }
    if (f->pwm_mode == 1 || f->pwm_mode == 0)
        ADD("; hwmon pwm1_enable = %d (%s: the firmware does not follow a curve)", f->pwm_mode, f->pwm_mode ? "manual, a fixed speed" : "full speed");
    if (f->rpm >= 0 || f->pwm >= 0) ADD("; now");
    if (f->rpm >= 0) ADD(" %.0f RPM", f->rpm);
    if (f->pwm >= 0) ADD("%s %d %%", f->rpm >= 0 ? "," : "", f->pwm * 100 / (f->pwm_max > 0 ? f->pwm_max : 255));
#undef ADD
}

int gtune_fan_send(const gtune_status *st, int idx, int kind, const bf_pt *p, int np, int full_c, int zero_on, int zero_stop,
                   const char *session, gtune_result *r)
{
    const gtune_gpu *g = idx >= 0 && idx < st->ngpu ? &st->gpu[idx] : NULL;
    char req[900], *line = NULL, why[400], pts[BF_POINTS_TEXT];
    size_t l;
    int rc, i;
    memset(r, 0, sizeof *r);
    for (i = 0; i < GTV_N; i++) r->before[i] = r->after[i] = GTN_NONE;
    for (i = 0; i < 3; i++) r->nv_before[i] = r->nv_after[i] = GTN_NONE;
    if (!g) { res_code(r, "no-card", "no graphics card"); return 2; }
    if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) { res_code(r, "no-agreement-user", "this user has not accepted the GPU tuning agreement"); return 2; }
    if (st->svc.state != GSD_RUNNING || !st->svc.socket[0]) {
        gtune_can_write(st, idx, why, sizeof why);
        res_code(r, "no-service", why[0] ? why : "SRS's GPU service is not running");
        return 2;
    }
    if (session && (strlen(session) != 32 || strspn(session, "0123456789abcdef") != 32)) { res_code(r, "bad-request", "not a tuning session's name"); return 2; }
    if (kind == GTF_CURVE && (np < 1 || np > BF_MAX_PTS)) { res_code(r, "bad-request", "no fan curve"); return 2; }
    l = (size_t)snprintf(req, sizeof req, "{\"method\":\"%s\",\"pci\":\"%s\",\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\","
                         "\"subsystem_vendor_id\":\"0x%04x\",\"subsystem_device_id\":\"0x%04x\"",
                         kind == GTF_CURVE ? "gpu_apply_fan_curve" : kind == GTF_ZERO ? "gpu_apply_zero_rpm" : "gpu_reset_fan", g->pci,
                         g->vendor_id & 0xffff, g->device_id & 0xffff, g->sub_vendor & 0xffff, g->sub_device & 0xffff);
#define ADD(...) do { if (l < sizeof req) l += (size_t)snprintf(req + l, sizeof req - l, __VA_ARGS__); } while (0)
    if (kind == GTF_CURVE) ADD(",\"fan_curve\":\"%s\",\"fan_full_c\":%d", bf_points_text(p, np, pts, sizeof pts), full_c);
    else if (kind == GTF_ZERO) {
        ADD(",\"zero_rpm\":%s", zero_on ? "true" : "false");
        if (zero_stop != BF_NONE) ADD(",\"zero_rpm_stop_c\":%d", zero_stop);
    }
    if (session) ADD(",\"session\":\"%s\"", session);
    ADD("}\n");
#undef ADD
    if (l >= sizeof req) { res_code(r, "bad-request", "the request would be too long"); return 2; }
    gtune_lact_backup();   /* the LACT fingerprint, as before every change */
    rc = bd_send(st->svc.socket, req, BD_WRITE_WAIT_MS, &line);
    if (rc == -1 || rc == -2) { res_code(r, "no-service", "SRS's GPU service does not answer the connection"); return 2; }
    r->sent = 1;
    if (rc) { r->unknown = 1; res_code(r, "timeout", "SRS's GPU service gave no whole answer within 30 s"); return 1; }
    if (!js_true(js_key(line, "ok"))) {
        char code[32] = "", err[sizeof r->error];
        js_text(js_key(line, "code"), code, sizeof code);
        js_text(js_key(line, "error"), err, sizeof err);
        res_code(r, code[0] ? code : "unknown", err[0] ? err : "an answer SRS does not understand");
        free(line);
        return 1;
    }
    r->changed = js_true(js_key(js_key(line, "result"), "changed"));
    js_text(js_key(js_key(line, "result"), "note"), r->note, sizeof r->note);
    r->ok = 1;
    free(line);
    return 0;
}

/* ------------------------------------------------------------------ 3.0, owner F4: programs that conflict with SRS's GPU service */
/* the test seams (SRS_TEST_PKEXEC / SRS_TEST_SYSTEMCTL: stand-ins) only with SRS_TESTING=1 and an absolute made-up root */
static int conf_seams(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1") && t_root()[0]; }
static const char *conf_prog(const char *test_env, const char *a, const char *b)
{
    const char *e = conf_seams() ? getenv(test_env) : NULL;
    if (e && e[0] == '/') return e;
    if (conf_seams() || getenv("SRS_TESTING")) return NULL;   /* a test never runs the real pkexec or systemctl */
    if (!access(a, X_OK)) return a;
    if (!access(b, X_OK)) return b;
    return NULL;
}
static const char *conf_systemctl(void) { return conf_prog("SRS_TEST_SYSTEMCTL", "/usr/bin/systemctl", "/bin/systemctl"); }
static const char *conf_pkexec(void) { return conf_prog("SRS_TEST_PKEXEC", "/usr/bin/pkexec", "/bin/pkexec"); }

static void conf_add(char *b, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void conf_add(char *b, size_t n, const char *fmt, ...)
{
    size_t l = strlen(b);
    va_list ap;
    if (l >= n) return;
    va_start(ap, fmt);
    vsnprintf(b + l, n - l, fmt, ap);
    va_end(ap);
}
static void conf_unit(gtune_conflicts *c, const char *u)
{
    if (c->nunit >= GTC_MAXUNIT) return;
    snprintf(c->unit[c->nunit++], sizeof c->unit[0], "%s", u);
    conf_add(c->units, sizeof c->units, "%s%s", c->units[0] ? " " : "", u);
}

/* systemctl VERB --quiet -- UNIT as this user (no root needed for these two questions); 1 = yes, 0 = no, -1 = cannot ask.
   (Second Fable check L4) the window asks from its main thread: the answer comes within CONF_ASK_MS or not at all (a stuck
   systemctl - a hung D-Bus - is killed and counts as "cannot say", which keeps the unit in the list: the safe side), and
   the page's refreshes take an answer of the last CONF_CACHE_MS (conf_ask_cached); the result after a switch-off always
   asks again (conf_ask) and drops the remembered answers */
#define CONF_ASK_MS 3000
#define CONF_CACHE_MS 10000
static int conf_ask(const char *verb, const char *unit)
{
    const char *sc = conf_systemctl();
    pid_t pid;
    int st, waited = 0;
    if (!sc) return -1;
    if ((pid = fork()) < 0) return -1;
    if (!pid) {
        int dn = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (dn >= 0) { dup2(dn, 0); dup2(dn, 1); dup2(dn, 2); }
        execl(sc, sc, verb, "--quiet", "--", unit, (char *)NULL);
        _exit(127);
    }
    for (;;) {
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) break;
        if (r < 0 && errno != EINTR) return -1;
        if (waited >= CONF_ASK_MS) {   /* it does not answer: ended, and "cannot say" */
            kill(pid, SIGKILL);
            while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
            return -1;
        }
        { struct timespec ts = { 0, 10 * 1000000L }; nanosleep(&ts, NULL); }
        waited += 10;
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) == 0 : -1;
}
static struct { char key[80]; int ans; long long at_ms; } conf_cache[4];
static long long conf_now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static void conf_cache_drop(void) { memset(conf_cache, 0, sizeof conf_cache); }
static int conf_ask_cached(const char *verb, const char *unit)
{
    char key[80];
    long long now = conf_now_ms();
    size_t i, old = 0;
    int a;
    snprintf(key, sizeof key, "%s %s", verb, unit);
    for (i = 0; i < sizeof conf_cache / sizeof conf_cache[0]; i++) {
        if (conf_cache[i].key[0] && !strcmp(conf_cache[i].key, key) && now - conf_cache[i].at_ms < CONF_CACHE_MS) return conf_cache[i].ans;
        if (conf_cache[i].at_ms < conf_cache[old].at_ms) old = i;
    }
    a = conf_ask(verb, unit);
    for (i = 0; i < sizeof conf_cache / sizeof conf_cache[0]; i++) if (!strcmp(conf_cache[i].key, key)) old = i;
    snprintf(conf_cache[old].key, sizeof conf_cache[old].key, "%s", key);
    conf_cache[old].ans = a;
    conf_cache[old].at_ms = now;
    return a;
}

void gtune_conflicts_read(const gtune_status *st, gtune_conflicts *c)
{
    char how[200], tool[80];
    int tb, i, nv = 0;
    memset(c, 0, sizeof *c);
    tb = bc_tux_burner_found(t_root(), how, sizeof how);
    if (tb == 1) {   /* installed, not seen running: a unit counts while it is enabled or running (or systemctl cannot say) */
        static const char *const tu[] = { "tux-burnerd.socket", "tux-burnerd.service" };
        size_t k;
        for (k = 0; k < 2; k++)
            if (bc_unit_there(t_root(), tu[k]) && (conf_ask_cached("is-enabled", tu[k]) != 0 || conf_ask_cached("is-active", tu[k]) != 0)) conf_unit(c, tu[k]);
        if (!c->nunit)
            conf_add(c->alongside, sizeof c->alongside, "Tux Burner is installed, but its service is switched off, so nothing needs switching "
                     "off. Its files and profiles are kept (Import from Tux Burner... reads them).\n");
    } else if (tb == 2) {   /* it runs */
        if (bc_unit_there(t_root(), "tux-burnerd.socket")) conf_unit(c, "tux-burnerd.socket");
        conf_unit(c, "tux-burnerd.service");
    }
    if (c->nunit) {
        conf_add(c->list, sizeof c->list, "- Tux Burner (%s): SRS 3.0 replaces Tux Burner, and the two GPU services cannot run together.\n", how);
        c->n++;
    } else if (tb == 3)
        conf_add(c->alongside, sizeof c->alongside, "Tux Burner's files are in /var/opt/tux-burner, but no service of it is set up or running, so "
                 "nothing needs switching off. Its files and profiles are kept (Import from Tux Burner... reads them).\n");
    if (bc_corectrl_running(t_root()) == 1) {
        conf_add(c->list, sizeof c->list, "- CoreCtrl (its helper corectrl_helper runs): it has no service SRS can switch off - quit CoreCtrl, "
                 "and take it out of the programs that start when you log in.\n");
        c->n++;
        c->quit = 1;
    }
    for (i = 0; st && i < st->ngpu; i++) if (gtune_is_nvidia(&st->gpu[i])) nv = 1;
    if (nv && bc_nv_tool_running(t_root(), tool, sizeof tool) == 1) {
        conf_add(c->list, sizeof c->list, "- %s: it changes NVIDIA cards too - quit it while SRS tunes your card.\n", tool[0] ? tool : "an NVIDIA tuning tool");
        c->n++;
        c->quit = 1;
    }
    /* never switched off: SRS works alongside them */
    if (bc_lact_running(t_root()))
        conf_add(c->alongside, sizeof c->alongside, "LACT runs: SRS works alongside it and never switches it off. While LACT runs, SRS's GPU service "
                 "changes nothing on a card unless the administrator allows Test anyway; Save for LACT... gives LACT a profile of your values.\n");
    {   /* CoolerControl: the service's answer (owner F6, status "coolercontrol"; only the service can read CoolerControl's
           settings) says whether it controls a graphics card's fan - the same rule as gtune_cc_owns_fan: "reads-only" counts only
           while the list of running programs can be read; no answer = the rule as it is */
        int run = bc_coolercontrol_running(t_root()), on = bc_coolercontrol_enabled(t_root());
        const gtune_svc *sv = st ? &st->svc : NULL;
        const char *cs = sv && sv->state == GSD_RUNNING ? sv->cc_state : "";
        if (run == 1 || on == 1 || (cs[0] && strcmp(cs, "none"))) {
            char tail[400];
            if (!strcmp(cs, "reads-only") && run >= 0)
                snprintf(tail, sizeof tail, "It does not control this card's fan (SRS's GPU service read its settings: it only reads the "
                         "card's temperature), so it does not keep SRS off the fan.");
            else if (!strcmp(cs, "controls"))
                snprintf(tail, sizeof tail, "It controls a graphics card's fan (device settings for %.200s): SRS leaves that fan to CoolerControl.",
                         sv->cc_devices[0] ? sv->cc_devices : "a graphics card");
            else if (!strcmp(cs, "unknown"))
                snprintf(tail, sizeof tail, "SRS's GPU service could not read CoolerControl's settings, so SRS leaves the graphics cards' fans "
                         "to CoolerControl.");
            else snprintf(tail, sizeof tail, "While CoolerControl may drive a graphics card's fan, SRS leaves that card's fan to CoolerControl.");
            conf_add(c->alongside, sizeof c->alongside, "CoolerControl %s: SRS works alongside it and never switches it off (it may drive your "
                     "case fans). %s\n", run == 1 ? "runs" : on == 1 ? "is set to start with the PC" : "runs (says SRS's GPU service)", tail);
        }
    }
}

void gtune_conflicts_text(const gtune_conflicts *c, char *b, size_t n)
{
    if (!n) return;
    b[0] = 0;
    if (c->n) {
        conf_add(b, n, "To tune your graphics card, SRS needs these programs switched off:\n%s", c->list);
        if (c->nunit)
            conf_add(b, n, "When you type I ACCEPT, SRS switches their services off (systemctl disable --now %s). Their files and settings are "
                     "kept; you can switch them on again with systemctl enable --now %s.\n", c->units, c->units);
        if (c->quit) conf_add(b, n, "%s programs without a service SRS can switch off yourself: SRS's GPU service refuses every change while "
                              "they run.\n", c->nunit ? "Quit the" : "Quit these");
    }
    if (c->alongside[0]) conf_add(b, n, "%s%s", b[0] ? "\n" : "", c->alongside);
}

int gtune_switch_off_argv(const gtune_conflicts *c, const char **argv, int max, char *why, size_t n)
{
    const char *pk = conf_pkexec(), *sc = conf_systemctl();
    int k = 0, i;
    if (n) why[0] = 0;
    if (!c->nunit) { snprintf(why, n, "there is no service to switch off"); return -1; }
    if (!sc) { snprintf(why, n, "systemctl was not found"); return -1; }
    if (geteuid() != 0) {   /* (as root: systemctl itself, no pkexec) */
        if (!pk) { snprintf(why, n, "pkexec was not found, so SRS cannot ask for the administrator password: switch them off with "
                            "sudo systemctl disable --now %s", c->units); return -1; }
        argv[k++] = pk;
    }
    if (k + 5 + c->nunit > max) { snprintf(why, n, "too many units"); return -1; }
    argv[k++] = sc; argv[k++] = "disable"; argv[k++] = "--now"; argv[k++] = "--";
    for (i = 0; i < c->nunit; i++) argv[k++] = c->unit[i];
    argv[k] = NULL;
    return 0;
}

int gtune_switch_off_result(const gtune_conflicts *c, int ran, int wait_status, const char *err, char *out, size_t n)
{
    int i, all = 1, code = ran && WIFEXITED(wait_status) ? WEXITSTATUS(wait_status) : -1;
    if (!n) return 1;
    out[0] = 0;
    conf_cache_drop();   /* (L4: after a switch-off the page asks systemctl again) */
    if (ran && geteuid() != 0 && (code == 126 || code == 127)) {
        snprintf(out, n, "Not changed: the administrator password was not given, so %s %s still on as before. SRS's GPU service refuses "
                 "every change while they run: press Switch them off... on the SRS Burner tab's Try a setting page to try again, or run "
                 "sudo systemctl disable --now %s.", c->units, c->nunit > 1 ? "are" : "is", c->units);
        return 2;
    }
    int act[GTC_MAXUNIT], en[GTC_MAXUNIT], still = 0;
    char how[300] = "";
    for (i = 0; i < c->nunit; i++) {
        act[i] = conf_ask("is-active", c->unit[i]);
        en[i] = conf_ask("is-enabled", c->unit[i]);
        if (act[i] != 0 || en[i] != 0) all = 0;
    }
    /* (second Fable check M3) systemctl says off - but is Tux Burner still in SRS's way (what the GPU service refuses on: its
       socket, a process)? A unit that is not there answers "off" too (tux-burnerd started by hand) */
    if (all) still = bc_tux_burner_still(t_root(), how, sizeof how);
    for (i = 0; i < c->nunit; i++) {
        if (act[i] == 0 && en[i] == 0)
            conf_add(out, n, still ? "%s: systemctl says it is off (not running, does not start with the PC).\n" :
                     "%s: switched off (not running, does not start with the PC).\n", c->unit[i]);
        else conf_add(out, n, "%s: NOT switched off (%s).\n", c->unit[i], act[i] == 1 && en[i] == 1 ? "it still runs and still starts with the PC" :
                      act[i] == 1 ? "it still runs" : en[i] == 1 ? "it still starts with the PC" : "systemctl cannot say");
    }
    if (still) {
        conf_add(out, n, "But Tux Burner %s: %s. SRS's GPU service refuses every change while it is there.%s", still == 2 ? "is not gone yet" :
                 "still runs", how, still == 1 ? " Quit it (sudo pkill -x tux-burnerd), then press Switch them off... again." : "");
        return 1;
    }
    if (!all) {
        char e[300] = "";
        if (err && *err) { snprintf(e, sizeof e, "%s", err); e[strcspn(e, "\n")] = 0; }
        conf_add(out, n, "%s%s%sThose programs are still running or set to start: SRS's GPU service refuses every change until they are off. "
                 "Switch them off... on the SRS Burner tab's Try a setting page tries again (or sudo systemctl disable --now %s).",
                 e[0] ? "systemctl said: " : "", e, e[0] ? ". " : "", c->units);
        return 1;
    }
    conf_add(out, n, "Their files and settings are kept; systemctl enable --now %s switches them on again.", c->units);
    return 0;
}

int gtune_switch_off_run(const gtune_conflicts *c, char *out, size_t n)
{
    const char *argv[GTC_MAXUNIT + 8];
    char why[300], err[600] = "";
    int ep[2], st = 0, r;
    pid_t pid;
    ssize_t k;
    size_t el = 0;
    if (gtune_switch_off_argv(c, argv, (int)(sizeof argv / sizeof argv[0]), why, sizeof why)) { snprintf(out, n, "Not switched off: %s.", why); return -1; }
    fflush(NULL);
    if (pipe2(ep, O_CLOEXEC)) { snprintf(out, n, "Not switched off: %s.", strerror(errno)); return -1; }
    if ((pid = fork()) < 0) { close(ep[0]); close(ep[1]); snprintf(out, n, "Not switched off: %s.", strerror(errno)); return -1; }
    if (!pid) {
        dup2(ep[1], 2);
        execv(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(ep[1]);
    while ((k = read(ep[0], err + el, sizeof err - 1 - el)) > 0 || (k < 0 && errno == EINTR)) if (k > 0) el += (size_t)k;
    close(ep[0]);
    err[el] = 0;
    while ((r = waitpid(pid, &st, 0)) < 0 && errno == EINTR) { }
    return gtune_switch_off_result(c, r == pid, st, err, out, n);
}
