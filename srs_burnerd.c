/* srs_burnerd.c - srs-burnerd, SRS Burner's GPU service (SRS 3.0, design 2.4 - 2.7). THIS VERSION ONLY READS.
 *
 * A small root service: it answers SRS's window and command line on a local socket (one JSON object per line each
 * way) and is, from a later 3.0 build on, the only part of SRS that will ever change a graphics card's settings. In
 * this build it knows three read requests (status, gpu_capabilities, gpu_telemetry) and nothing that writes.
 *
 *   srs-burnerd                     serve (started by systemd through srs-burnerd.socket)
 *   srs-burnerd --setup [--user N]  allow a user and switch the service on (root: pkexec srs-burnerd --setup)
 *   srs-burnerd --remove [--user N] switch it off again and remove its settings (or only take one user off the list)
 *   srs-burnerd --paths | --version | --help
 *
 * Who may connect: the socket is mode 0666 and the real gate is the caller's user id from the kernel (SO_PEERCRED),
 * checked against "allowed_uids" in /etc/srs-burner/srs-burnerd.conf. No file, or an empty list = EVERYBODY is
 * refused (fail closed), root included. With at least one user listed, root is allowed too. The settings file must be
 * a plain file owned by root that nobody else can change, in a folder only root may write; otherwise everybody is
 * refused as well. The caller is checked at the door (before it gets a thread or a connection place: 8 in all, 4 per
 * user) and again before every answer; refusals are logged at most once per user every 10 s.
 *
 * Test switches (a fake /sys, a socket and settings file in a scratch folder, a stand-in for systemctl, a short idle
 * time, another owner for the settings file and another user id for the caller) exist ONLY in the test build (make test-burnerd compiles with -DSRS_BURNERD_TEST, which no package ships) and
 * work there only with SRS_TESTING=1; the test build refuses to run at all without them. A normal build ignores every
 * one of those variables (design 2.7: "test switches are ignored on real hardware").
 *
 * Based on Tux Burner's service (tux-burnerd, from PenguinBurner's daemon; its server.rs): the socket server's rules
 * (a world-connectable socket gated by the peer's user id, an empty list fails closed, a bounded request line), ported
 * to C for SRS. Tux Burner is Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek; both
 * GPL-3.0-or-later. Changes from it: written in C; the
 * allowed users are a settings file, not an environment variable; root is refused too while the list is empty; the
 * request line is at most 64 KB; the socket is made by systemd (srs-burnerd.socket).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_api.h"
#include "burnerd_req.h"
#include "srs.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define BD_SOCKET "/run/srs-burnerd.sock"
#define BD_CONFDIR "/etc/srs-burner"
#define BD_CONFIG BD_CONFDIR "/srs-burnerd.conf"
#define BD_PROGRAM "/usr/lib/srs/srs-burnerd"
#define BD_TB_SOCKET "/run/tux-burnerd.sock"
#define BD_MAX_CONN 8               /* connections served at the same time */
#define BD_MAX_PER_UID 4            /* ... of them by one user */
#define BD_STUCK_MS 10000           /* an answer that takes longer than this counts as stuck (watchdog) */
#define BD_LOG_EVERY_MS 10000       /* at most one refusal line per user in this time */
#define BD_IDLE_MS 10000            /* a connection that sends nothing for this long is closed */
#define BD_SEND_MS 5000
#define BD_MAX_UIDS 16
static const char *const systemctl_paths[] = { "/usr/bin/systemctl", "/bin/systemctl" };

typedef struct {
    char root[200];                 /* in front of /sys, /proc, /run/lactd.sock: "" = the real system */
    char socket[108], config[220], confdir[220], tb_socket[300], systemctl[220];
    int test;                       /* the test build, run by a test (SRS_TESTING=1) */
    int idle_ms;
    long owner_uid;                 /* who must own the settings file and its folder: root (tests: see paths_init) */
    long peer_uid;                  /* tests only: the caller's user id as the service shall see it; -1 = the real one */
} bd_paths;

extern char **environ;
static bd_paths P;
static volatile sig_atomic_t stop_now;
static pthread_mutex_t conn_lock = PTHREAD_MUTEX_INITIALIZER;
/* the connections being served: one slot each, taken only AFTER the caller's user id passed the list */
static struct { int used; unsigned uid; long long busy_since; } slots[BD_MAX_CONN];
static long long last_progress;     /* when an answer last went out (the watchdog's "still working") */

static void logf_(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void logf_(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("srs-burnerd: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

#ifdef SRS_BURNERD_TEST
#define TEST_BUILD 1
#else
#define TEST_BUILD 0
#endif

/* ------------------------------------------------------------------ paths (and the test build's switches) */
static int paths_init(char *why, size_t n)
{
    size_t k;
    memset(&P, 0, sizeof P);
    snprintf(P.socket, sizeof P.socket, "%s", BD_SOCKET);
    snprintf(P.config, sizeof P.config, "%s", BD_CONFIG);
    snprintf(P.confdir, sizeof P.confdir, "%s", BD_CONFDIR);
    snprintf(P.tb_socket, sizeof P.tb_socket, "%s", BD_TB_SOCKET);
    for (k = 0; k < sizeof systemctl_paths / sizeof systemctl_paths[0]; k++)
        if (!access(systemctl_paths[k], X_OK)) { snprintf(P.systemctl, sizeof P.systemctl, "%s", systemctl_paths[k]); break; }
    P.idle_ms = BD_IDLE_MS;
    P.owner_uid = 0;
    P.peer_uid = -1;
    why[0] = 0;
    (void)n;
#ifdef SRS_BURNERD_TEST
    {
        const char *t = getenv("SRS_TESTING"), *root = getenv("SRS_TEST_SYSFS_ROOT"), *sock = getenv("SRS_BURNERD_SOCKET");
        const char *conf = getenv("SRS_BURNERD_CONFIG"), *sc = getenv("SRS_BURNERD_SYSTEMCTL"), *idle = getenv("SRS_BURNERD_TEST_IDLE_MS");
        char *slash;
        if (!t || strcmp(t, "1") || !root || root[0] != '/' || strlen(root) >= sizeof P.root || !strcmp(root, "/") ||
            !sock || sock[0] != '/' || strlen(sock) >= sizeof P.socket || !conf || conf[0] != '/' || strlen(conf) >= sizeof P.config) {
            snprintf(why, n, "this is srs-burnerd's TEST build: it runs only inside SRS's tests, with SRS_TESTING=1, "
                             "SRS_TEST_SYSFS_ROOT (a made-up /sys), SRS_BURNERD_SOCKET and SRS_BURNERD_CONFIG all set");
            return -1;
        }
        if (!strcmp(sock, BD_SOCKET) || !strcmp(conf, BD_CONFIG)) { snprintf(why, n, "the test build never uses the real socket or settings file"); return -1; }
        P.test = 1;
        snprintf(P.root, sizeof P.root, "%s", root);
        snprintf(P.socket, sizeof P.socket, "%s", sock);
        snprintf(P.config, sizeof P.config, "%s", conf);
        snprintf(P.confdir, sizeof P.confdir, "%s", conf);
        if ((slash = strrchr(P.confdir, '/')) && slash != P.confdir) *slash = 0;
        snprintf(P.tb_socket, sizeof P.tb_socket, "%s%s", P.root, BD_TB_SOCKET);
        P.systemctl[0] = 0;   /* never the real systemctl from the test build */
        if (sc && sc[0] == '/' && strlen(sc) < sizeof P.systemctl) snprintf(P.systemctl, sizeof P.systemctl, "%s", sc);
        if (idle && atoi(idle) >= 50 && atoi(idle) <= 60000) P.idle_ms = atoi(idle);
        /* the test runs as a normal user, so the settings file belongs to it, not to root: by default that user
           stands in for root. SRS_BURNERD_TEST_OWNER_UID names another owner (to test "not owned by root");
           SRS_BURNERD_TEST_PEER_UID makes the service see the caller as that user (0 = root, or a stranger) */
        P.owner_uid = (long)geteuid();
        {
            const char *ow = getenv("SRS_BURNERD_TEST_OWNER_UID"), *pu = getenv("SRS_BURNERD_TEST_PEER_UID");
            if (ow && *ow >= '0' && *ow <= '9') P.owner_uid = atol(ow);
            if (pu && *pu >= '0' && *pu <= '9') P.peer_uid = atol(pu);
        }
    }
#endif
    return 0;
}

/* ------------------------------------------------------------------ the allowed users */
/* the folder of the settings file must be root's alone: otherwise another user could swap the file */
static int dir_ok(char *why, size_t n)
{
    struct stat st;
    if (lstat(P.confdir, &st)) return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(st.st_mode) || (long)st.st_uid != P.owner_uid || (st.st_mode & 022)) {
        snprintf(why, n, "the folder %s must belong to root and be writable by root only", P.confdir);
        return -1;
    }
    return 1;
}

/* the last settings file read, by its identity: it is read again only when it changed */
static pthread_mutex_t cfg_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { int valid, count; dev_t dev; ino_t ino; struct timespec mtim, ctim; off_t size; unsigned uids[BD_MAX_UIDS]; char why[300]; } cfg;

static int parse_allowed(char *buf, unsigned *uids, int max, char *why, size_t n)
{
    char *line, *save = NULL;
    int count = 0;
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *p = line, *e, *v;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#') continue;
        e = p + strcspn(p, " \t=");
        v = e + strspn(e, " \t");
        if (*v != '=' || (size_t)(e - p) != 12 || strncmp(p, "allowed_uids", 12)) {
            snprintf(why, n, "the settings file %s has a line srs-burnerd does not know", P.config);
            return -1;
        }
        for (v++; ; ) {
            unsigned long u;
            v += strspn(v, " \t,");
            if (!*v || *v == '#') break;
            if (*v < '0' || *v > '9') { snprintf(why, n, "allowed_uids in %s must be user numbers", P.config); return -1; }
            errno = 0;
            u = strtoul(v, &e, 10);
            if (errno || u > 2147483647UL || (*e && *e != ',' && *e != ' ' && *e != '\t' && *e != '#')) {
                snprintf(why, n, "allowed_uids in %s must be user numbers", P.config);
                return -1;
            }
            if (count >= max) { snprintf(why, n, "allowed_uids in %s lists more than %d users", P.config, max); return -1; }
            uids[count++] = (unsigned)u;
            v = e;
        }
    }
    if (!count) snprintf(why, n, "srs-burnerd is not set up for any user (the list of allowed users is empty)");
    return count;
}

/* the users in the settings file. Returns how many (0 = nobody), or -1 when the file must not be trusted. The file is
   opened first (never through a symbolic link) and then checked by its handle, so it cannot be swapped in between */
static int load_allowed(unsigned *uids, int max, char *why, size_t n)
{
    struct stat st;
    char buf[16385];
    int fd, count, d;
    ssize_t r;
    size_t got = 0;
    why[0] = 0;
    if ((d = dir_ok(why, n)) <= 0) {
        if (!d) snprintf(why, n, "srs-burnerd is not set up for any user yet");
        else if (!why[0]) snprintf(why, n, "the folder %s cannot be checked (%s)", P.confdir, strerror(errno));
        return d;
    }
    if ((fd = open(P.config, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NOCTTY | O_NONBLOCK)) < 0) {
        if (errno == ENOENT) { snprintf(why, n, "srs-burnerd is not set up for any user yet"); return 0; }
        if (errno == ELOOP) snprintf(why, n, "the settings file %s is a symbolic link", P.config);
        else snprintf(why, n, "the settings file %s cannot be read (%s)", P.config, strerror(errno));
        return -1;
    }
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); snprintf(why, n, "the settings file %s is not a plain file", P.config); return -1; }
    if ((long)st.st_uid != P.owner_uid || (st.st_mode & 022)) {
        close(fd);
        snprintf(why, n, "the settings file %s must belong to root and be writable by root only", P.config);
        return -1;
    }
    pthread_mutex_lock(&cfg_lock);
    if (cfg.valid && cfg.dev == st.st_dev && cfg.ino == st.st_ino && cfg.size == st.st_size &&
        cfg.mtim.tv_sec == st.st_mtim.tv_sec && cfg.mtim.tv_nsec == st.st_mtim.tv_nsec &&
        cfg.ctim.tv_sec == st.st_ctim.tv_sec && cfg.ctim.tv_nsec == st.st_ctim.tv_nsec) {
        count = cfg.count;
        if (count > 0) memcpy(uids, cfg.uids, (size_t)(count < max ? count : max) * sizeof *uids);
        snprintf(why, n, "%s", cfg.why);
        pthread_mutex_unlock(&cfg_lock);
        close(fd);
        return count;
    }
    pthread_mutex_unlock(&cfg_lock);
    while (got < sizeof buf - 1 && (r = read(fd, buf + got, sizeof buf - 1 - got)) > 0) got += (size_t)r;
    close(fd);
    if (got >= sizeof buf - 1) { snprintf(why, n, "the settings file %s is too long", P.config); return -1; }
    buf[got] = 0;
    count = parse_allowed(buf, uids, max, why, n);
    pthread_mutex_lock(&cfg_lock);
    cfg.valid = 1;
    cfg.count = count;
    cfg.dev = st.st_dev; cfg.ino = st.st_ino; cfg.size = st.st_size; cfg.mtim = st.st_mtim; cfg.ctim = st.st_ctim;
    if (count > 0) memcpy(cfg.uids, uids, (size_t)(count < BD_MAX_UIDS ? count : BD_MAX_UIDS) * sizeof *uids);
    snprintf(cfg.why, sizeof cfg.why, "%s", why);
    pthread_mutex_unlock(&cfg_lock);
    return count;
}

/* 1 = this user may use the service. code/msg: the refusal */
static int uid_allowed(unsigned uid, const char **code, char *msg, size_t n)
{
    unsigned uids[BD_MAX_UIDS];
    char why[300];
    int c = load_allowed(uids, BD_MAX_UIDS, why, sizeof why), i;
    if (c > 0) {
        if (uid == 0) return 1;
        for (i = 0; i < c; i++) if (uids[i] == uid) return 1;
        *code = "not-allowed";
        snprintf(msg, n, "this user (user id %u) is not allowed to use srs-burnerd. To allow it, run as this user: "
                         "pkexec %s --setup", uid, BD_PROGRAM);
        return 0;
    }
    *code = c == 0 ? "not-set-up" : "bad-settings";
    snprintf(msg, n, "%s, so nobody is allowed in. Set it up: pkexec %s --setup", why, BD_PROGRAM);
    return 0;
}

/* the caller's user id from the kernel (tests may make the service see another one); -1 = unknown */
static long peer_uid(int fd)
{
    struct ucred cr;
    socklen_t cl = sizeof cr;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cr, &cl) || cl != sizeof cr) return -1;
    return P.peer_uid >= 0 ? P.peer_uid : (long)cr.uid;
}

/* a refusal goes to the log at most once per user every 10 s, with how many were not logged in between */
static void log_refusal(unsigned uid, const char *code)
{
    static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
    static struct { int used; unsigned uid; long long last; unsigned long quiet; } t[32];
    struct timespec ts;
    long long now;
    int i, k = -1, oldest = 0;
    unsigned long quiet = 0;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    now = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    pthread_mutex_lock(&lk);
    for (i = 0; i < 32; i++) {
        if (t[i].used && t[i].uid == uid) { k = i; break; }
        if (!t[i].used || t[i].last < t[oldest].last) oldest = i;
    }
    if (k < 0) { k = oldest; t[k].used = 1; t[k].uid = uid; t[k].last = now - BD_LOG_EVERY_MS - 1; t[k].quiet = 0; }
    if (now - t[k].last < BD_LOG_EVERY_MS) { t[k].quiet++; pthread_mutex_unlock(&lk); return; }
    quiet = t[k].quiet;
    t[k].quiet = 0;
    t[k].last = now;
    pthread_mutex_unlock(&lk);
    if (quiet) logf_("refused user id %u (%s); %lu more refusals of this user were not logged", uid, code, quiet);
    else logf_("refused a connection of user id %u (%s)", uid, code);
}

/* ------------------------------------------------------------------ systemd: socket activation and notifications */
static void sd_notify_(const char *msg)
{
    const char *e = getenv("NOTIFY_SOCKET");
    struct sockaddr_un a;
    socklen_t al;
    size_t l;
    int fd;
    if (!e || (e[0] != '/' && e[0] != '@') || (l = strlen(e)) >= sizeof a.sun_path) return;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path, e, l);
    if (e[0] == '@') a.sun_path[0] = 0;   /* the abstract name space */
    al = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + l);
    if ((fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0)) < 0) return;
    if (sendto(fd, msg, strlen(msg), MSG_NOSIGNAL, (struct sockaddr *)&a, al) < 0) logf_("could not tell systemd \"%s\": %s", msg, strerror(errno));
    close(fd);
}

/* the socket systemd made for us (srs-burnerd.socket), or -1 */
static int activated_fd(void)
{
    const char *pid = getenv("LISTEN_PID"), *fds = getenv("LISTEN_FDS");
    struct stat st;
    int fd = 3, yes = 0;
    socklen_t l = sizeof yes;
    if (!pid || !fds || atol(pid) != (long)getpid()) return -1;
    unsetenv("LISTEN_PID"); unsetenv("LISTEN_FDS"); unsetenv("LISTEN_FDNAMES");
    if (strcmp(fds, "1")) { logf_("systemd handed over %s sockets; srs-burnerd expects exactly one", fds); return -2; }
    if (fstat(fd, &st) || !S_ISSOCK(st.st_mode) || getsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, &yes, &l) || !yes) {
        logf_("the socket systemd handed over is not a listening socket");
        return -2;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

static int bind_own(dev_t *dev, ino_t *ino)
{
    struct sockaddr_un a;
    struct stat st;
    mode_t old;
    int fd;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%s", P.socket);
    if (!lstat(P.socket, &st)) {
        if (!S_ISSOCK(st.st_mode)) { logf_("%s is there and is not a socket; it is left alone", P.socket); return -1; }
        /* somebody listening there (systemd's srs-burnerd.socket, or another srs-burnerd)? Then its socket is left
           alone and this one does not start; only a socket nobody answers is an old one to replace */
        if ((fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)) >= 0) {
            int live = !connect(fd, (struct sockaddr *)&a, sizeof a);
            close(fd);
            if (live) { logf_("something already listens on %s (srs-burnerd.socket or another srs-burnerd); not starting a second one", P.socket); return -1; }
        }
        unlink(P.socket);   /* a socket left behind by an earlier run */
    }
    if ((fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)) < 0) return -1;
    old = umask(0111);   /* the socket file gets 0666: the real gate is the caller's user id */
    if (bind(fd, (struct sockaddr *)&a, sizeof a)) { umask(old); logf_("cannot listen on %s: %s", P.socket, strerror(errno)); close(fd); return -1; }
    umask(old);
    if (listen(fd, 16)) { close(fd); return -1; }
    if (!lstat(P.socket, &st)) { *dev = st.st_dev; *ino = st.st_ino; }
    return fd;
}

/* ------------------------------------------------------------------ one connection */
static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int send_all(int fd, const char *b, size_t n)
{
    long long end = now_ms() + BD_SEND_MS;
    while (n) {
        ssize_t w = send(fd, b, n, MSG_NOSIGNAL | MSG_DONTWAIT);
        struct pollfd pf = { fd, POLLOUT, 0 };
        int left;
        if (w > 0) { b += w; n -= (size_t)w; continue; }
        if (w < 0 && errno != EAGAIN && errno != EINTR) return -1;
        if ((left = (int)(end - now_ms())) <= 0 || poll(&pf, 1, left) <= 0) return -1;
    }
    return 0;
}

static void send_error(int fd, const char *code, const char *msg)
{
    bd_buf o = { 0 };
    bd_error(&o, code, msg);
    if (o.b) send_all(fd, o.b, o.n);
    bd_buf_free(&o);
}

/* the same, but never waits: at the door a caller that does not read gets nothing */
static void send_error_now(int fd, const char *code, const char *msg)
{
    bd_buf o = { 0 };
    bd_error(&o, code, msg);
    if (o.b && send(fd, o.b, o.n, MSG_NOSIGNAL | MSG_DONTWAIT) < 0) { /* the caller gave up already */ }
    bd_buf_free(&o);
}

static void slot_free(int k)
{
    pthread_mutex_lock(&conn_lock);
    slots[k].used = 0;
    slots[k].busy_since = 0;
    pthread_mutex_unlock(&conn_lock);
}

static void slot_busy(int k, int busy)
{
    struct timespec ts;
    long long now;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    now = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    pthread_mutex_lock(&conn_lock);
    slots[k].busy_since = busy ? now : 0;
    if (!busy) last_progress = now;
    pthread_mutex_unlock(&conn_lock);
}

typedef struct { int fd, slot; unsigned uid; } conn_arg;

/* one connection of a user who passed the list at the door; the list is checked again before every answer */
static void *conn_main(void *arg)
{
    conn_arg ca = *(conn_arg *)arg;
    int fd = ca.fd;
    const char *code = NULL;
    char msg[400], *buf = NULL;
    size_t have = 0;
    long long idle_end;
    bd_buf o = { 0 };
    free(arg);
    if (!(buf = malloc(BD_MAX_LINE + 2))) goto out;
    idle_end = now_ms() + P.idle_ms;
    while (!stop_now) {
        char *nl;
        struct pollfd pf = { fd, POLLIN, 0 };
        ssize_t r;
        int left;
        while ((nl = memchr(buf, '\n', have))) {
            size_t len = (size_t)(nl - buf);
            if (len > BD_MAX_LINE) {
                send_error(fd, "too-long", "the request line is longer than 65536 bytes");
                goto out;
            }
            if (len) {   /* an empty line is skipped; it does not count as activity */
                if (!uid_allowed(ca.uid, &code, msg, sizeof msg)) {   /* the list may have changed since the door */
                    log_refusal(ca.uid, code);
                    send_error(fd, code, msg);
                    goto out;
                }
                slot_busy(ca.slot, 1);
                bd_answer(P.root, P.test, buf, len, &o);
                slot_busy(ca.slot, 0);
                if (!o.b || send_all(fd, o.b, o.n)) goto out;
                idle_end = now_ms() + P.idle_ms;   /* only an answered request keeps the connection open */
            }
            memmove(buf, nl + 1, have - len - 1);
            have -= len + 1;
        }
        if (have > BD_MAX_LINE) {   /* 64 KB and still no end of line: refused; the rest cannot be read in step */
            send_error(fd, "too-long", "the request line is longer than 65536 bytes");
            goto out;
        }
        if ((left = (int)(idle_end - now_ms())) <= 0) goto out;
        if (left > 250) left = 250;   /* look at stop_now now and then */
        if ((r = poll(&pf, 1, left)) < 0 && errno == EINTR) continue;
        if (r < 0) goto out;
        if (!r) continue;
        r = recv(fd, buf + have, BD_MAX_LINE + 1 - have, MSG_DONTWAIT);
        if (r == 0) goto out;
        if (r < 0) { if (errno == EAGAIN || errno == EINTR) continue; goto out; }
        have += (size_t)r;
    }
out:
    bd_buf_free(&o);
    free(buf);
    close(fd);
    slot_free(ca.slot);
    return NULL;
}

/* the door: who is asking, is that user on the list, is there room. Refusals cost no thread and no slot */
static void admit(int c, pthread_attr_t *at)
{
    static const char busy_line[] = "{\"ok\":false,\"error\":\"srs-burnerd is busy (too many connections); try again in a moment\",\"code\":\"busy\"}\n";
    const char *code = NULL;
    char msg[400];
    long uid = peer_uid(c);
    int k, free_k = -1, mine = 0;
    pthread_t th;
    conn_arg *ca;
    if (uid < 0) {
        send_error_now(c, "not-allowed", "srs-burnerd could not tell which user is asking, so it does not answer");
        close(c);
        return;
    }
    if (!uid_allowed((unsigned)uid, &code, msg, sizeof msg)) {
        log_refusal((unsigned)uid, code);
        send_error_now(c, code, msg);
        close(c);
        return;
    }
    pthread_mutex_lock(&conn_lock);
    for (k = 0; k < BD_MAX_CONN; k++) {
        if (slots[k].used && slots[k].uid == (unsigned)uid) mine++;
        else if (!slots[k].used && free_k < 0) free_k = k;
    }
    if (free_k >= 0 && mine < BD_MAX_PER_UID) { slots[free_k].used = 1; slots[free_k].uid = (unsigned)uid; slots[free_k].busy_since = 0; }
    else free_k = -1;
    pthread_mutex_unlock(&conn_lock);
    if (free_k < 0) {
        if (send(c, busy_line, sizeof busy_line - 1, MSG_NOSIGNAL | MSG_DONTWAIT) < 0) { /* the caller gave up already */ }
        close(c);
        return;
    }
    if (!(ca = malloc(sizeof *ca))) { close(c); slot_free(free_k); return; }
    ca->fd = c;
    ca->slot = free_k;
    ca->uid = (unsigned)uid;
    if (pthread_create(&th, at, conn_main, ca)) { free(ca); close(c); slot_free(free_k); }
}

static void on_signal(int s) { (void)s; stop_now = 1; }

/* is the pool still working? Not when every connection being served has been stuck in one answer (a sysfs read that
   hangs) for BD_STUCK_MS and nothing was answered in that time: then the watchdog is not fed, and systemd restarts us */
static int making_progress(long long now)
{
    int k, active = 0, stuck = 0, ok;
    pthread_mutex_lock(&conn_lock);
    for (k = 0; k < BD_MAX_CONN; k++) {
        if (!slots[k].used) continue;
        active++;
        if (slots[k].busy_since && now - slots[k].busy_since > BD_STUCK_MS) stuck++;
    }
    ok = !(stuck && stuck == active && now - last_progress > BD_STUCK_MS);
    pthread_mutex_unlock(&conn_lock);
    return ok;
}

static int active_count(void)
{
    int k, n = 0;
    pthread_mutex_lock(&conn_lock);
    for (k = 0; k < BD_MAX_CONN; k++) n += slots[k].used;
    pthread_mutex_unlock(&conn_lock);
    return n;
}

static int serve(void)
{
    struct sigaction sa;
    sigset_t block, open_mask;
    pthread_attr_t at;
    dev_t dev = 0;
    ino_t ino = 0;
    const char *wd = getenv("WATCHDOG_USEC"), *wp = getenv("WATCHDOG_PID");
    long long wd_ms = 0, next_wd = 0, end;
    int lfd = activated_fd(), own = 0, left;
    if (lfd == -2) return 1;
    if (lfd < 0) { if ((lfd = bind_own(&dev, &ino)) < 0) return 1; own = 1; }
    if (wd && (!wp || atol(wp) == (long)getpid())) wd_ms = atoll(wd) / 2000;   /* ping at half the watchdog time */
    /* SIGTERM / SIGINT / SIGHUP stay blocked everywhere and are let in only inside ppoll() below, so a signal that
       comes between the stop_now test and the wait is not lost. Connection threads inherit the blocked set */
    sigemptyset(&block);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &block, &open_mask);
    sigdelset(&open_mask, SIGTERM);
    sigdelset(&open_mask, SIGINT);
    sigdelset(&open_mask, SIGHUP);
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    last_progress = now_ms();
    logf_("SRS %s, read-only; listening on %s%s%s%s", SRS_VERSION, own ? P.socket : "the socket from systemd",
          P.test ? " (TEST BUILD, made-up /sys at " : "", P.test ? P.root : "", P.test ? ")" : "");
    if (P.test) logf_("ready");
    sd_notify_("READY=1\nSTATUS=read-only: status, gpu_capabilities, gpu_telemetry");
    while (!stop_now) {
        struct pollfd pf = { lfd, POLLIN, 0 };
        struct timespec ts, *tp = NULL;
        int c;
        if (wd_ms > 0) {
            long long now = now_ms(), t;
            if (now >= next_wd) {
                if (making_progress(now)) sd_notify_("WATCHDOG=1");
                else logf_("every connection is stuck in an answer; not feeding the watchdog");
                next_wd = now + wd_ms;
            }
            t = next_wd - now;
            ts.tv_sec = (time_t)(t / 1000);
            ts.tv_nsec = (long)(t % 1000) * 1000000L;
            tp = &ts;
        }
        if (ppoll(&pf, 1, tp, &open_mask) <= 0) continue;
        if ((c = accept4(lfd, NULL, NULL, SOCK_CLOEXEC)) < 0) continue;
        admit(c, &at);
    }
    sd_notify_("STOPPING=1");
    close(lfd);
    if (own) {   /* remove our socket file, if it is still the one we made */
        struct stat st;
        if (!lstat(P.socket, &st) && S_ISSOCK(st.st_mode) && st.st_dev == dev && st.st_ino == ino) unlink(P.socket);
    }
    /* let the connections end (each looks at stop_now at least every 250 ms); a thread stuck in a read of the
       card's files is not waited for longer than 2 s */
    for (end = now_ms() + 2000; active_count() && (left = (int)(end - now_ms())) > 0; ) {
        struct timespec nap = { 0, 50 * 1000000L };
        (void)left;
        nanosleep(&nap, NULL);
    }
    if (active_count()) logf_("stopped (%d connections still busy)", active_count());
    else logf_("stopped");
    return 0;
}

/* ------------------------------------------------------------------ --setup / --remove */
/* systemctl ARGS... (a fixed path, a clean environment, stdin from /dev/null); 0 = it said yes */
static int run_systemctl(const char *const *args)
{
    char *argv[8];
    char *envp[] = { "PATH=/usr/bin:/bin", "LC_ALL=C", NULL };
    int n = 0, st;
    pid_t pid;
    if (!P.systemctl[0]) { fprintf(stderr, "srs-burnerd: systemctl was not found\n"); return -1; }
    argv[n++] = P.systemctl;
    while (*args && n < 7) argv[n++] = (char *)*args++;
    argv[n] = NULL;
    fflush(NULL);
    if ((pid = fork()) < 0) return -1;
    if (!pid) {
        int dn = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (dn >= 0) dup2(dn, 0);
        execve(P.systemctl, argv, P.test ? environ : envp);   /* the test's stand-in needs its log path */
        _exit(127);
    }
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(st) && !WEXITSTATUS(st) ? 0 : -1;
}

static int write_config(const unsigned *uids, int n)
{
    char tmp[260], body[2048];
    size_t l;
    int fd, i;
    struct stat st;
    char why[300] = "";
    if (lstat(P.confdir, &st)) {
        if (mkdir(P.confdir, 0755)) { fprintf(stderr, "srs-burnerd: cannot make %s: %s\n", P.confdir, strerror(errno)); return -1; }
    }
    if (dir_ok(why, sizeof why) <= 0) {   /* a folder somebody else owns or may write in: never write the list there */
        fprintf(stderr, "srs-burnerd: %s\n", why[0] ? why : "the settings folder cannot be checked");
        return -1;
    }
    l = (size_t)snprintf(body, sizeof body,
        "# srs-burnerd settings (SRS Burner, the GPU service of SRS). Written by \"srs-burnerd --setup\";\n"
        "# change it with srs-burnerd --setup / --remove. See man 8 srs-burnerd.\n"
        "# allowed_uids: the users (user numbers) who may use the service. Root may too, while at least one\n"
        "# user is listed. An empty list lets nobody in.\n"
        "allowed_uids =");
    for (i = 0; i < n && l < sizeof body - 16; i++) l += (size_t)snprintf(body + l, sizeof body - l, "%s %u", i ? "," : "", uids[i]);
    l += (size_t)snprintf(body + l, sizeof body - l, "\n");
    snprintf(tmp, sizeof tmp, "%s/.srs-burnerd.conf.XXXXXX", P.confdir);
    if ((fd = mkostemp(tmp, O_CLOEXEC | O_NOFOLLOW)) < 0) { fprintf(stderr, "srs-burnerd: cannot write in %s: %s\n", P.confdir, strerror(errno)); return -1; }
    if (fchmod(fd, 0644) || write(fd, body, l) != (ssize_t)l || fsync(fd)) {
        fprintf(stderr, "srs-burnerd: cannot write %s: %s\n", tmp, strerror(errno));
        close(fd); unlink(tmp);
        return -1;
    }
    close(fd);
    if (rename(tmp, P.config)) { fprintf(stderr, "srs-burnerd: cannot write %s: %s\n", P.config, strerror(errno)); unlink(tmp); return -1; }
    if ((fd = open(P.confdir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) { fsync(fd); close(fd); }
    return 0;
}

/* the user to allow: --user NAME, else the one who asked through pkexec or sudo */
static int setup_user(const char *name, uid_t *uid, char *nm, size_t n)
{
    const char *env = getenv("PKEXEC_UID") ? getenv("PKEXEC_UID") : getenv("SUDO_UID");
    struct passwd *pw = NULL;
    if (name) pw = getpwnam(name);
    else if (env && *env) pw = getpwuid((uid_t)strtoul(env, NULL, 10));
    if (!name && !(env && *env)) { fprintf(stderr, "srs-burnerd: say which user may use the service: --user NAME\n"); return -1; }
    if (!pw) { fprintf(stderr, "srs-burnerd: there is no user %s\n", name ? name : env); return -1; }
    if (!pw->pw_uid) { fprintf(stderr, "srs-burnerd: root is allowed anyway; name the desktop user with --user NAME\n"); return -1; }
    *uid = pw->pw_uid;
    snprintf(nm, n, "%s", pw->pw_name);
    return 0;
}

static const char *const sc_on[] = { "enable", "--now", "--", "srs-burnerd.socket", NULL };
static const char *const sc_off[] = { "disable", "--now", "--", "srs-burnerd.socket", NULL };
static const char *const sc_stop[] = { "stop", "--", "srs-burnerd.service", NULL };

static int do_setup(const char *name)
{
    unsigned uids[BD_MAX_UIDS];
    char why[300], nm[64];
    uid_t uid;
    struct stat st;
    int n, i, have = 0;
    if (setup_user(name, &uid, nm, sizeof nm)) return 2;
    n = load_allowed(uids, BD_MAX_UIDS, why, sizeof why);
    if (n < 0) { fprintf(stderr, "srs-burnerd: %s. It is replaced with a new one.\n", why); n = 0; }
    for (i = 0; i < n; i++) if (uids[i] == (unsigned)uid) have = 1;
    if (!have) {
        if (n >= BD_MAX_UIDS) { fprintf(stderr, "srs-burnerd: the list already has %d users; remove one first\n", BD_MAX_UIDS); return 1; }
        uids[n++] = (unsigned)uid;
    }
    if (write_config(uids, n)) return 1;
    if (!stat(P.tb_socket, &st))
        printf("Note: Tux Burner's service is running too (%s). Two GPU services must not change the same card; "
               "this srs-burnerd only reads, so there is no clash yet.\n", P.tb_socket);
    if (run_systemctl(sc_on)) {
        fprintf(stderr, "srs-burnerd: the user is allowed (%s), but the service could not be switched on: "
                        "systemctl enable --now srs-burnerd.socket failed\n", P.config);
        return 1;
    }
    printf("SRS's GPU service (srs-burnerd) is set up for user %s (user id %u).\n"
           "In this version of SRS it only reads the graphics card's settings and changes nothing.\n"
           "To switch it off again: pkexec %s --remove\n", nm, (unsigned)uid, BD_PROGRAM);
    return 0;
}

static int do_remove(const char *name)
{
    unsigned uids[BD_MAX_UIDS];
    char why[300], nm[64];
    uid_t uid;
    int n, i, k = 0;
    if (name) {   /* take one user off the list; the last one switches the service off */
        if (setup_user(name, &uid, nm, sizeof nm)) return 2;
        n = load_allowed(uids, BD_MAX_UIDS, why, sizeof why);
        for (i = 0; i < n; i++) if (uids[i] != (unsigned)uid) uids[k++] = uids[i];
        if (n > 0 && k > 0) {
            if (write_config(uids, k)) return 1;
            printf("User %s may no longer use srs-burnerd; the service stays on for the other users.\n", nm);
            return 0;
        }
    }
    if (run_systemctl(sc_off)) fprintf(stderr, "srs-burnerd: systemctl disable --now srs-burnerd.socket failed\n");
    if (run_systemctl(sc_stop)) fprintf(stderr, "srs-burnerd: systemctl stop srs-burnerd.service failed\n");
    if (unlink(P.config) && errno != ENOENT) { fprintf(stderr, "srs-burnerd: cannot remove %s: %s\n", P.config, strerror(errno)); return 1; }
    rmdir(P.confdir);   /* only when empty */
    printf("SRS's GPU service (srs-burnerd) is switched off and its settings are removed.\n");
    return 0;
}

/* ------------------------------------------------------------------ main */
static void usage(FILE *f)
{
    fprintf(f,
        "usage: srs-burnerd [--setup [--user NAME] | --remove [--user NAME] | --paths | --version | --help]\n"
        "\n"
        "srs-burnerd is SRS Burner's GPU service: a small root service that SRS's window and command line ask over\n"
        "the socket %s. In this version it only READS (status, the cards' settings and ranges, live readings);\n"
        "it changes nothing on any graphics card.\n"
        "\n"
        "  (no option)        serve; systemd starts it through srs-burnerd.socket\n"
        "  --setup            allow a user and switch the service on (as root: pkexec %s --setup)\n"
        "      --user NAME    the user to allow (default: the user who ran pkexec or sudo)\n"
        "  --remove           switch the service off and remove its settings (--user NAME: only that user)\n"
        "  --paths            print the socket and settings file this program uses\n"
        "  --version          print the version\n"
        "\n"
        "Installing SRS never switches the service on. See man 8 srs-burnerd.\n", BD_SOCKET, BD_PROGRAM);
}

int main(int argc, char **argv)
{
    char why[300];
    const char *user = NULL;
    int i, setup = 0, rem = 0, paths = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(stdout); return 0; }
        else if (!strcmp(argv[i], "--version")) { printf("srs-burnerd (SRS) %s%s, protocol %d.%d, read-only\n", SRS_VERSION, TEST_BUILD ? " TEST BUILD" : "", BD_PROTOCOL_MAJOR, BD_PROTOCOL_MINOR); return 0; }
        else if (!strcmp(argv[i], "--setup")) setup = 1;
        else if (!strcmp(argv[i], "--remove")) rem = 1;
        else if (!strcmp(argv[i], "--paths")) paths = 1;
        else if (!strcmp(argv[i], "--user") && i + 1 < argc) user = argv[++i];
        else { fprintf(stderr, "srs-burnerd: unknown option '%s'\n", argv[i]); usage(stderr); return 2; }
    }
    if (setup + rem + paths > 1 || (user && !setup && !rem)) { usage(stderr); return 2; }
    if (paths_init(why, sizeof why)) { fprintf(stderr, "srs-burnerd: %s\n", why); return 2; }
    if (paths) {
        printf("socket    %s\nsettings  %s\nsystem    %s\nsystemctl %s\nbuild     %s\n", P.socket, P.config,
               P.root[0] ? P.root : "the real /sys", P.systemctl[0] ? P.systemctl : "(not found)", P.test ? "TEST" : "release");
        return 0;
    }
    /* root first, before anything is read or touched (the test build, run by a test, is the one exception) */
    if (!P.test && geteuid() != 0) {
        fprintf(stderr, "srs-burnerd: this must run as root: %s\n",
                setup ? "pkexec " BD_PROGRAM " --setup" : rem ? "pkexec " BD_PROGRAM " --remove" : "systemd starts it (srs-burnerd.socket)");
        return 2;
    }
    umask(022);
    if (setup) return do_setup(user);
    if (rem) return do_remove(user);
    return serve();
}
