/* SPDX-License-Identifier: GPL-3.0-only */
/* srs_burnerd.c - srs-burnerd, SRS Burner's GPU service (SRS 3.0, design 2.4 - 2.9): the only part of SRS that
 * changes a graphics card's settings.
 *
 * A small root service: it answers SRS's window and command line on a local socket (one JSON object per line each
 * way). Four requests read (status, gpu_capabilities, gpu_telemetry, gpu_reset_events); six change an AMD card
 * (gpu_apply_voltage_offset, gpu_apply_clock_offsets, gpu_apply_memory_clock, gpu_apply_power_limit, gpu_apply_settings,
 * gpu_reset_defaults), each through every check of burner_plan.c and burnerd_write.c; three hold a tuning session
 * (tuning_session_begin / _heartbeat / _end, burnerd_session.c: its start values are put back by the service itself
 * when the client goes silent); three keep the start-up profile (set_boot_profile / clear_boot_profile /
 * apply_boot_profile, burnerd_boot.c: applied only when its user's desktop session asks, once per boot, never while LACT
 * runs, skipped once after an unclean shutdown, turned off after an apply that never ended). The reset watch (burnerd_watch.c) hears the kernel's device events for GPU resets. No request can change a limit, name a file or a
 * command: limits change only through --set-limit, run as root (pkexec: the administrator password is the proof that
 * a person asked, design 2.6).
 *
 *   srs-burnerd                     serve (started by systemd through srs-burnerd.socket)
 *   srs-burnerd --setup [--user N] [--accept-agreement=V]
 *                                   allow a user and switch the service on (root: pkexec srs-burnerd --setup); with
 *                                   --accept-agreement=V (V = the agreement version this build shows) changes are
 *                                   unlocked; without it the service only reads
 *   srs-burnerd --remove [--user N] switch it off again and remove its settings (or only take one user off the list)
 *   srs-burnerd --set-limit NAME=VALUE [--i-accept-the-risk]
 *                                   move a limit (voltage-floor in mV, sclk-ceiling in MHz, allow-lact-override=0|1, or
 *                                   NAME=default); loosening one past its default needs --i-accept-the-risk
 *   srs-burnerd --setup --accept-cpu-agreement=V
 *                                   (3.3) also, or alone: accept the CPU Curve Optimizer agreement (its own file,
 *                                   /etc/srs-burner/cpu.conf, which no 3.2 service reads); alone it switches nothing off
 *   srs-burnerd --cpu-agreement | --cpu-agreement-version
 *   srs-burnerd --agreement | --limits | --paths | --version | --help
 *
 * Who may connect: the socket is mode 0666 and the real gate is the caller's user id from the kernel (SO_PEERCRED),
 * checked against "allowed_uids" in /etc/srs-burner/srs-burnerd.conf. No file, or an empty list = EVERYBODY is
 * refused (fail closed), root included. With at least one user listed, root is allowed too. The settings file must be
 * a plain file owned by root that nobody else can change, in a folder only root may write; otherwise everybody is
 * refused as well. The caller is checked at the door (before it gets a thread or a connection place: 8 in all, 4 per
 * user) and again before every answer; refusals are logged at most once per user every 10 s.
 *
 * Changes are locked (every write request refused, reads still answered) while the settings file has no line
 * "agreement = V" with this build's agreement version, or while the limits file /etc/srs-burner/limits.conf is there
 * but cannot be trusted (same rules as the settings file) or holds anything but its two known values. A set-up of
 * SRS 3.0's read-only phase therefore has no write access until somebody accepts the agreement.
 *
 * Test switches (a fake /sys, a socket and settings file in a scratch folder, a stand-in for systemctl, a short idle
 * time, another owner for the settings file and another user id for the caller; phase 5: a state folder, a text file of
 * kernel device events instead of the netlink socket, shorter session waits) exist ONLY in the test build (make test-burnerd compiles with -DSRS_BURNERD_TEST, which no package ships) and
 * work there only with SRS_TESTING=1; the test build refuses to run at all without them. A normal build ignores every
 * one of those variables (design 2.7: "test switches are ignored on real hardware"). The limits file sits next to
 * the settings file; there is no switch for it.
 *
 * Based on Tux Burner's service (tux-burnerd, from PenguinBurner's daemon; its server.rs): the socket server's rules
 * (a world-connectable socket gated by the peer's user id, an empty list fails closed, a bounded request line), ported
 * to C for SRS. Tux Burner is Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek (Tux Burner:
 * GPL-3.0-or-later; PenguinBurner's daemon: GPL-3.0-only). Changes from it: written in C; the
 * allowed users are a settings file, not an environment variable; root is refused too while the list is empty; the
 * request line is at most 64 KB; the socket is made by systemd (srs-burnerd.socket).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-only (this file; the rest of SRS is
 * GPL-3.0-or-later). This file is ported from PenguinBurner's daemon by way of Tux Burner, and PenguinBurner 0.8.3's
 * daemon (its burnerd/Cargo.toml) says GPL-3.0-only, the strictest of its labels, so this file keeps that licence:
 * GPL version 3 only, not "or any later version". It can become GPL-3.0-or-later like the rest of SRS if
 * PenguinBurner's author confirms that licence for the daemon. */
#define _GNU_SOURCE
#define BURNER_AGREE_TEXT
#define CPU_AGREE_TEXT
#include "burner_agree.h"
#include "cpu_agree.h"
#include "burnerd_api.h"
#include "burnerd_req.h"
#include "burnerd_session.h"
#include "burnerd_cpu.h"
#include "burnerd_boot.h"
#include "burnerd_watch.h"
#include "burnerd_nvidia.h"
#include "burner_card.h"
#include "burner_nvml.h"
#include "cpu_smu.h"
#include "srs.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/capability.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define BD_SOCKET "/run/srs-burnerd.sock"
#define BD_CONFDIR "/etc/srs-burner"
#define BD_CONFIG BD_CONFDIR "/srs-burnerd.conf"
#define BD_LIMITS_NAME "limits.conf"
#define BD_CPU_NAME "cpu.conf"      /* (3.3, Task 6) the CPU agreement and floor: its own file, so 3.2 services keep trusting theirs */
#define BD_PROGRAM "/usr/lib/srs/srs-burnerd"
#define BD_TB_SOCKET "/run/tux-burnerd.sock"
#define BD_STATE "/var/lib/srs-burnerd"   /* StateDirectory= of the unit: root's only (0700) */
#define BD_MAX_CONN 8               /* connections served at the same time */
#define BD_MAX_PER_UID 4            /* ... of them by one user */
#define BD_STUCK_MS 10000           /* an answer that takes longer than this counts as stuck (watchdog) */
#define BD_WRITE_STUCK_MS 20000     /* a change that takes longer than this counts as stuck (watchdog) */
#define BD_STOP_WAIT_MS 15000       /* at SIGTERM a running change may finish for this long */
#define BD_LOG_EVERY_MS 10000       /* at most one refusal line per user in this time */
/* 3.0, NVIDIA: the unit's drop-in that "--setup" writes on a PC with an NVIDIA card (and removes otherwise, and at --remove) */
#define BD_NV_DROPIN "/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf"
#define BD_IDLE_MS 10000            /* a connection that sends nothing for this long is closed */
#define BD_SEND_MS 5000
#define BD_MAX_UIDS 16
static const char *const systemctl_paths[] = { "/usr/bin/systemctl", "/bin/systemctl" };

typedef struct {
    char root[200];                 /* in front of /sys, /proc, /run/lactd.sock: "" = the real system */
    char socket[108], config[220], confdir[220], limits[240], cpu_conf[240], tb_socket[300], systemctl[220];
    char state[220];                /* the state folder (tuning session, "how it was") */
    char uevents[220];              /* the test build only: a text file of kernel device events instead of the netlink socket */
    int test;                       /* the test build, run by a test (SRS_TESTING=1) */
    int idle_ms;
    int heartbeat_ms, quiet_ms;     /* the tuning session's waits (the test build may shorten them; 0 = the defaults) */
    long long stale_ms, giveup_ms;  /* ... and how old a session record may be at the start, how long a return is retried */
    int return_pause_ms;            /* (the test build: SRS_BURNERD_TEST_RETURN_PAUSE_MS) */
    char dropin[240];               /* 3.0, NVIDIA: the unit's drop-in --setup writes on a PC with an NVIDIA card ("" = none) */
    char nvml_lib[240], nvapi_lib[240];   /* the test build only: the stand-in NVML / NVAPI ("" = nothing is loaded) */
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
    snprintf(P.limits, sizeof P.limits, "%s/%s", BD_CONFDIR, BD_LIMITS_NAME);
    snprintf(P.cpu_conf, sizeof P.cpu_conf, "%s/%s", BD_CONFDIR, BD_CPU_NAME);
    snprintf(P.tb_socket, sizeof P.tb_socket, "%s", BD_TB_SOCKET);
    for (k = 0; k < sizeof systemctl_paths / sizeof systemctl_paths[0]; k++)
        if (!access(systemctl_paths[k], X_OK)) { snprintf(P.systemctl, sizeof P.systemctl, "%s", systemctl_paths[k]); break; }
    P.idle_ms = BD_IDLE_MS;
    snprintf(P.state, sizeof P.state, "%s", BD_STATE);
    snprintf(P.dropin, sizeof P.dropin, "%s", BD_NV_DROPIN);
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
        {   /* 3.2 review: a made-up root that resolves to the real one ("//", "/tmp/..", a link to /) is refused too */
            char rp[PATH_MAX];
            if (!realpath(root, rp) || !strcmp(rp, "/")) { snprintf(why, n, "the test build's SRS_TEST_SYSFS_ROOT must be an existing made-up folder, not the real root"); return -1; }
        }
        P.test = 1;
        snprintf(P.root, sizeof P.root, "%s", root);
        snprintf(P.socket, sizeof P.socket, "%s", sock);
        snprintf(P.config, sizeof P.config, "%s", conf);
        snprintf(P.confdir, sizeof P.confdir, "%s", conf);
        if ((slash = strrchr(P.confdir, '/')) && slash != P.confdir) *slash = 0;
        snprintf(P.limits, sizeof P.limits, "%s/%s", P.confdir, BD_LIMITS_NAME);
        snprintf(P.cpu_conf, sizeof P.cpu_conf, "%s/%s", P.confdir, BD_CPU_NAME);
        snprintf(P.tb_socket, sizeof P.tb_socket, "%s%s", P.root, BD_TB_SOCKET);
        P.systemctl[0] = 0;   /* never the real systemctl from the test build */
        if (sc && sc[0] == '/' && strlen(sc) < sizeof P.systemctl) snprintf(P.systemctl, sizeof P.systemctl, "%s", sc);
        if (idle && atoi(idle) >= 50 && atoi(idle) <= 60000) P.idle_ms = atoi(idle);
        {   /* phase 5: the state folder and the kernel's device events of the test, and shorter waits */
            const char *stv = getenv("SRS_BURNERD_STATE"), *ue = getenv("SRS_BURNERD_TEST_UEVENTS");
            const char *hb = getenv("SRS_BURNERD_TEST_HEARTBEAT_MS"), *qm = getenv("SRS_BURNERD_TEST_QUIET_MS");
            const char *sm = getenv("SRS_BURNERD_TEST_STALE_MS"), *gm = getenv("SRS_BURNERD_TEST_GIVE_UP_MS");
            P.state[0] = 0;   /* no state folder unless the test names its own: never the real one */
            if (stv && stv[0] == '/' && strlen(stv) < sizeof P.state && strncmp(stv, BD_STATE, strlen(BD_STATE))) snprintf(P.state, sizeof P.state, "%s", stv);
            if (ue && ue[0] == '/' && strlen(ue) < sizeof P.uevents) snprintf(P.uevents, sizeof P.uevents, "%s", ue);
            else snprintf(P.uevents, sizeof P.uevents, "/nonexistent/srs-burnerd-test-uevents");   /* the test build never opens netlink */
            if (hb && atoi(hb) >= 100 && atoi(hb) <= 120000) P.heartbeat_ms = atoi(hb);
            if (qm && atoi(qm) >= 100 && atoi(qm) <= 120000) P.quiet_ms = atoi(qm);
            if (sm && atoi(sm) >= 100 && atoi(sm) <= 3600000) P.stale_ms = atoi(sm);
            if (gm && atoi(gm) >= 100 && atoi(gm) <= 3600000) P.giveup_ms = atoi(gm);
            {
                const char *rp = getenv("SRS_BURNERD_TEST_RETURN_PAUSE_MS");
                if (rp && atoi(rp) >= 1 && atoi(rp) <= 30000) P.return_pause_ms = atoi(rp);
            }
            {   /* 3.0, NVIDIA: the stand-in libraries (tests/nvml_stub.c) and the drop-in's place - never the system's */
                const char *nl = getenv("SRS_BURNERD_TEST_NVML_LIB"), *na = getenv("SRS_BURNERD_TEST_NVAPI_LIB"), *di = getenv("SRS_BURNERD_TEST_DROPIN");
                if (nl && nl[0] == '/' && strlen(nl) < sizeof P.nvml_lib) snprintf(P.nvml_lib, sizeof P.nvml_lib, "%s", nl);
                if (na && na[0] == '/' && strlen(na) < sizeof P.nvapi_lib) snprintf(P.nvapi_lib, sizeof P.nvapi_lib, "%s", na);
                P.dropin[0] = 0;
                if (di && di[0] == '/' && strlen(di) < sizeof P.dropin && strncmp(di, "/etc/", 5)) snprintf(P.dropin, sizeof P.dropin, "%s", di);
            }
        }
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
static struct { int valid, count, agreement; dev_t dev; ino_t ino; struct timespec mtim, ctim; off_t size; unsigned uids[BD_MAX_UIDS]; char why[300]; } cfg;

/* the users in the settings file. Returns how many (0 = nobody), or -1 when the file must not be trusted. The file is
   opened first (never through a symbolic link) and then checked by its handle, so it cannot be swapped in between */
static int load_allowed(unsigned *uids, int max, int *agreement, char *why, size_t n)
{
    struct stat st;
    char buf[16385];
    int fd, count, d, agr = 0;
    *agreement = 0;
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
        *agreement = cfg.agreement;
        if (count > 0) memcpy(uids, cfg.uids, (size_t)(count < max ? count : max) * sizeof *uids);
        snprintf(why, n, "%s", cfg.why);
        pthread_mutex_unlock(&cfg_lock);
        close(fd);
        return count;
    }
    pthread_mutex_unlock(&cfg_lock);
    r = 0;
    while (got < sizeof buf - 1 && ((r = read(fd, buf + got, sizeof buf - 1 - got)) > 0 || (r < 0 && errno == EINTR))) if (r > 0) got += (size_t)r;
    close(fd);
    /* (triage #34: a read error is not the end of the file - a cut-short "allowed_uids = 1000" could read as another user) */
    if (r < 0) { snprintf(why, n, "the settings file %s cannot be read", P.config); return -1; }
    if (got >= sizeof buf - 1) { snprintf(why, n, "the settings file %s is too long", P.config); return -1; }
    buf[got] = 0;
    count = bd_parse_settings(buf, uids, max, &agr, P.config, why, n);
    if (count < 0) agr = 0;
    *agreement = agr;
    pthread_mutex_lock(&cfg_lock);
    cfg.valid = 1;
    cfg.count = count;
    cfg.agreement = agr;
    cfg.dev = st.st_dev; cfg.ino = st.st_ino; cfg.size = st.st_size; cfg.mtim = st.st_mtim; cfg.ctim = st.st_ctim;
    if (count > 0) memcpy(cfg.uids, uids, (size_t)(count < BD_MAX_UIDS ? count : BD_MAX_UIDS) * sizeof *uids);
    snprintf(cfg.why, sizeof cfg.why, "%s", why);
    pthread_mutex_unlock(&cfg_lock);
    return count;
}

/* (3.3, Task 6) one root-owned file of the settings folder, read under the checks the limits file always had - the folder is
   root's alone, the file opens without following a link (a symbolic link is refused), is a plain file, belongs to root, is
   writable by nobody else, is read whole within the size bound (4096 bytes) and holds no NUL byte. label names it in the
   sentences ("limits file", "CPU file"). 0 = read (buf, NUL-terminated, got bytes); 1 = not there (the folder or the file); -1 =
   not usable (why). load_limits and load_cpu_conf both use it, so the two cannot differ */
static int read_trusted(const char *path, const char *label, char *buf, size_t bufsz, size_t *got_out, char *why, size_t n)
{
    struct stat st;
    char w2[300];
    int fd, d;
    ssize_t r;
    size_t got = 0;
    why[0] = 0;
    *got_out = 0;
    if ((d = dir_ok(w2, sizeof w2)) < 0) { snprintf(why, n, "%s", w2[0] ? w2 : "the settings folder cannot be checked"); return -1; }
    if (!d) return 1;
    if ((fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NOCTTY | O_NONBLOCK)) < 0) {
        if (errno == ENOENT) return 1;
        snprintf(why, n, errno == ELOOP ? "the %s %s is a symbolic link" : "the %s %s cannot be read", label, path);
        return -1;
    }
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); snprintf(why, n, "the %s %s is not a plain file", label, path); return -1; }
    if ((long)st.st_uid != P.owner_uid || (st.st_mode & 022)) {
        close(fd);
        snprintf(why, n, "the %s %s must belong to root and be writable by root only", label, path);
        return -1;
    }
    r = 0;
    while (got < bufsz - 1 && ((r = read(fd, buf + got, bufsz - 1 - got)) > 0 || (r < 0 && errno == EINTR))) if (r > 0) got += (size_t)r;
    close(fd);
    if (r < 0) { snprintf(why, n, "the %s %s cannot be read", label, path); return -1; }   /* (triage #34: fail closed) */
    if (got >= bufsz - 1) { snprintf(why, n, "the %s %s is too long", label, path); return -1; }
    buf[got] = 0;
    if (memchr(buf, 0, got)) { snprintf(why, n, "the %s %s holds a NUL byte", label, path); return -1; }
    *got_out = got;
    return 0;
}

/* the limits file (design 2.6): absent = the defaults; present = it must pass the same checks as the settings file and
   hold only known values, otherwise every write is refused. 0 = usable (L filled), -1 = not (why) */
static int load_limits(bp_limits *L, char *why, size_t n)
{
    char buf[4097], w2[300];
    size_t got;
    int rc;
    bp_limits_default(L);
    if ((rc = read_trusted(P.limits, "limits file", buf, sizeof buf, &got, why, n))) return rc < 0 ? -1 : 0;
    if (bp_limits_parse(buf, L, w2, sizeof w2)) { snprintf(why, n, "%s (%s)", w2, P.limits); bp_limits_default(L); return -1; }
    return 0;
}

/* ==== chain D (4.0 CPU writes, Task 5): the PBO limit keys of cpu.conf (cpu_ppt_max, cpu_tdc_max, cpu_edc_max, cpu_tctl_max), read by
   D's own bd_parse_cpu_conf_lim; A's bd_parse_cpu_conf is unchanged. A's parse cuts its buffer at the newlines (strtok_r), so the call
   at the anchor in load_cpu_conf first puts them back (bd_cpu_conf_unsplit: the text held no NUL, read_trusted refuses one). ==== */
/* the result of the ONE parse the anchor makes, kept for the gates (d_cpu_lim_fill): the file is read once, so the agreement, the floor
   and the limits always come from the same bytes. d_cur.valid is cleared by svc_cpu_gates before load_cpu_conf and set only by the anchor */
static _Thread_local struct { int valid; bd_cpu_lim l; } d_cur;

static int d_cpu_conf_lim(char *buf, size_t got, char *why, size_t n)
{
    bd_cpu_conf_unsplit(buf, got);
    d_cur.valid = 0;
    if (bd_parse_cpu_conf_lim(buf, &d_cur.l, P.cpu_conf, why, n)) return -1;
    d_cur.valid = 1;
    return 0;
}

/* the limits as the file holds them (its own read: absent = every limit at its default; a file that cannot be used = defaults too -
   load_cpu_conf already refuses every CPU write then). 0 = read, -1 = the file cannot be used (why) */
static int d_cpu_lim_load(bd_cpu_lim *l, char *why, size_t n)
{
    char buf[4097];
    size_t got;
    int rc, i;
    for (i = 0; i < CS_LIM_N; i++) { l->lim_max[i] = bd_lim_default(i); l->lim_set[i] = 0; }
    if ((rc = read_trusted(P.cpu_conf, "CPU file", buf, sizeof buf, &got, why, n))) return rc < 0 ? -1 : 0;
    if (bd_parse_cpu_conf_lim(buf, l, P.cpu_conf, why, n)) {
        for (i = 0; i < CS_LIM_N; i++) { l->lim_max[i] = bd_lim_default(i); l->lim_set[i] = 0; }
        return -1;
    }
    return 0;
}

/* fills the limit fields D appends to bd_cpu_gates from the anchor's parse (no second read). Called right after load_cpu_conf: a file
   that cannot be used (conf_ok 0) gets the loosest values nowhere - every CPU write is refused anyway - and a file that is absent gets
   the defaults. If the file is there and trusted but the anchor kept no result, that is refused too (fail closed) */
static void d_cpu_lim_fill(bd_cpu_gates *c, int file_present)
{
    int i;
    bd_cpu_lim l;
    for (i = 0; i < CS_LIM_N; i++) { l.lim_max[i] = bd_lim_default(i); l.lim_set[i] = 0; }
    if (c->conf_ok && file_present) {
        if (d_cur.valid) l = d_cur.l;
        else { c->conf_ok = 0; snprintf(c->conf_why, sizeof c->conf_why, "the limits of %s could not be read", P.cpu_conf); }
    }
    for (i = 0; i < CS_LIM_N; i++) {
        c->lim_max[i] = l.lim_max[i];
        snprintf(c->lim_source[i], sizeof c->lim_source[i], "%s", l.lim_set[i] ? "file" : "default");
    }
}

/* --limits: D's lines (anchor in the listing below) */
static void d_cpu_limits_print(int agr)
{
    static const char *const unit[CS_LIM_N] = { "W", "A", "A", "C" };
    static const char *const what[CS_LIM_N] = { "the highest PPT (package power) it sets", "the highest TDC (sustained current) it sets",
                                                "the highest EDC (peak current) it sets", "the highest Tctl (temperature limit) it sets" };
    bd_cpu_lim l;
    char why[300];
    int i;
    d_cpu_lim_load(&l, why, sizeof why);
    for (i = 0; i < CS_LIM_N; i++) {
        if (i == CS_LIM_TCTL) {
            char vv[24];
            snprintf(vv, sizeof vv, "%d %s", l.lim_max[i], unit[i]);
            /* (Task 11) this CPU's PM table has no fused-maximum field SRS reads (IR-16): a session sets Tctl only lower than its start value */
            if (l.lim_set[i]) printf("  %-19s %-9s (file) %s; and only lower than its value when a CPU session begins (SRS reads no fused maximum)\n", bd_lim_name(i), vv, what[i]);
            else printf("  %-19s %-9s (default) %s: only lower than its value when a CPU session begins (SRS reads no fused maximum)\n", bd_lim_name(i), "no line", what[i]);
        } else {
            char vv[24];
            snprintf(vv, sizeof vv, "%d %s", l.lim_max[i], unit[i]);
            printf("  %-19s %-9s (%s) %s\n", bd_lim_name(i), vv, l.lim_set[i] ? "file" : "default", what[i]);
        }
    }
    /* (release ruling 2026-12-10, owner-approved) a session's own start value is a top too: lowering from it is always allowed */
    printf("  %-19s %-9s PPT, TDC and EDC may also be set up to their value when a CPU session begins, when that is higher (e.g. the BIOS \"Motherboard\" 1000 A)\n", "", "");
    printf("  co-ceiling          0 (fixed) SRS never writes a Curve Optimizer value above 0\n");
    if (agr > 0 && agr < BD_CPU_AGREEMENT_VERSION)
        printf("  CPU agreement text  you accepted an older text (version %d); accept the new one (version %d) to unlock CPU changes again\n", agr, BD_CPU_AGREEMENT_VERSION);
    else if (agr > BD_CPU_AGREEMENT_VERSION)
        printf("  CPU agreement text  a different text version (%d, from a later SRS); this build shows version %d: accept that one to unlock CPU changes\n", agr, BD_CPU_AGREEMENT_VERSION);
}

/* (3.3, Task 6) the CPU file /etc/srs-burner/cpu.conf: absent = no CPU agreement, the default floor; present = the same trust
   checks as the limits file and only known keys (bd_parse_cpu_conf), otherwise every CPU write is refused. *agreement = the
   version in it (0 = none); *floor = the CPU CO floor in force (counts), *floor_set 1 when the file sets it. 0 = usable, -1 = not */
static int load_cpu_conf(int *agreement, int *floor, int *floor_set, char *why, size_t n)
{
    char buf[4097], w2[300];
    size_t got;
    int rc;
    *agreement = 0;
    *floor = BP_CPU_FLOOR_DEFAULT;
    *floor_set = 0;
    if ((rc = read_trusted(P.cpu_conf, "CPU file", buf, sizeof buf, &got, why, n))) return rc < 0 ? -1 : 0;
    if (bd_parse_cpu_conf(buf, agreement, floor, floor_set, P.cpu_conf, w2, sizeof w2)) {
        snprintf(why, n, "%s", w2);
        *agreement = 0; *floor = BP_CPU_FLOOR_DEFAULT; *floor_set = 0;
        return -1;
    }
    /* ==== chain D: cpu.conf limits parse (bd_parse_cpu_conf_lim) ==== */
    if (d_cpu_conf_lim(buf, got, w2, sizeof w2)) { snprintf(why, n, "%s", w2); *agreement = 0; *floor = BP_CPU_FLOOR_DEFAULT; *floor_set = 0; return -1; }
    return 0;
}

/* (4.0, Task 7) the CPU part of the gates alone (the CPU CO session reads cpu.conf for every request; it never needs the GPU's) */
static void svc_cpu_gates(bd_cpu_gates *c)
{
    int fs;
    d_cur.valid = 0;   /* (chain D, Task 5) */
    c->conf_ok = !load_cpu_conf(&c->agreement, &c->floor, &fs, c->conf_why, sizeof c->conf_why);
    snprintf(c->floor_source, sizeof c->floor_source, "%s", fs ? "file" : "default");
    d_cpu_lim_fill(c, d_cur.valid || !access(P.cpu_conf, F_OK));   /* (chain D, Task 5) */
}

/* the gates for one request (bd_api calls it, and again under the write lock) */
static void svc_gates(bd_gates *g)
{
    unsigned uids[BD_MAX_UIDS];
    char why[300];
    int agr = 0;
    if (load_allowed(uids, BD_MAX_UIDS, &agr, why, sizeof why) > 0) g->agreement = agr;
    else g->agreement = 0;
    g->limits_ok = !load_limits(&g->limits, g->limits_why, sizeof g->limits_why);
    svc_cpu_gates(&g->cpu);   /* (3.3) the CPU part: cpu.conf. A GPU request never looks at it */
}

/* 1 = this user may use the service. code/msg: the refusal */
static int uid_allowed(unsigned uid, const char **code, char *msg, size_t n)
{
    unsigned uids[BD_MAX_UIDS];
    char why[300];
    int agr, c = load_allowed(uids, BD_MAX_UIDS, &agr, why, sizeof why), i;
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

/* for the start-up profile (burnerd_boot.c): is this user still on the list? When the list cannot be read at all the
   answer is yes: nobody is let in then anyway, and a record is not dropped because of a settings file that is broken */
static int uid_listed(unsigned uid)
{
    unsigned uids[BD_MAX_UIDS];
    char why[300];
    int agr, c = load_allowed(uids, BD_MAX_UIDS, &agr, why, sizeof why), i;
    if (c <= 0) return 1;
    for (i = 0; i < c && i < BD_MAX_UIDS; i++) if (uids[i] == uid) return 1;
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
    fds = bhr_take_open_files(fds, getenv("LISTEN_FDNAMES"));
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

/* the same, but never waits: at the door a caller that does not read gets nothing. The request the caller may have
   sent already is read away (without waiting) before the socket is closed: closing with unread data makes the kernel
   reset the connection, and the caller would then lose the refusal it was just sent */
static void send_error_now(int fd, const char *code, const char *msg)
{
    bd_buf o = { 0 };
    char junk[4096];
    int k;
    bd_error(&o, code, msg);
    if (o.b && send(fd, o.b, o.n, MSG_NOSIGNAL | MSG_DONTWAIT) < 0) { /* the caller gave up already */ }
    bd_buf_free(&o);
    shutdown(fd, SHUT_WR);
    for (k = 0; k < 16 && recv(fd, junk, sizeof junk, MSG_DONTWAIT) > 0; k++) { /* drop it */ }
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

/* (4.0, Task 7 fix round 1, I5) the CPU CO session's return at work: "still working" for the watchdog (making_progress) */
static void svc_progress(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    pthread_mutex_lock(&conn_lock);
    last_progress = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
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
                {
                    bd_ctx ctx;
                    memset(&ctx, 0, sizeof ctx);
                    ctx.root = P.root;
                    ctx.test_build = P.test;
                    ctx.uid = ca.uid;
                    ctx.gates = svc_gates;
                    bd_answer(&ctx, buf, len, &o);
                    if (ctx.log[0]) logf_("%s", ctx.log);
                }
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
/* RTM review M28: SIGHUP had no handler, so it ended the service at once - in the middle of a change too, with no clean
   stop. It is taken and ignored (logged): there is nothing to reload, the settings and the limits are read again at
   every request, and a stop is SIGTERM's job (systemd's) */
static volatile sig_atomic_t hup_seen;
static void on_hup(int s) { (void)s; hup_seen = 1; }
#ifdef SRS_BURNERD_TEST
/* the test build only: SIGUSR2 asks for the CPU session's whole return (bcp_return_soon: Task 8 - run by the CPU session's thread,
   so this loop keeps feeding systemd's watchdog), as chain D's safety stops call bcp_return_now (tests/burnerd-co-write-test.sh
   ext-return-now). The release build has no such signal */
static volatile sig_atomic_t usr2_seen;
static void on_usr2(int s) { (void)s; usr2_seen = 1; }
#endif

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
    /* a change that hangs in a sysfs write holds the one write lock: then too systemd shall restart the service */
    if (bd_write_busy_ms() > BD_WRITE_STUCK_MS) ok = 0;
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

static int nv_card_here(void);

/* the service's effective capabilities, from /proc/self/task/ * /status (CapEff of EVERY thread, or-ed together);
   *threads = how many threads there are; *known = 0 when /proc/self/task cannot be opened or no thread's CapEff line could
   be read (RTM review L65: "not readable" is no longer taken for "none"). 0 = none, or not known */
static unsigned long long cap_eff(int *threads, int *known)
{
    char line[200], p[300];
    unsigned long long v = 0;
    DIR *d = opendir("/proc/self/task");
    struct dirent *e;
    int seen = 0;
    *threads = 0;
    *known = 0;
    if (!d) return 0;
    while ((e = readdir(d))) {
        FILE *f;
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        (*threads)++;
        snprintf(p, sizeof p, "/proc/self/task/%.40s/status", e->d_name);
        if (!(f = fopen(p, "re"))) continue;
        while (fgets(line, sizeof line, f)) if (!strncmp(line, "CapEff:", 7)) { v |= strtoull(line + 7, NULL, 16); seen++; break; }
        fclose(f);
    }
    closedir(d);
    *known = seen > 0 && seen == *threads;
    return v;
}

/* 3.0 phase 11 triple check: at the start, with no NVIDIA card of the nvidia driver under /sys, or no accepted agreement,
   the service gives up CAP_SYS_ADMIN (the only capability the unit can give it: the NVIDIA drop-in's) - effective,
   permitted and inheritable sets cleared with capset (raw system call; the drop-in allows capset for this), and the
   bounding set tried with PR_CAPBSET_DROP (that needs CAP_SETPCAP, which the unit does not give, so it is best effort:
   NoNewPrivileges= and an empty ambient set keep it from coming back through a program it starts). The outcome is
   read back from /proc/self/status. The test build tries it when SRS_BURNERD_TEST_CAPDROP=1 (it has no capabilities).
   RTM review L65: when the capabilities cannot be read, the drop is tried anyway (fail closed) and that is logged; a
   capset refused then (the plain unit filters it: there is nothing to drop) is only a note */
static void cap_drop_unneeded(void)
{
    unsigned uids[BD_MAX_UIDS];
    char why[300];
    int agr = 0, card, force = 0, nth = 0, nth2 = 0, known = 0, known2 = 0, err = 0;
    unsigned long long before = cap_eff(&nth, &known), after;
    struct __user_cap_header_struct hd;
    struct __user_cap_data_struct dt[2];
#ifdef SRS_BURNERD_TEST
    { const char *t = getenv("SRS_BURNERD_TEST_CAPDROP"); force = t && !strcmp(t, "1");
      t = getenv("SRS_BURNERD_TEST_CAP_UNKNOWN"); if (t && !strcmp(t, "1")) known = 0; }
#endif
    if (known && !(before & (1ULL << CAP_SYS_ADMIN)) && !force) return;   /* nothing to give up (an AMD-only PC: no capability at all) */
    card = nv_card_here();
    if (card && load_allowed(uids, BD_MAX_UIDS, &agr, why, sizeof why) >= 0 && agr == BD_AGREEMENT_VERSION) return;   /* needed */
    (void)prctl(PR_CAPBSET_DROP, CAP_SYS_ADMIN, 0, 0, 0);
    memset(&hd, 0, sizeof hd);
    memset(dt, 0, sizeof dt);
    hd.version = _LINUX_CAPABILITY_VERSION_3;
    hd.pid = 0;
    if (syscall(SYS_capset, &hd, dt)) err = errno;
    after = cap_eff(&nth2, &known2);
    if (!known) {
        logf_("%s: the service's capabilities cannot be read (/proc/self/task), so CAP_SYS_ADMIN was dropped anyway (capset: %s; read afterwards: %s)",
              card ? "the GPU tuning agreement is not accepted" : "no NVIDIA card with the nvidia driver was found", err ? strerror(err) : "done",
              !known2 ? "not readable either" : after & (1ULL << CAP_SYS_ADMIN) ? "STILL held" : "not held");
        return;
    }
    if (err) fprintf(stderr, "<4>srs-burnerd: %s, but CAP_SYS_ADMIN could not be dropped (capset: %s)\n",
                     card ? "the GPU tuning agreement is not accepted" : "no NVIDIA card with the nvidia driver was found", strerror(err));
    logf_("%s: CAP_SYS_ADMIN %s (effective capabilities of all %d thread%s %llx before, %llx now)", card ? "the GPU tuning agreement is not accepted" :
          "no NVIDIA card with the nvidia driver was found", !known2 ? "dropped (it cannot be read back)" : after & (1ULL << CAP_SYS_ADMIN) ? "is STILL held" : "dropped", nth2, nth2 == 1 ? "" : "s", before, after);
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
    int lfd, own = 0, left;
    /* 3.0 phase 11 triple check: CAP_SYS_ADMIN (the NVIDIA drop-in's, after the agreement) is dropped at once when this
       start finds no NVIDIA card or no accepted agreement - a drop-in left from a card that was taken out, or from an
       agreement that was not kept, gives nothing then. FIRST, before any thread exists (capset changes only the calling
       thread's sets; threads made later inherit them) and before the card reader's NVML hook is set */
    cap_drop_unneeded();
    lfd = activated_fd();
    if (lfd == -2) return 1;
    if (lfd < 0) { if ((lfd = bind_own(&dev, &ino)) < 0) return 1; own = 1; }
    if (wd && (!wp || atol(wp) == (long)getpid())) wd_ms = atoll(wd) / 2000;   /* ping at half the watchdog time */
    /* SIGTERM / SIGINT / SIGHUP stay blocked everywhere and are let in only inside ppoll() below, so a signal that
       comes between the stop_now test and the wait is not lost. Connection threads inherit the blocked set. SIGTERM and
       SIGINT stop the service in order; SIGHUP is ignored (logged) */
    sigemptyset(&block);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGHUP);
#ifdef SRS_BURNERD_TEST
    sigaddset(&block, SIGUSR2);
#endif
    pthread_sigmask(SIG_BLOCK, &block, &open_mask);
    sigdelset(&open_mask, SIGTERM);
    sigdelset(&open_mask, SIGINT);
    sigdelset(&open_mask, SIGHUP);
#ifdef SRS_BURNERD_TEST
    sigdelset(&open_mask, SIGUSR2);
#endif
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sa.sa_handler = on_hup;
    sigaction(SIGHUP, &sa, NULL);
#ifdef SRS_BURNERD_TEST
    sa.sa_handler = on_usr2;
    sigaction(SIGUSR2, &sa, NULL);
#endif
    signal(SIGPIPE, SIG_IGN);
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    last_progress = now_ms();
    {   /* phase 5: the reset watch, the tuning session (one of this boot goes on) and the thread of the automatic return */
        bs_conf bc;
        char why[300];
        memset(&bc, 0, sizeof bc);
        bc.root = P.root;
        bc.state_dir = P.state;
        bc.owner_uid = P.owner_uid;
        bc.heartbeat_ms = P.heartbeat_ms;
        bc.quiet_ms = P.quiet_ms;
        bc.stale_ms = P.stale_ms;
        bc.giveup_ms = P.giveup_ms;
        bc.test_return_pause_ms = P.return_pause_ms;
        bc.test_build = P.test;
        bc.gates = svc_gates;
        if (rw_start(P.test ? P.uevents : NULL, P.quiet_ms, why, sizeof why))
            fprintf(stderr, "<3>srs-burnerd: the reset watch is not available: %s. Writes still wait 15 s after the service starts before an "
                            "automatic return, but a GPU reset is not seen\n", why);
        bs_configure(&bc);
        {   /* (4.0 chain A Task 7) the CPU CO session: its root, the state folder's owner, the heartbeat time and cpu.conf's gates.
               (Task 8) bcp_load and its thread follow bs_load / bs_start_thread below */
            bcp_conf cc;
            memset(&cc, 0, sizeof cc);
            cc.root = P.root;
            cc.owner_uid = P.owner_uid;
            cc.heartbeat_ms = P.heartbeat_ms;
            cc.test_build = P.test;
            cc.gates = svc_cpu_gates;
            cc.progress = svc_progress;
            cc.lock_owner_uid = P.owner_uid;   /* (the test build: the test's user stands in for root; the release build ignores it) */
#ifdef SRS_BURNERD_TEST
            if (P.test) {   /* the test build only: another stand-in owner of the tools' lock files, and record writes that fail */
                const char *lo = getenv("SRS_BURNERD_TEST_LOCK_OWNER_UID"), *rf = getenv("SRS_BURNERD_TEST_CPU_REC_FAIL_AFTER");
                const char *rt = getenv("SRS_BURNERD_TEST_CPU_RETRY_MS");   /* (Task 8) a failed return tried again this often */
                if (lo && *lo >= '0' && *lo <= '9') cc.lock_owner_uid = atol(lo);
                if (rf && atoi(rf) > 0) cc.test_rec_fail_after = atoi(rf);
                if (rt && atoi(rt) > 0) cc.test_retry_ms = atoi(rt);
            }
#endif
            bcp_configure(&cc);
            bcp_register_ext(cpw_bcp_ext_pick(P.test));   /* (4.0 D Task 6) boost / EPP / highest clock join the CPU session (test build: SRS_BURNERD_TEST_EXT=d) */
#ifdef SRS_BURNERD_TEST
            {   /* the test build only: chain D's extension points with the test stub (tests/bcp_ext_stub.c) */
                const char *x = getenv("SRS_BURNERD_TEST_EXT");
                if (P.test && x && !strcmp(x, "1")) bcp_register_ext(bcp_test_stub_ext());
            }
#endif
        }
        /* 3.0, NVIDIA: NVML is asked only for an NVIDIA card the card reader finds (bc_nv_fill), loaded only then; the
           test build loads only its stand-in (none named: nothing) */
        bn_configure(P.test, P.test ? P.nvml_lib : NULL, P.test ? P.nvapi_lib : NULL);
        bn_set_env(P.root, P.owner_uid);
        bn_lost = rw_note_lost;
        bc_nv_fill = bd_nv_fill;
        bs_load();
        bcp_load();   /* (4.0 Task 8) the CPU CO session's records: this boot's goes on, an earlier boot's becomes cpu-co-prev */
        bd_write_fan_load(P.root);   /* (3.0 phase 10 triple check: fan-staged survives a restart in the same boot) */
        bb_set_allowed(uid_listed);
        bb_load();   /* the start-up profile and its guards (3.0): an unclean end of the last boot, an apply that never ended */
        if (bs_start_thread()) fprintf(stderr, "<3>srs-burnerd: the tuning session's thread did not start: a silent client's card is NOT put back\n");
        if (bcp_start_thread()) fprintf(stderr, "<3>srs-burnerd: the CPU CO session's thread did not start: a silent client's CPU is NOT put back\n");
    }
    logf_("SRS %s, GPU tuning service (changes locked until the agreement is accepted); listening on %s%s%s%s", SRS_VERSION, own ? P.socket : "the socket from systemd",
          P.test ? " (TEST BUILD, made-up /sys at " : "", P.test ? P.root : "", P.test ? ")" : "");
    if (P.test) logf_("ready");
    sd_notify_("READY=1\nSTATUS=serving: 5 read, 8 write, 3 session, 3 start-up profile and 3 fan requests (AMD; NVIDIA untested), the CPU's CO read and "
               "4 CPU CO session requests (4.0), limits from " BD_CONFDIR "/" BD_LIMITS_NAME);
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
        if (ppoll(&pf, 1, tp, &open_mask) <= 0) {
            if (hup_seen) { hup_seen = 0; logf_("SIGHUP: ignored (nothing to reload: the settings and the limits are read again at every request; stop the service with SIGTERM)"); }
#ifdef SRS_BURNERD_TEST
            if (usr2_seen) { usr2_seen = 0; bcp_return_soon("test (SIGUSR2)"); }   /* (Task 8: the CPU thread runs it, never this loop) */
#endif
            continue;
        }
        if ((c = accept4(lfd, NULL, NULL, SOCK_CLOEXEC)) < 0) continue;
        admit(c, &at);
    }
    sd_notify_("STOPPING=1");
    close(lfd);
    bs_stop_thread();   /* a return that runs now ends first (it holds the write lock); an open session stays on disk */
    bcp_stop_thread();  /* (4.0 Task 8) the same for the CPU CO session: its record stays, nothing is written at the stop */
    /* a change that runs now is finished (or set back) first: it is never cut off half-way by the exit - with the reset
       watch still listening, so a GPU reset during that drain still stops its next write (triage #24: before, the watch
       was stopped first) */
    if (bd_write_quiesce(BD_STOP_WAIT_MS)) logf_("a change to a graphics card did not end within %d s; stopping anyway", BD_STOP_WAIT_MS / 1000);
    else bb_clean_stop();   /* a clean stop (systemd stops the service at shutdown): the next boot's start-up profile may apply */
    rw_stop();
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
/* systemctl ARGS... (a fixed path, a clean environment, stdin from /dev/null); 0 = it said yes. quiet: its output and
   errors go to /dev/null too (a question such as is-enabled, whose "no" is not an error) */
static int run_systemctl_q(const char *const *args, int quiet)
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
        int dn = open("/dev/null", quiet ? O_RDWR | O_CLOEXEC : O_RDONLY | O_CLOEXEC);
        if (dn >= 0) { dup2(dn, 0); if (quiet) { dup2(dn, 1); dup2(dn, 2); } }
        execve(P.systemctl, argv, P.test ? environ : envp);   /* the test's stand-in needs its log path */
        _exit(127);
    }
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(st) && !WEXITSTATUS(st) ? 0 : -1;
}
static int run_systemctl(const char *const *args) { return run_systemctl_q(args, 0); }

/* (3.0, owner F4) the programs that conflict with SRS's GPU service: Tux Burner's service (SRS 3.0 replaces it; the two
   cannot run together). When the GPU tuning agreement is accepted in this set-up (--accept-agreement=N), --setup switches
   its units off - "systemctl disable --now", one line per unit - and otherwise only says so. Tux Burner's files, profiles
   and units are kept (SRS imports its profiles); nothing of it is removed. LACT and CoolerControl are never switched off:
   SRS works alongside them. CoreCtrl has no service SRS can switch off: it is only named */
/* 1 = it already said that Tux Burner is still in the way after it was switched off (Fable check 2, M3) */
static int tb_switch_off(int accepted)
{
    static const char *const units[] = { "tux-burnerd.socket", "tux-burnerd.service" };
    static const char *const what[] = { "Tux Burner's GPU service socket", "Tux Burner's GPU service" };
    const char *args[8];
    size_t k, on[2] = { 0, 0 };
    int n = 0, any = 0, rc;
    if (bc_corectrl_running(P.root) == 1)
        printf("Note: CoreCtrl's helper runs. srs-burnerd refuses every change while it runs: quit CoreCtrl first (it has no service "
               "SRS can switch off).\n");
    if (!P.systemctl[0]) return 0;   /* (said by the set-up's own systemctl call below) */
    args[n++] = "disable"; args[n++] = "--now"; args[n++] = "--";
    for (k = 0; k < sizeof units / sizeof units[0]; k++) {
        const char *en[] = { "is-enabled", "--quiet", "--", units[k], NULL }, *ac[] = { "is-active", "--quiet", "--", units[k], NULL };
        if (run_systemctl_q(en, 1) && run_systemctl_q(ac, 1)) continue;   /* neither enabled nor running (or not there) */
        args[n++] = units[k];
        on[k] = 1;
        any = 1;
    }
    args[n] = NULL;
    if (!any) return 0;
    if (!accepted) {
        for (k = 0; k < 2; k++)
            if (on[k]) printf("Note: %s (%s) is enabled or running. SRS 3.0 replaces Tux Burner, and the two cannot run together: it is "
                              "switched off when you accept the GPU tuning agreement (--accept-agreement=%d), or with: sudo systemctl "
                              "disable --now %s. Its files are kept.\n", what[k], units[k], BD_AGREEMENT_VERSION, units[k]);
        return 0;
    }
    rc = run_systemctl(args);
    if (!rc) {   /* (Fable check 2, M3) a second look: never "was switched off" and then "is running too" in a row */
        char how[300];
        int still = bc_tux_burner_still(P.root, how, sizeof how);
        if (still) {
            for (k = 0; k < 2; k++)
                if (on[k]) printf("%s (%s) was told to switch off (systemctl disable --now %s), but Tux Burner %s: %s. srs-burnerd refuses "
                                  "every change while it is there.%s\n", what[k], units[k], units[k], still == 2 ? "is not gone yet" : "still runs",
                                  how, still == 1 ? " Quit it: sudo pkill -x tux-burnerd" : "");
            return 1;
        }
    }
    for (k = 0; k < 2; k++) {
        if (!on[k]) continue;
        if (rc) fprintf(stderr, "srs-burnerd: %s (%s) could not be switched off (systemctl disable --now %s failed). srs-burnerd refuses "
                                "every change while it runs: switch it off with sudo systemctl disable --now %s\n", what[k], units[k], units[k], units[k]);
        else printf("%s was switched off (systemctl disable --now %s): SRS 3.0 replaces it. Tux Burner's files are kept.\n", what[k], units[k]);
    }
    return 0;
}

/* a file written whole into folder dir (a temporary file IN that folder, synced, then renamed over the old one: never
   half written, never across file systems), mode 0644, the folder synced afterwards. 0 = written */
static int write_file_in(const char *dir, const char *path, const char *body, size_t l)
{
    char tmp[300];
    int fd;
    snprintf(tmp, sizeof tmp, "%s/.srs-burnerd.tmp.XXXXXX", dir);
    if ((fd = mkostemp(tmp, O_CLOEXEC | O_NOFOLLOW)) < 0) { fprintf(stderr, "srs-burnerd: cannot write in %s: %s\n", dir, strerror(errno)); return -1; }
    if (fchmod(fd, 0644) || write(fd, body, l) != (ssize_t)l || fsync(fd)) {
        fprintf(stderr, "srs-burnerd: cannot write %s: %s\n", tmp, strerror(errno));
        close(fd); unlink(tmp);
        return -1;
    }
    close(fd);
    if (rename(tmp, path)) { fprintf(stderr, "srs-burnerd: cannot write %s: %s\n", path, strerror(errno)); unlink(tmp); return -1; }
    if ((fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) { fsync(fd); close(fd); }
    return 0;
}

/* a file in the settings folder, written whole and then renamed over the old one (never half written) */
static int write_atomic(const char *path, const char *body, size_t l)
{
    struct stat st;
    char why[300] = "";
    if (lstat(P.confdir, &st)) {
        if (mkdir(P.confdir, 0755)) { fprintf(stderr, "srs-burnerd: cannot make %s: %s\n", P.confdir, strerror(errno)); return -1; }
    }
    if (dir_ok(why, sizeof why) <= 0) {   /* a folder somebody else owns or may write in: never write there */
        fprintf(stderr, "srs-burnerd: %s\n", why[0] ? why : "the settings folder cannot be checked");
        return -1;
    }
    return write_file_in(P.confdir, path, body, l);
}

static int write_config(const unsigned *uids, int n, int agreement)
{
    char body[2048];
    size_t l;
    int i;
    l = (size_t)snprintf(body, sizeof body,
        "# srs-burnerd settings (SRS Burner, the GPU service of SRS). Written by \"srs-burnerd --setup\";\n"
        "# change it with srs-burnerd --setup / --remove. See man 8 srs-burnerd.\n"
        "# allowed_uids: the users (user numbers) who may use the service. Root may too, while at least one\n"
        "# user is listed. An empty list lets nobody in.\n"
        "# agreement: the version of the GPU tuning agreement accepted with --setup --accept-agreement=V.\n"
        "# Without it (or with another version than the service shows) the service changes nothing.\n"
        "allowed_uids =");
    for (i = 0; i < n && l < sizeof body - 16; i++) l += (size_t)snprintf(body + l, sizeof body - l, "%s %u", i ? "," : "", uids[i]);
    l += (size_t)snprintf(body + l, sizeof body - l, "\n");
    if (agreement > 0) l += (size_t)snprintf(body + l, sizeof body - l, "agreement = %d\n", agreement);
    return write_atomic(P.config, body, l);
}

/* (3.3, Task 6; IR-3 b) the one writer of cpu.conf: sets the line of KEY to VALUE (NULL = removes that line), and every other line
   stays byte for byte - chain D's cpu_ppt_max / cpu_tdc_max / cpu_edc_max / cpu_tctl_max included. The file as it is must pass the
   same trust checks as when the service reads it (read_trusted, bd_parse_cpu_conf): one that does not is NOT changed - fix or
   remove it by hand (its why is printed). The result must pass bd_parse_cpu_conf too, so a bad key or value is refused here and
   never written. Written whole, synced and renamed in (write_atomic); a file with no line left is removed. 0 = done, -1 = not */
int bd_cpu_conf_put(const char *key, const char *value);
static const char cpu_conf_head[] =
    "# srs-burnerd CPU settings (SRS CO Search, 4.0). Written by \"srs-burnerd --setup --accept-cpu-agreement=V\" and\n"
    "# \"srs-burnerd --set-limit cpu-co-floor=N\"; see man 8 srs-burnerd. A line srs-burnerd does not know makes it refuse every\n"
    "# CPU change. cpu_agreement: the version of the CPU agreement accepted by an administrator. cpu_co_floor: the deepest\n"
    "# Curve Optimizer value it writes, -50 .. 0 (missing: -30). The older files (srs-burnerd.conf, limits.conf) hold none of these.\n";
/* (the settings folder is locked: bd_cpu_conf_put) */
static int cpu_conf_put_locked(const char *key, const char *value)
{
    char in[4097], out[4400], chk[4400], why[300], w2[300], *l, *sv = NULL;
    size_t got = 0, hl = strlen(cpu_conf_head);
    int rc, n, a, f, fs, keys = 0;
    rc = read_trusted(P.cpu_conf, "CPU file", in, sizeof in, &got, why, sizeof why);
    if (rc < 0) {
        fprintf(stderr, "srs-burnerd: %s. It is not changed; fix it, or remove it (then the CPU agreement is asked for again)\n", why);
        return -1;
    }
    if (rc == 0 && bd_parse_cpu_conf(memcpy(chk, in, got + 1), &a, &f, &fs, P.cpu_conf, w2, sizeof w2)) {
        fprintf(stderr, "srs-burnerd: %s. It is not changed; fix it, or remove it\n", w2);
        return -1;
    }
    if (rc == 1) {
        if (!value) return 0;   /* (Task 7, M2) no file, nothing to take out: nothing is written */
        got = hl;
        memcpy(in, cpu_conf_head, got);   /* (a new file starts with its comment) */
    }
    n = bd_cpu_conf_edit(in, got, key, value, out, sizeof out - 1);
    if (n < 0 || n > 4000) { fprintf(stderr, "srs-burnerd: the CPU file would be too long; nothing was written\n"); return -1; }
    if (!value && (size_t)n == got && !memcmp(out, in, got)) return 0;   /* (M2) no such line: the file stays as it is, byte for byte */
    memcpy(chk, out, (size_t)n);
    chk[n] = 0;
    if (bd_parse_cpu_conf(chk, &a, &f, &fs, P.cpu_conf, w2, sizeof w2)) { fprintf(stderr, "srs-burnerd: not written: %s\n", w2); return -1; }
    memcpy(chk, out, (size_t)n);
    chk[n] = 0;
    for (l = strtok_r(chk, "\n", &sv); l; l = strtok_r(NULL, "\n", &sv)) {
        while (*l == ' ' || *l == '\t') l++;
        if (*l && *l != '#') keys++;
    }
    /* nothing is left but srs-burnerd's own comment: no file. (M2) An administrator's own comments are kept: the file stays */
    if (!keys && (!n || ((size_t)n == hl && !memcmp(out, cpu_conf_head, hl)))) {
        if (unlink(P.cpu_conf) && errno != ENOENT) { fprintf(stderr, "srs-burnerd: cannot remove %s: %s\n", P.cpu_conf, strerror(errno)); return -1; }
        return 0;
    }
    return write_atomic(P.cpu_conf, out, (size_t)n);
}

int bd_cpu_conf_put(const char *key, const char *value)
{
    struct stat st;
    char why[300] = "";
    int dfd, rc, waited = 0;
    /* (Task 7, M4) one writer at a time: the settings folder itself is locked (flock on its open folder - cpu.conf is replaced by a
       rename, so a lock on the file would not hold), up to 10 s, around the read, the edit and the rename */
    if (lstat(P.confdir, &st)) {
        if (!value) return 0;   /* no folder: nothing to take out */
        if (mkdir(P.confdir, 0755) && errno != EEXIST) { fprintf(stderr, "srs-burnerd: cannot make %s: %s\n", P.confdir, strerror(errno)); return -1; }
    }
    if (dir_ok(why, sizeof why) <= 0) { fprintf(stderr, "srs-burnerd: %s\n", why[0] ? why : "the settings folder cannot be checked"); return -1; }
    if ((dfd = open(P.confdir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) < 0) {
        fprintf(stderr, "srs-burnerd: cannot open %s: %s\n", P.confdir, strerror(errno));
        return -1;
    }
    while (flock(dfd, LOCK_EX | LOCK_NB)) {
        struct timespec nap = { 0, 50 * 1000000L };
        if ((errno != EWOULDBLOCK && errno != EINTR) || waited >= 10000) {
            fprintf(stderr, "srs-burnerd: %s: another srs-burnerd is changing the settings folder %s; nothing was written. Try again in a moment\n",
                    errno == EWOULDBLOCK || errno == EINTR ? "busy" : strerror(errno), P.confdir);
            close(dfd);
            return -1;
        }
        nanosleep(&nap, NULL);
        waited += 50;
    }
    rc = cpu_conf_put_locked(key, value);
    flock(dfd, LOCK_UN);
    close(dfd);
    return rc;
}

/* the agreement (design 4.3), shown by --agreement and by --setup; the window and "burner agree" show the same text
   (burner_agree.h), here wrapped at 112 columns */
static void print_wrapped(FILE *f, const char *head, const char *text)
{
    char line[200];
    size_t l = 0;
    const char *p;
    int part;
    for (part = 0; part < 2; part++) {
        for (p = part ? text : head; p && *p;) {
            size_t w = strcspn(p, " ");
            if (l && l + 1 + w > 112) { fprintf(f, "%.*s\n", (int)l, line); l = 0; }
            if (l < sizeof line - 1) line[l++] = ' ';
            if (l == 1) l = 0;   /* no space at the start of a line */
            if (w > sizeof line - 1 - l) w = sizeof line - 1 - l;
            memcpy(line + l, p, w);
            l += w;
            p += w;
            while (*p == ' ') p++;
        }
    }
    if (l) fprintf(f, "%.*s\n", (int)l, line);
}

_Static_assert(BD_AGREEMENT_VERSION == BURNER_AGREEMENT_VERSION, "the service and the window must show and require the same agreement");

static void print_agreement(FILE *f)
{
    int i;
    fprintf(f, "GPU TUNING IS AT YOUR OWN RISK  (SRS Burner agreement, version %d)\n\n", BD_AGREEMENT_VERSION);
    for (i = 0; burner_agreement[i].text; i++) { print_wrapped(f, burner_agreement[i].head, burner_agreement[i].text); fputc('\n', f); }
    fprintf(f, "Accepting it here unlocks changes through SRS's GPU service (srs-burnerd) for the users on its list. Each user\n"
               "accepts it once more in the window (Unlock GPU tuning...) or with: sysreport-search burner agree\n");
}

_Static_assert(BD_CPU_AGREEMENT_VERSION == CPU_AGREEMENT_VERSION, "the service and the window must show and require the same CPU agreement");

/* (3.3, Task 6) the CPU agreement (cpu_agree.h; version 1, approved by the owner 2026-12-08) */
static void print_cpu_agreement(FILE *f)
{
    int i;
    fprintf(f, "%s  (SRS CPU agreement, version %d)\n\n", CPU_AGREEMENT_TITLE, CPU_AGREEMENT_VERSION);
    for (i = 0; cpu_agreement[i].text; i++) { print_wrapped(f, cpu_agreement[i].head, cpu_agreement[i].text); fputc('\n', f); }
    /* (release, owner 2026-12-10, D-1 answer b) "the CPU settings this agreement covers" (was: "the CPU's Curve Optimizer"). Acceptance is keyed to
       the version number only (cpu.conf cpu_agreement = V, SRSDEF.ini "V, date"), so this text changes in place: still version 2 */
    fprintf(f, "Accepting it here allows SRS's service (srs-burnerd) to change the CPU settings this agreement covers for the users on its\n"
               "list. It switches no other program off: stop other tools that change the CPU's settings yourself. Each user accepts it\n"
               "once more in SRS (the CPU Tuning or CO Search window, or sysreport-search cpu-tune agree).\n");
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
    if (pw->pw_uid == (uid_t)-1) { fprintf(stderr, "srs-burnerd: the user %s has the user id 4294967295, which is no user id; nothing was changed\n", pw->pw_name); return -1; }
    *uid = pw->pw_uid;
    snprintf(nm, n, "%s", pw->pw_name);
    return 0;
}

static const char *const sc_on[] = { "enable", "--now", "--", "srs-burnerd.socket", NULL };
static const char *const sc_off[] = { "disable", "--now", "--", "srs-burnerd.socket", NULL };
static const char *const sc_stop[] = { "stop", "--", "srs-burnerd.service", NULL };

/* 3.0, NVIDIA: the unit's drop-in. NVML talks to the NVIDIA driver through its device files (/dev/nvidiactl, /dev/nvidiaN),
   which the unit's PrivateDevices=yes hides, and the driver lets only CAP_SYS_ADMIN change clocks and power limits
   (as NVIDIA's open kernel module's source reads; not yet checked on a real card). Written ONLY on a PC where --setup
   finds an NVIDIA card (vendor 0x10de, driver nvidia): an AMD-only PC keeps the unit exactly as shipped. 3.0 phase 11
   triple check: TWO variants - until the GPU tuning agreement is accepted the drop-in gives ONLY the device files (NVML
   can read the card; nothing can be changed anyway), and CAP_SYS_ADMIN (with the one system call that lets the service
   drop it again, capset) is added only when the agreement is accepted, and taken away again by a --setup that does not
   keep the agreement. The service also drops CAP_SYS_ADMIN itself at its start when it finds no NVIDIA card or no
   accepted agreement (serve) */
#define NV_DROPIN_HEAD \
    "# srs-burnerd.service: drop-in for NVIDIA cards (SRS 3.0; NVIDIA support is UNTESTED on real cards).\n" \
    "# Written by \"srs-burnerd --setup\" because this PC has an NVIDIA card; removed by \"srs-burnerd --remove\", and by\n" \
    "# --setup on a PC without one. NVIDIA's management library (NVML) needs the NVIDIA device files, which the unit's\n" \
    "# PrivateDevices=yes hides: here the whole /dev becomes visible again, but the device policy lets the service open\n" \
    "# only the pseudo devices (null, zero, random, ...) and the NVIDIA device files listed.\n"
#define NV_DROPIN_TRIP \
    "# TRIPWIRE: while this drop-in exists, never add @mount to the unit's system call filter and never remove its\n" \
    "# RestrictNamespaces= or SystemCallFilter=~@privileged lines (with CAP_SYS_ADMIN they are what keeps mount calls from\n" \
    "# undoing ProtectSystem=, ProtectHome=, PrivateTmp= and the read-only /sys). See man 8 srs-burnerd, NVIDIA.\n"
#define NV_DROPIN_DEV \
    "[Service]\n" \
    "PrivateDevices=no\n" \
    "DevicePolicy=closed\n" \
    "DeviceAllow=/dev/nvidiactl rw\n" \
    "DeviceAllow=/dev/nvidia0 rw\nDeviceAllow=/dev/nvidia1 rw\nDeviceAllow=/dev/nvidia2 rw\nDeviceAllow=/dev/nvidia3 rw\n" \
    "DeviceAllow=/dev/nvidia4 rw\nDeviceAllow=/dev/nvidia5 rw\nDeviceAllow=/dev/nvidia6 rw\nDeviceAllow=/dev/nvidia7 rw\n"
static const char nv_dropin_dev[] = NV_DROPIN_HEAD
    "# The GPU tuning agreement is NOT accepted on this PC, so the service gets NO capability: it can read the NVIDIA card,\n"
    "# not change it. Accepting the agreement (srs-burnerd --setup --accept-agreement=V) writes this file again with the one\n"
    "# capability the NVIDIA driver asks for before a change, CAP_SYS_ADMIN.\n"
    NV_DROPIN_TRIP NV_DROPIN_DEV;
static const char nv_dropin_cap[] = NV_DROPIN_HEAD
    "# The GPU tuning agreement is accepted: the NVIDIA driver lets only a process with CAP_SYS_ADMIN change clocks and power\n"
    "# limits (as NVIDIA's open kernel module's source reads; not yet checked on a real card), so the service gets that ONE\n"
    "# capability, and the one system call (capset) it needs to drop it again at its start when it finds no NVIDIA card.\n"
    "# CAP_SYS_ADMIN is the widest of root's split-off powers; every other setting of the unit stays. A --setup that does\n"
    "# not keep the agreement writes the file again without it.\n"
    NV_DROPIN_TRIP NV_DROPIN_DEV
    "CapabilityBoundingSet=CAP_SYS_ADMIN\n"
    "SystemCallFilter=capset\n";

static int nv_card_here(void)   /* an NVIDIA card with the nvidia driver under /sys (the hook is not set here: NVML is not asked) */
{
    bc_card cards[BC_MAXGPU];
    int n = bc_cards(P.root, cards, BC_MAXGPU, 0), i;
    for (i = 0; i < n; i++) if (cards[i].vendor_id == 0x10de && !strcmp(cards[i].driver, "nvidia")) return 1;
    return 0;
}

static const char *const sc_reload[] = { "daemon-reload", NULL };
/* a service that already runs keeps its old sandbox until it starts again: restarted only if it runs (try-restart) */
static const char *const sc_retry[] = { "try-restart", "--", "srs-burnerd.service", NULL };

/* the drop-in's folder: made if missing (its parent must exist), and an existing one must be a real folder of root's that
   only root may write in. 0 = usable */
static int dropin_dir(const char *dir)
{
    struct stat st;
    if (lstat(dir, &st)) {
        if (errno != ENOENT || mkdir(dir, 0755)) { fprintf(stderr, "srs-burnerd: cannot make %s: %s\n", dir, strerror(errno)); return -1; }
        if (lstat(dir, &st)) { fprintf(stderr, "srs-burnerd: cannot check %s: %s\n", dir, strerror(errno)); return -1; }
    }
    if (!S_ISDIR(st.st_mode) || (long)st.st_uid != P.owner_uid || (st.st_mode & 022)) {
        fprintf(stderr, "srs-burnerd: %s must be a folder that belongs to root and that only root may write in; the NVIDIA drop-in is not written\n", dir);
        return -1;
    }
    return 0;
}

/* is the file at path exactly body? (a plain file of root's; never through a symbolic link) */
static int same_file(const char *path, const char *body)
{
    char buf[8192];
    size_t got = 0, l = strlen(body);
    ssize_t r;
    struct stat st;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return 0;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || (long)st.st_uid != P.owner_uid || (st.st_mode & 022)) { close(fd); return 0; }
    while (got < sizeof buf && (r = read(fd, buf + got, sizeof buf - got)) > 0) got += (size_t)r;
    close(fd);
    return got == l && !memcmp(buf, body, l);
}

/* RTM fix p2-F20: a daemon-reload (or the restart) after the drop-in changed failed - noted in the drop-in's folder (a
   dot file: systemd reads only *.conf there), so that the next --setup, which finds the drop-in as it should be, runs them
   again instead of returning at once with the running unit still on its old settings */
static void reload_note(const char *dir, int on)
{
    char m[320];
    int fd;
    snprintf(m, sizeof m, "%s/.srs-burnerd-reload-pending", dir);
    if (!on) { unlink(m); return; }
    if ((fd = open(m, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW | O_NOCTTY, 0600)) >= 0) { fsync(fd); close(fd); }
}
static int reload_noted(const char *dir)
{
    char m[320];
    struct stat st;
    snprintf(m, sizeof m, "%s/.srs-burnerd-reload-pending", dir);
    return !lstat(m, &st) && S_ISREG(st.st_mode);
}

/* the drop-in as this PC needs it: want 0 = none (no NVIDIA card), 1 = the NVIDIA device files only (the agreement is
   not accepted), 2 = the device files and CAP_SYS_ADMIN (accepted). Written, or removed, ONLY when that changes the file
   (3.0 phase 11 triple check: an unchanged drop-in means no daemon-reload and no restart of a running service); then
   systemctl daemon-reload, and try-restart when restart is set. 0 = as needed; -1 = it could not be written or removed;
   -2 = written, but the reload or the restart failed (noted: the next --setup runs them again) */
static int nv_dropin_sync(int want, int restart)
{
    struct stat st;
    char dir[260], *sl;
    const char *body = want == 2 ? nv_dropin_cap : nv_dropin_dev;
    int have;
    if (!P.dropin[0]) return 0;   /* (the test build without a drop-in place named) */
    have = !lstat(P.dropin, &st);
    snprintf(dir, sizeof dir, "%s", P.dropin);
    if ((sl = strrchr(dir, '/')) && sl != dir) *sl = 0;
    if (want) {
        if (have && same_file(P.dropin, body)) {
            if (!reload_noted(dir)) return 0;
            printf("The unit's NVIDIA drop-in is in place, but the systemctl daemon-reload (or restart) after it failed last time: done again now.\n");
            goto reload;
        }
        if (dropin_dir(dir) || write_file_in(dir, P.dropin, body, strlen(body))) return -1;
        if (want == 2) printf("This PC has an NVIDIA card: the service's unit gets the NVIDIA device files and one capability, CAP_SYS_ADMIN (the GPU\n"
                              "tuning agreement is accepted) - %s. NVIDIA support is UNTESTED on real cards - please report what you see.\n", P.dropin);
        else printf("This PC has an NVIDIA card: the service's unit gets the NVIDIA device files, so it can read the card (%s).\n"
                    "The capability the NVIDIA driver asks for before a change (CAP_SYS_ADMIN) is added only once the GPU tuning agreement\n"
                    "is accepted. NVIDIA support is UNTESTED on real cards - please report what you see.\n", P.dropin);
    } else if (have) {
        int fd;
        if (unlink(P.dropin)) { fprintf(stderr, "srs-burnerd: cannot remove %s: %s\n", P.dropin, strerror(errno)); return -1; }
        reload_note(dir, 0);   /* (a note of an earlier failed reload must not keep the folder) */
        rmdir(dir);   /* (only when empty: another drop-in of the administrator's stays) */
        if ((sl = strrchr(dir, '/')) && sl != dir) *sl = 0;
        if ((fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) { fsync(fd); close(fd); }
        printf("The NVIDIA drop-in of the service's unit is removed (%s).\n", P.dropin);
    } else return 0;
reload:
    if (run_systemctl(sc_reload)) {
        fprintf(stderr, "srs-burnerd: systemctl daemon-reload failed: the unit's NVIDIA drop-in takes effect after it (run the set-up again, or "
                        "systemctl daemon-reload)\n");
        if (want) { reload_note(dir, 1); return -2; }
    } else if (restart && run_systemctl(sc_retry)) {
        fprintf(stderr, "srs-burnerd: systemctl try-restart srs-burnerd.service failed: the running service keeps its old settings until it starts "
                        "again\n");
        if (want) { reload_note(dir, 1); return -2; }
    } else if (want) reload_note(dir, 0);
    return 0;
}

/* --setup / --remove of one user: the drop-in for this PC and the agreement kept (a failure warns; set-up goes on) */
static void nv_dropin_for(int agr)
{
    int want = nv_card_here() ? (agr == BD_AGREEMENT_VERSION ? 2 : 1) : 0;
    int rc = nv_dropin_sync(want, 1);
    if (rc == -2)
        fprintf(stderr, "srs-burnerd: WARNING: the unit's NVIDIA drop-in (%s) is in place, but systemd has not taken it up yet; the set-up goes on. "
                        "SRS's GPU service cannot use the NVIDIA card as set until it has: run the set-up again (it repeats the reload)\n", P.dropin);
    else if (rc)
        fprintf(stderr, "srs-burnerd: WARNING: the unit's NVIDIA drop-in (%s) could not be %s; the set-up goes on. %s\n", P.dropin, want ? "written" : "removed",
                want ? "SRS's GPU service cannot use the NVIDIA card until it is (run the set-up again)." :
                       "Delete it by hand, then: systemctl daemon-reload");
}

/* --setup with only --accept-cpu-agreement (no --accept-agreement): no GPU text, no GPU lock notice, no Tux Burner switch-off */
static int cpu_only_setup(int accept, int cpu_accept) { return accept < 0 && cpu_accept >= 0; }

static int do_setup(const char *name, int accept, int cpu_accept)
{
    unsigned uids[BD_MAX_UIDS];
    char why[300], nm[64];
    uid_t uid;
    struct stat st;
    int n, i, have = 0, agr = 0;
    if (accept >= 0 && accept != BD_AGREEMENT_VERSION) {
        fprintf(stderr, "srs-burnerd: this srs-burnerd shows the GPU tuning agreement version %d, not %d. Read it first: %s --agreement\n",
                BD_AGREEMENT_VERSION, accept, BD_PROGRAM);
        return 2;
    }
    if (cpu_accept >= 0 && cpu_accept != BD_CPU_AGREEMENT_VERSION) {
        fprintf(stderr, "srs-burnerd: this srs-burnerd shows the CPU CO agreement version %d, not %d. Read it first: %s --cpu-agreement\n",
                BD_CPU_AGREEMENT_VERSION, cpu_accept, BD_PROGRAM);
        return 2;
    }
    if (setup_user(name, &uid, nm, sizeof nm)) return 2;
    n = load_allowed(uids, BD_MAX_UIDS, &agr, why, sizeof why);
    if (n < 0) { fprintf(stderr, "srs-burnerd: %s. It is replaced with a new one.\n", why); n = 0; agr = 0; }
    for (i = 0; i < n; i++) if (uids[i] == (unsigned)uid) have = 1;
    if (!have) {
        if (n >= BD_MAX_UIDS) { fprintf(stderr, "srs-burnerd: the list already has %d users; remove one first\n", BD_MAX_UIDS); return 1; }
        uids[n++] = (unsigned)uid;
    }
    if (accept == BD_AGREEMENT_VERSION) agr = accept;
    else if (agr != BD_AGREEMENT_VERSION) agr = 0;   /* an older (or unknown) version is not kept: it unlocks nothing */
    if (cpu_accept == BD_CPU_AGREEMENT_VERSION) {   /* (Task 7, M3) the CPU file is checked BEFORE anything is written: never half applied */
        int ca, cf, cfs;
        char cw[300];
        if (load_cpu_conf(&ca, &cf, &cfs, cw, sizeof cw)) {
            fprintf(stderr, "srs-burnerd: %s. It is not changed; fix it, or remove it. Nothing was changed (the settings file neither)\n", cw);
            return 1;
        }
    }
    if (write_config(uids, n, agr)) return 1;
    nv_dropin_for(agr);
    if (cpu_accept == BD_CPU_AGREEMENT_VERSION) {   /* (3.3) the CPU agreement: cpu.conf, written whole; the floor and chain D's lines stay */
        char v[16];
        snprintf(v, sizeof v, "%d", cpu_accept);
        if (bd_cpu_conf_put("cpu_agreement", v)) return 1;
    }
    /* (F13) only the CPU agreement accepted: the set-up (user, socket) is the normal one, but it touches no program of the GPU's:
       Tux Burner's service is neither named nor switched off */
    if (!cpu_only_setup(accept, cpu_accept) && !tb_switch_off(accept == BD_AGREEMENT_VERSION) && !stat(P.tb_socket, &st))
        printf("Note: Tux Burner's service is running too (%s). Two GPU services must not change the same card, so "
               "srs-burnerd refuses every change while it runs. To stop it: sudo systemctl disable --now tux-burnerd.service\n", P.tb_socket);
    if (run_systemctl(sc_on)) {
        fprintf(stderr, "srs-burnerd: the user is allowed (%s), but the service could not be switched on: "
                        "systemctl enable --now srs-burnerd.socket failed\n", P.config);
        return 1;
    }
    printf("SRS's GPU service (srs-burnerd) is set up for user %s (user id %u).\n", nm, (unsigned)uid);
    if (cpu_only_setup(accept, cpu_accept)) {
        printf("The CPU CO agreement (version %d) is accepted; GPU tuning stays as it was. Nothing was switched off: stop other tools that change "
               "the CPU's settings yourself.\nTo take the CPU agreement back: pkexec %s --remove\n", CPU_AGREEMENT_VERSION, BD_PROGRAM);
        return 0;
    }
    if (agr == BD_AGREEMENT_VERSION)
        printf("The GPU tuning agreement (version %d) is accepted: the service may change AMD settings (and NVIDIA settings, untested),\n"
               "inside its limits (%s --limits shows them). To switch it off again: pkexec %s --remove\n", agr, BD_PROGRAM, BD_PROGRAM);
    else {
        printf("It reads the graphics card's settings. CHANGES STAY LOCKED until the GPU tuning agreement is accepted:\n\n");
        print_agreement(stdout);
        printf("\nTo accept it: pkexec %s --setup --accept-agreement=%d\nTo switch the service off again: pkexec %s --remove\n",
               BD_PROGRAM, BD_AGREEMENT_VERSION, BD_PROGRAM);
    }
    if (cpu_accept == BD_CPU_AGREEMENT_VERSION)
        printf("The CPU CO agreement (version %d) is accepted too: the service may change the CPU's Curve Optimizer, inside its floor "
               "(%s --limits shows it).\n", CPU_AGREEMENT_VERSION, BD_PROGRAM);
    return 0;
}

/* --remove: the start-up profile goes with its user (uid = (unsigned)-1: whoever's; then also the "tuned" note) */
static void boot_record_drop(unsigned uid)
{
    char p[300], b[2048], want[40];
    int fd;
    ssize_t r;
    if (!P.state[0]) return;
    snprintf(p, sizeof p, "%s/boot-profile", P.state);
    if (uid != (unsigned)-1) {
        if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0) return;
        r = read(fd, b, sizeof b - 1);
        close(fd);
        b[r > 0 ? r : 0] = 0;
        snprintf(want, sizeof want, "\nuid = %u\n", uid);
        if (!strstr(b, want)) return;
    }
    if (!access(p, F_OK)) {
        if (unlink(p)) fprintf(stderr, "srs-burnerd: cannot remove %s: %s\n", p, strerror(errno));
        else printf("The start-up profile the service kept%s is removed.\n", uid != (unsigned)-1 ? " for that user" : "");
    }
    if (uid == (unsigned)-1) { snprintf(p, sizeof p, "%s/tuned", P.state); unlink(p); }
}

/* RTM review L89: --remove stops the service. An open tuning session (or one whose automatic return is due or running)
   would otherwise end silently: the card keeps the values SRS was trying, nothing puts the start values back, and a
   later --setup within the session's time could revive the session and write to the card unattended. So it is said
   loudly (the card, what it means, the way back: a restart of the PC) and the session's record goes with the other
   state. Read from the record on disk (root's, in the state folder; the service writes it whole). 1 = there was one */
static int session_warn_drop(void)
{
    char p[300], b[4096], pci[16] = "", *l;
    int fd, ret = 0;
    ssize_t r;
    if (!P.state[0]) return 0;
    snprintf(p, sizeof p, "%s/session", P.state);
    if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0) return 0;
    r = read(fd, b, sizeof b - 1);
    close(fd);
    b[r > 0 ? r : 0] = 0;
    if ((l = strstr(b, "\npci = "))) sscanf(l + 7, "%15[0-9a-fA-F:.]", pci);
    ret = strstr(b, "\nreturning = 1") ? 2 : 1;
    fprintf(stderr, "srs-burnerd: WARNING: a tuning session of SRS was open%s on the graphics card%s%s%s. Stopping the service ends it: the card\n"
                    "keeps the values SRS was trying, and its start values are NOT put back (the service would have done that by itself).\n"
                    "Restart the PC to get the card back to its factory settings (or LACT's). The session's record is removed, so a later\n"
                    "--setup does not write to the card by itself.\n", ret == 2 ? " (its automatic return had begun)" : "", pci[0] ? " at PCI " : "",
            pci[0] ? pci : "", pci[0] ? "" : " (its address cannot be read)");
    if (unlink(p) && errno != ENOENT) fprintf(stderr, "srs-burnerd: cannot remove %s: %s\n", p, strerror(errno));
    return ret;
}

/* (release ruling 2026-12-10, owner-approved; Fable B1) --remove returns an open CPU session of THIS boot first: with the service
   stopped, this process loads the session's record as a start of the service would (bcp_load) and runs the same return (CO, then the
   limits, then boost / EPP / the highest clocks), tried again for at most BD_REMOVE_RETURN_MS (a try under way is never cut off). A plain
   stop of the service (SIGTERM) still writes nothing: the record stays and the next start in the same boot returns it (bcp_load + the
   watchdog). 0 = no session of this boot, 1 = its start values are back, -1 = not confirmed back (why) */
#define BD_REMOVE_RETURN_MS 30000
/* (review M-e) a srs-burnerd that still answers on the service's socket (one started by hand, outside systemd): 1 = something accepted a
   connection, so --remove never writes beside it */
static int socket_answers(void)
{
    struct sockaddr_un sa;
    int fd, ok;
    if (!P.socket[0] || strlen(P.socket) >= sizeof sa.sun_path) return 0;
    if ((fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)) < 0) return 0;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    memcpy(sa.sun_path, P.socket, strlen(P.socket) + 1);
    ok = connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0;
    close(fd);
    return ok;
}
/* (review M-b) the return's own lines ("<5>srs-burnerd: ...") go to the system log (journalctl -t srs-burnerd), as the service's do - never to
   the removal's terminal; the test build writes them to <state>/cpu-remove.log instead (never the real journal) */
static void forward_log(FILE *t)
{
    char line[1200], p[320];
    FILE *tl = NULL;
    if (!t) return;
    rewind(t);
    if (P.test) { snprintf(p, sizeof p, "%s/cpu-remove.log", P.state); tl = fopen(p, "a"); }
    else openlog("srs-burnerd", LOG_PID, LOG_DAEMON);
    while (fgets(line, sizeof line, t)) {
        char *m = line;
        int prio = LOG_NOTICE;
        line[strcspn(line, "\n")] = 0;
        if (m[0] == '<' && m[1] >= '0' && m[1] <= '7' && m[2] == '>') { prio = m[1] - '0'; m += 3; }
        if (!strncmp(m, "srs-burnerd: ", 13)) m += 13;
        if (!*m) continue;
        if (tl) fprintf(tl, "<%d>%s\n", prio, m);
        else syslog(prio, "srs-burnerd --remove: %s", m);
    }
    if (tl) fclose(tl);
    else closelog();
}
#define REMOVE_LOG_WHERE (P.test ? "cpu-remove.log in the state folder" : "the system log: journalctl -t srs-burnerd")
static int cpu_remove_return(char *why, size_t wn, int *flags)
{
    bs_conf bc;
    bcp_conf cc;
    int r, saved = -1;
    FILE *t = NULL;
    if (wn) why[0] = 0;
    *flags = 0;
    if (!P.state[0]) return 0;   /* no state folder: no record to return from */
    if (socket_answers()) {   /* (review M-e) */
        snprintf(why, wn, "a srs-burnerd still answers on %s (one started by hand?), so SRS did not try (it never writes beside a running service)", P.socket);
        return -1;
    }
    /* the service's own log lines are for the system log, not the terminal of a package removal: collected here and forwarded (forward_log) */
    fflush(stderr);
    if ((t = tmpfile())) { saved = fcntl(2, F_DUPFD_CLOEXEC, 3); if (saved >= 0) dup2(fileno(t), 2); }
    memset(&bc, 0, sizeof bc);
    bc.root = P.root;
    bc.state_dir = P.state;
    bc.owner_uid = P.owner_uid;
    bc.heartbeat_ms = P.heartbeat_ms;
    bc.test_build = P.test;
    bc.gates = svc_gates;
    bs_configure(&bc);
    memset(&cc, 0, sizeof cc);
    cc.root = P.root;
    cc.owner_uid = P.owner_uid;
    cc.heartbeat_ms = P.heartbeat_ms;
    cc.test_build = P.test;
    cc.gates = svc_cpu_gates;
    cc.lock_owner_uid = P.owner_uid;
#ifdef SRS_BURNERD_TEST
    if (P.test) {   /* the test build only: the same stand-ins as serve() */
        const char *lo = getenv("SRS_BURNERD_TEST_LOCK_OWNER_UID"), *rt = getenv("SRS_BURNERD_TEST_CPU_RETRY_MS");
        if (lo && *lo >= '0' && *lo <= '9') cc.lock_owner_uid = atol(lo);
        if (rt && atoi(rt) > 0) cc.test_retry_ms = atoi(rt);
    }
#endif
    bcp_configure(&cc);
    bcp_register_ext(cpw_bcp_ext_pick(P.test));
    bcp_load();
    if (bcp_session_loaded()) {   /* (review M-a) a removal can wait here: say so first */
        printf("Putting an open CPU session's start values back (this can take up to a minute)...\n");
        fflush(stdout);
    }
    cs_smu_writes_enable();   /* the return writes the start values back (only they: ret_start); --remove is srs-burnerd's own main too */
    r = bcp_remove_return(BD_REMOVE_RETURN_MS, why, wn, flags);
    fflush(stderr);
    if (saved >= 0) { dup2(saved, 2); close(saved); }
    forward_log(t);
    if (t) fclose(t);
    if (r < 0 && wn && strlen(why) + 80 < wn)   /* (review M-b) say where the details are */
        snprintf(why + strlen(why), wn - strlen(why), " (details: %s)", REMOVE_LOG_WHERE);
    return r;
}

/* (3.3, Task 6) --remove, the CPU's part: (release ruling 2026-12-10) an open CPU session of this boot is put back first (cpu_remove_return,
   only when the service was stopped); only when that does not succeed is it warned about (restart the PC); its records (cpu-co-session, cpu-co-prev and - Task 8 - cpu-co-bad) are dropped and said so; cpu_agreement goes out of cpu.conf and
   everything else in it - cpu_co_floor and chain D's four limit lines - stays, as limits.conf stays, and that is said. The word is
   "a CPU session", not "a CO session": chain D's settings live in the same session */
static void cpu_remove_part(int stopped)
{
    /* (review M-d) also the limits and boost evidence an earlier boot's record leaves when --remove loads it (bcp_load -> load_earlier) */
    static const char *const recs[] = { "cpu-co-session", "cpu-co-prev", "cpu-co-bad", "cpu-limits-prev", "cpu-boost-prev" };
    char p[300], why[300], l1[300], rwhy[900], names[200] = "";
    int agr, fl, fs, k, had_session = 0, dropped = 0, ret, flags = 0;
    /* only with the service stopped: its return and this one must never send SMU messages side by side (smu_args has no lock between programs) */
    if (stopped) ret = cpu_remove_return(rwhy, sizeof rwhy, &flags);
    else { ret = -1; snprintf(rwhy, sizeof rwhy, "the service could not be stopped, so SRS did not try (it never writes beside a running service)"); }
    if (ret < 0 && P.state[0]) {   /* no session at all: nothing to say */
        snprintf(p, sizeof p, "%s/%s", P.state, recs[0]);
        if (access(p, F_OK)) ret = 0;
    }
    if (ret > 0) {   /* (review M-c) what really happened */
        printf("A CPU session of SRS was open: its start values (CO, limits, boost and highest clocks) were put back and read back before the service was removed.%s\n",
               flags & 1 ? " Core 0 reads 0 either way, so its own value is not confirmed (the other cores are)." : "");
        if (flags & 2) printf("Its record could not be removed after the return; it is removed now with the other records.\n");
    }
    if (P.state[0]) {
        snprintf(p, sizeof p, "%s/%s", P.state, recs[0]);
        had_session = !access(p, F_OK);
        if (ret < 0 || (had_session && ret == 0))   /* (a record SRS could not take as this boot's session: nothing was put back) */
            fprintf(stderr, "srs-burnerd: WARNING: a CPU session is open%s%s; restart the PC to be sure the BIOS values are back. Removing the service "
                            "ends it, and the processor may keep the values SRS was trying until the PC restarts.\n", ret < 0 ? " and putting its start values back did not succeed: " : "",
                    ret < 0 ? rwhy : "");
        for (k = 0; k < (int)(sizeof recs / sizeof recs[0]); k++) {
            snprintf(p, sizeof p, "%s/%s", P.state, recs[k]);
            if (access(p, F_OK)) continue;
            if (unlink(p)) fprintf(stderr, "srs-burnerd: cannot remove %s: %s\n", p, strerror(errno));
            else { dropped++; snprintf(names + strlen(names), sizeof names - strlen(names), "%s%s", names[0] ? ", " : "", recs[k]); }
        }
        if (dropped) printf("The CPU session records the service kept (%s) are removed.\n", names);
    }
    snprintf(l1, sizeof l1, "%s", P.cpu_conf);
    if (load_cpu_conf(&agr, &fl, &fs, why, sizeof why)) { fprintf(stderr, "srs-burnerd: %s. It is left as it is.\n", why); return; }
    if (agr <= 0) return;
    if (bd_cpu_conf_put("cpu_agreement", NULL)) return;
    if (!access(l1, F_OK))
        printf("The CPU CO agreement is removed from %s. What else is in it (cpu_co_floor and the other limit lines) is kept, as limits.conf is kept.\n", l1);
    else printf("The CPU CO agreement is removed (%s is gone: it held nothing else).\n", l1);
}

static int do_remove(const char *name)
{
    unsigned uids[BD_MAX_UIDS];
    char why[300], nm[64];
    uid_t uid;
    int n, i, k = 0, open_session, stopped;
    if (name) {   /* take one user off the list; the last one switches the service off */
        int agr;
        if (setup_user(name, &uid, nm, sizeof nm)) return 2;
        n = load_allowed(uids, BD_MAX_UIDS, &agr, why, sizeof why);
        for (i = 0; i < n; i++) if (uids[i] != (unsigned)uid) uids[k++] = uids[i];
        if (n > 0 && k > 0) {
            if (write_config(uids, k, agr == BD_AGREEMENT_VERSION ? agr : 0)) return 1;
            nv_dropin_for(agr == BD_AGREEMENT_VERSION ? agr : 0);
            boot_record_drop((unsigned)uid);
            printf("User %s may no longer use srs-burnerd; the service stays on for the other users.\n", nm);
            return 0;
        }
    }
    /* the drop-in first (3.0 phase 11 triple check: before, a settings file that could not be removed ended --remove before
       it was reached); the service is stopped below, so it is not restarted for it */
    if (nv_dropin_sync(0, 0)) fprintf(stderr, "srs-burnerd: WARNING: the unit's NVIDIA drop-in (%s) could not be removed; delete it by hand, then: systemctl daemon-reload\n", P.dropin);
    stopped = 1;
    if (run_systemctl(sc_off)) { fprintf(stderr, "srs-burnerd: systemctl disable --now srs-burnerd.socket failed\n"); stopped = 0; }
    if (run_systemctl(sc_stop)) { fprintf(stderr, "srs-burnerd: systemctl stop srs-burnerd.service failed\n"); stopped = 0; }
    open_session = session_warn_drop();   /* after the stop: a service that stops keeps an open session's record on disk */
    cpu_remove_part(stopped);
    if (unlink(P.config) && errno != ENOENT) { fprintf(stderr, "srs-burnerd: cannot remove %s: %s\n", P.config, strerror(errno)); return 1; }
    rmdir(P.confdir);   /* only when empty: a limits file stays (it is the administrator's own choice) */
    boot_record_drop((unsigned)-1);
    printf("SRS's GPU service (srs-burnerd) is switched off and its settings are removed (a start-up profile too).%s\n",
           open_session ? " A tuning session was open: the card keeps the values SRS was trying until the PC restarts (see the warning above)." : "");
    return 0;
}

/* ------------------------------------------------------------------ --limits / --set-limit */
static int do_limits(void)
{
    bp_limits L;
    char why[300];
    if (load_limits(&L, why, sizeof why)) {
        printf("The limits file cannot be used, so srs-burnerd refuses every change:\n  %s\n", why);
        return 1;
    }
    printf("srs-burnerd's limits (%s)\n", P.limits);
    printf("  voltage-floor       %d mV      (%s) the deepest undervolt it writes\n", L.floor_mv, L.floor_source);
    printf("  sclk-ceiling        %+d MHz   (%s) the highest core clock offset it writes\n", L.ceiling_mhz, L.ceiling_source);
    printf("  suggested cap       %+d MHz   (fixed) above it a change needs a typed confirmation\n", L.suggested_cap_mhz);
    printf("  suggested floor     %d mV      (%s) the deepest undervolt a search suggests or a start-up profile holds\n", L.suggested_floor_mv,
           L.suggested_floor_mv < BP_SUGGESTED_FLOOR_MV ? "the floor" : "fixed");
    printf("  allow-lact-override %d         (%s) whether \"test anyway\" while LACT runs is honoured\n", L.allow_lact_override,
           L.allow_lact_override ? "file" : "default");
    printf("  power limit         never above the card's own maximum (power1_cap_max); above the factory limit a\n"
           "                      change needs a typed confirmation. There is no setting for it.\n");
    printf("Defaults: voltage-floor %d mV, sclk-ceiling %+d MHz. Every value must also lie in the card's own driver range.\n",
           BP_DEFAULT_FLOOR_MV, BP_DEFAULT_CEILING_MHZ);
    {   /* (3.3, Task 6) the CPU's, from its own file (cpu.conf); the GPU limits file above holds none of it */
        int agr, fl, fs;
        if (load_cpu_conf(&agr, &fl, &fs, why, sizeof why))
            printf("The CPU file cannot be used, so srs-burnerd refuses every CPU change:\n  %s\n", why);
        else {
            printf("srs-burnerd's CPU limits (%s)\n", P.cpu_conf);
            printf("  cpu-co-floor        %d         (%s) the deepest Curve Optimizer value it writes (%d .. 0)\n", fl, fs ? "file" : "default", BP_CPU_FLOOR_LOWEST);
            /* ==== chain D: --limits listing ==== */
            d_cpu_limits_print(agr);
            if (bd_cpu_agreement_ok(agr, BD_CPU_AGREEMENT_VERSION, why, sizeof why))
                printf("  CPU agreement       accepted (version %d)\n", agr);
            else printf("  CPU agreement       %s: CPU changes stay locked (pkexec %s --setup %s)\n", why, BD_PROGRAM, CPU_ACCEPT_OPT);
        }
    }
    return 0;
}

/* --set-limit voltage-floor=-130 | sclk-ceiling=1200 | allow-lact-override=1 | NAME=default. Moving a limit past its default needs
   --i-accept-the-risk (the window asks for the typed confirmation first, design 4.4); making it stricter does not */
/* (3.3, Task 6) --set-limit cpu-co-floor=N | default: the CPU's Curve Optimizer floor, in cpu.conf (never limits.conf: a 3.2 service
   would distrust that file). -50 .. 0, default -30; below the default needs --i-accept-the-risk and the strong warning, like the
   GPU floor (the administrator's limit only: a window may ask for a stricter floor for one search, never a deeper one) */
static int do_set_cpu_floor(const char *val, int risk)
{
    char why[300], warn[1600], num[16];
    int dflt = !strcmp(val, "default"), agr, fl, fs;
    long v = BP_CPU_FLOOR_DEFAULT;
    char *e;
    if (!dflt) {
        errno = 0;
        v = strtol(val, &e, 10);
        if (errno || e == val || *e) { fprintf(stderr, "srs-burnerd: cpu-co-floor needs a whole number or 'default'\n"); return 2; }
        if (v > 0 || v < BP_CPU_FLOOR_LOWEST) { fprintf(stderr, "srs-burnerd: cpu-co-floor must be %d .. 0\n", BP_CPU_FLOOR_LOWEST); return 2; }
    }
    if (load_cpu_conf(&agr, &fl, &fs, why, sizeof why)) {
        fprintf(stderr, "srs-burnerd: %s. It is not changed; fix it, or remove it\n", why);
        return 1;
    }
    if (!dflt && bp_floor_loosens(BP_FLOOR_CPU, (int)v)) {
        bp_floor_warning(warn, sizeof warn, BP_FLOOR_CPU, (int)v, "cpu-co-floor", BD_PROGRAM);
        fputs(warn, stdout);
        if (!risk) {
            fprintf(stderr, "srs-burnerd: not changed. To confirm, run it again with --i-accept-the-risk\n");
            return 1;
        }
    }
    snprintf(num, sizeof num, "%ld", v);
    if (bd_cpu_conf_put("cpu_co_floor", dflt || v == BP_CPU_FLOOR_DEFAULT ? NULL : num)) return 1;
    if (dflt || v == BP_CPU_FLOOR_DEFAULT) printf("srs-burnerd's CPU floor is back at its default (cpu-co-floor %d).\n", BP_CPU_FLOOR_DEFAULT);
    else printf("srs-burnerd's CPU floor: cpu-co-floor %ld (%s). The service uses it from its next request.\n", v, P.cpu_conf);
    return 0;
}

/* ==== chain D (4.0 CPU writes, Task 5): --limits lines and --set-limit cpu-ppt-max | cpu-tdc-max | cpu-edc-max | cpu-tctl-max.
   Neither sends anything to the SMU or reads the PM table (H2): they only read and write cpu.conf, and the service enforces the limits
   (and the fused Tjmax for Tctl) when a CPU session begins. ==== */
/* 0..CS_LIM_N-1 when the name (len bytes) is one of D's four --set-limit names, else -1 */
static int d_lim_which(const char *name, size_t len)
{
    int i;
    for (i = 0; i < CS_LIM_N; i++)
        if (len == strlen(bd_lim_name(i)) && !strncmp(name, bd_lim_name(i), len)) return i;
    return -1;
}

static int do_set_cpu_lim(int which, const char *val, int risk)
{
    static const char *const unit[CS_LIM_N] = { "W", "A", "A", "C" };
    char why[300], num[16];
    int dflt = !strcmp(val, "default"), agr, fl, fs, hi = which == CS_LIM_TCTL ? BD_LIM_TCTL_PARSE_MAX : BD_LIM_PARSE_MAX;
    long v = 0;
    char *e;
    const char *nm = bd_lim_name(which);
    if (!dflt) {
        errno = 0;
        v = strtol(val, &e, 10);
        if (val[0] < '1' || val[0] > '9' || errno || e == val || *e) { fprintf(stderr, "srs-burnerd: %s needs a whole number (digits only, no sign, no leading 0) or 'default'\n", nm); return 2; }
        if (v > hi || v < 10) { fprintf(stderr, "srs-burnerd: %s must be 10 .. %d %s, and not below %d %s\n", nm, hi, unit[which], bd_lim_floor(which), unit[which]); return 2; }
        if (v < bd_lim_floor(which)) {
            fprintf(stderr, "srs-burnerd: %s %ld %s is below what srs-burnerd sets (lowest %d %s)\n", nm, v, unit[which], bd_lim_floor(which), unit[which]);
            return 2;
        }
    }
    if (load_cpu_conf(&agr, &fl, &fs, why, sizeof why)) {
        fprintf(stderr, "srs-burnerd: %s. It is not changed; fix it, or remove it\n", why);
        return 1;
    }
    /* above the default (PPT, TDC, EDC) means more power or current, so it needs the risk flag and the warning; a lower value only slows the
       CPU. Tctl is never above the fused maximum (the service sees to it), so no value of it needs the flag */
    if (!dflt && which != CS_LIM_TCTL && v > bd_lim_default(which)) {
        printf("RAISE THE CPU'S %s LIMIT ABOVE ITS DEFAULT (%s %ld %s, default %d %s)\n"
               "A higher limit lets the CPU use more power or current and makes more heat; a cooler that cannot keep up makes it slow\n"
               "itself down or switch the PC off. It can also wear the CPU and the board sooner. SRS never raises a voltage. To go back:\n"
               "  pkexec %s --set-limit %s=default\n",
               which == CS_LIM_PPT ? "PPT" : which == CS_LIM_TDC ? "TDC" : "EDC", nm, v, unit[which], bd_lim_default(which), unit[which], BD_PROGRAM, nm);
        if (!risk) {
            fprintf(stderr, "srs-burnerd: not changed. To confirm, run it again with --i-accept-the-risk\n");
            return 1;
        }
    }
    snprintf(num, sizeof num, "%ld", v);
    if (bd_cpu_conf_put(bd_lim_key(which), dflt || (which != CS_LIM_TCTL && v == bd_lim_default(which)) ? NULL : num)) return 1;
    if (which == CS_LIM_TCTL) {
        if (dflt) printf("srs-burnerd's Tctl limit line is removed: a CPU session sets Tctl only lower than its value when the session begins (SRS reads no fused maximum).\n");
        else printf("srs-burnerd's Tctl limit: %s %ld C (%s). A CPU session also sets Tctl only lower than its value when the session begins (SRS reads no fused maximum).\n", nm, v, P.cpu_conf);
    } else if (dflt || v == bd_lim_default(which)) printf("srs-burnerd's %s is back at its default (%d %s).\n", nm, bd_lim_default(which), unit[which]);
    else printf("srs-burnerd's CPU limit: %s %ld %s (%s). The service uses it from its next request.\n", nm, v, unit[which], P.cpu_conf);
    return 0;
}

static int do_set_limit(const char *spec, int risk)
{
    bp_limits L;
    char why[300], body[1024], *e;
    const char *eq = strchr(spec, '=');
    int floor_mv, ceil_mhz, allow, is_floor, is_lact, dflt, loosen;
    long v = 0;
    size_t l;
    const char *nm;
    if (!eq) { fprintf(stderr, "srs-burnerd: --set-limit needs NAME=VALUE: voltage-floor=MV, sclk-ceiling=MHZ, allow-lact-override=0|1 or cpu-co-floor=N (or NAME=default)\n"); return 2; }
    if ((size_t)(eq - spec) == 12 && !strncmp(spec, "cpu-co-floor", 12)) return do_set_cpu_floor(eq + 1, risk);
    /* ==== chain D: --set-limit cpu-*-max routing ==== */
    { int dw = d_lim_which(spec, (size_t)(eq - spec)); if (dw >= 0) return do_set_cpu_lim(dw, eq + 1, risk); }
    is_lact = (size_t)(eq - spec) == 19 && !strncmp(spec, "allow-lact-override", 19);
    if ((size_t)(eq - spec) == 13 && !strncmp(spec, "voltage-floor", 13)) is_floor = 1;
    else if ((size_t)(eq - spec) == 12 && !strncmp(spec, "sclk-ceiling", 12)) is_floor = 0;
    else if (is_lact) is_floor = 0;
    else {
        fprintf(stderr, "srs-burnerd: unknown limit '%.*s'. There are four: voltage-floor (mV), sclk-ceiling (MHz), "
                        "allow-lact-override (0 or 1) and cpu-co-floor (the CPU's Curve Optimizer floor). The power limit has no setting: it is never above the card's own maximum.\n", (int)(eq - spec), spec);
        return 2;
    }
    nm = is_floor ? "voltage-floor" : is_lact ? "allow-lact-override" : "sclk-ceiling";
    dflt = !strcmp(eq + 1, "default");
    if (!dflt) {
        errno = 0;
        v = strtol(eq + 1, &e, 10);
        if (errno || e == eq + 1 || *e) { fprintf(stderr, "srs-burnerd: %s needs a whole number or 'default'\n", nm); return 2; }
        if (is_floor && (v > 0 || v < BP_LOWEST_FLOOR_MV)) { fprintf(stderr, "srs-burnerd: voltage-floor must be %d .. 0 mV\n", BP_LOWEST_FLOOR_MV); return 2; }
        if (is_lact && v != 0 && v != 1) { fprintf(stderr, "srs-burnerd: allow-lact-override must be 0 or 1\n"); return 2; }
        if (!is_floor && !is_lact && (v < 0 || v > BP_HIGHEST_CEILING_MHZ)) { fprintf(stderr, "srs-burnerd: sclk-ceiling must be 0 .. %d MHz\n", BP_HIGHEST_CEILING_MHZ); return 2; }
    }
    if (load_limits(&L, why, sizeof why)) {
        fprintf(stderr, "srs-burnerd: %s. It is replaced; the other limit goes back to its default.\n", why);
        bp_limits_default(&L);
    }
    floor_mv = L.floor_mv;
    ceil_mhz = L.ceiling_mhz;
    allow = L.allow_lact_override;
    if (is_floor) floor_mv = dflt ? BP_DEFAULT_FLOOR_MV : (int)v;
    else if (is_lact) allow = dflt ? 0 : (int)v;
    else ceil_mhz = dflt ? BP_DEFAULT_CEILING_MHZ : (int)v;
    loosen = bp_limit_loosens(is_floor ? BP_LIM_FLOOR : is_lact ? BP_LIM_LACT : BP_LIM_CEILING, is_floor ? floor_mv : is_lact ? allow : ceil_mhz);
    if (loosen) {
        /* (3.0: the warning is burner_plan.c's bp_limit_warning, the one text the window's Limits and LACT... dialog shows) */
        char warn[1600];
        bp_limit_warning(warn, sizeof warn, is_floor ? BP_LIM_FLOOR : is_lact ? BP_LIM_LACT : BP_LIM_CEILING,
                         is_floor ? floor_mv : is_lact ? allow : ceil_mhz, BD_PROGRAM);
        fputs(warn, stdout);
        if (!risk) {
            fprintf(stderr, "srs-burnerd: not changed. To confirm, run it again with --i-accept-the-risk\n");
            return 1;
        }
    }
    if (floor_mv == BP_DEFAULT_FLOOR_MV && ceil_mhz == BP_DEFAULT_CEILING_MHZ && !allow) {
        if (unlink(P.limits) && errno != ENOENT) { fprintf(stderr, "srs-burnerd: cannot remove %s: %s\n", P.limits, strerror(errno)); return 1; }
        printf("srs-burnerd's limits are back at their defaults (voltage-floor %d mV, sclk-ceiling %+d MHz).\n", floor_mv, ceil_mhz);
        return 0;
    }
    l = (size_t)snprintf(body, sizeof body,
        "# srs-burnerd limits (SRS Burner). Written by \"srs-burnerd --set-limit\"; see man 8 srs-burnerd.\n"
        "# A value missing here is at its default (voltage floor %d mV, core clock ceiling %+d MHz).\n"
        "# A line srs-burnerd does not know, or a value out of bounds, makes it refuse every change.\n",
        BP_DEFAULT_FLOOR_MV, BP_DEFAULT_CEILING_MHZ);
    if (floor_mv != BP_DEFAULT_FLOOR_MV) l += (size_t)snprintf(body + l, sizeof body - l, "voltage_floor_mv = %d\n", floor_mv);
    if (ceil_mhz != BP_DEFAULT_CEILING_MHZ) l += (size_t)snprintf(body + l, sizeof body - l, "sclk_ceiling_mhz = %d\n", ceil_mhz);
    if (allow) l += (size_t)snprintf(body + l, sizeof body - l, "allow_lact_override = 1\n");
    if (write_atomic(P.limits, body, l)) return 1;
    printf("srs-burnerd's limits: voltage-floor %d mV, sclk-ceiling %+d MHz, allow-lact-override %d (%s). The service uses them from its next request.\n",
           floor_mv, ceil_mhz, allow, P.limits);
    return 0;
}

/* ------------------------------------------------------------------ main */
static void usage(FILE *f)
{
    fprintf(f,
        "usage: srs-burnerd [--setup [--user NAME] [--accept-agreement=V] [--accept-cpu-agreement=V] | --remove [--user NAME] |\n"
        "                    --set-limit NAME=VALUE [--i-accept-the-risk] | --agreement | --cpu-agreement |\n"
        "                    --cpu-agreement-version | --limits | --paths | --version | --help]\n"
        "\n"
        "srs-burnerd is SRS Burner's GPU service: a small root service that SRS's window and command line ask over\n"
        "the socket %s. It reads the cards' settings, ranges and live readings, and it is the only part of SRS that\n"
        "changes an AMD card's voltage offset, core clock offset, memory clock and power limit: inside the driver's\n"
        "range and its own limits, never while LACT runs unless asked to test anyway, read back after every change.\n"
        "NVIDIA cards (UNTESTED on real cards): core and memory clock offsets, a power limit at or below factory and a\n"
        "clock lock, through NVIDIA's NVML (loaded only for an NVIDIA card); the voltage / clock curve is only read.\n"
        "Changes stay locked until the GPU tuning agreement is accepted.\n"
        "\n"
        "  (no option)        serve; systemd starts it through srs-burnerd.socket\n"
        "  --setup            allow a user and switch the service on (as root: pkexec %s --setup); on a PC with an\n"
        "                     NVIDIA card it also writes the unit's NVIDIA drop-in (device files, CAP_SYS_ADMIN)\n"
        "      --user NAME    the user to allow (default: the user who ran pkexec or sudo)\n"
        "      --accept-agreement=V\n"
        "                     accept the GPU tuning agreement (V = %d, the version this build shows): unlocks changes\n"
        "      --accept-cpu-agreement=V\n"
        "                     accept the CPU CO agreement (V = %d, the version this build shows): writes\n"
        "                     the CPU file. Alone it leaves GPU tuning as it was and switches no program off\n"
        "  --remove           switch the service off and remove its settings and the start-up profile it keeps\n"
        "                     (--user NAME: only that user, and that user's start-up profile)\n"
        "  --set-limit NAME=VALUE\n"
        "                     voltage-floor=MV (default %d), sclk-ceiling=MHZ (default %d), allow-lact-override=0|1\n"
        "                     (default 0), cpu-co-floor=N (-50 .. 0, default %d; the CPU file), or NAME=default; as root.\n"
        "      --i-accept-the-risk   needed to move a limit past its default (a strong warning is shown)\n"
        "  --agreement        print the GPU tuning agreement\n"
        "  --cpu-agreement    print the CPU CO agreement\n"
        "  --cpu-agreement-version\n"
        "                     print the CPU agreement's version number\n"
        "  --limits           print the limits in force\n"
        "  --paths            print the socket and files this program uses\n"
        "  --version          print the version\n"
        "\n"
        "Installing SRS never switches the service on. See man 8 srs-burnerd.\n", BD_SOCKET, BD_PROGRAM, BD_AGREEMENT_VERSION,
        BD_CPU_AGREEMENT_VERSION, BP_DEFAULT_FLOOR_MV, BP_DEFAULT_CEILING_MHZ, BP_CPU_FLOOR_DEFAULT);
}

int main(int argc, char **argv)
{
    char why[300];
    const char *user = NULL, *limit = NULL;
    int i, setup = 0, rem = 0, paths = 0, agreement = 0, cpu_agr = 0, limits = 0, risk = 0, accept = -1, cpu_accept = -1;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(stdout); return 0; }
        else if (!strcmp(argv[i], "--version")) { printf("srs-burnerd (SRS) %s%s, protocol %d.%d, GPU tuning agreement version %d\n", SRS_VERSION, TEST_BUILD ? " TEST BUILD" : "", BD_PROTOCOL_MAJOR, BD_PROTOCOL_MINOR, BD_AGREEMENT_VERSION); return 0; }
        else if (!strcmp(argv[i], "--setup")) setup = 1;
        else if (!strcmp(argv[i], "--remove")) rem = 1;
        else if (!strcmp(argv[i], "--paths")) paths = 1;
        else if (!strcmp(argv[i], "--agreement")) agreement = 1;
        else if (!strcmp(argv[i], "--cpu-agreement")) cpu_agr = 1;
        else if (!strcmp(argv[i], "--cpu-agreement-version")) { printf("%d\n", CPU_AGREEMENT_VERSION); return 0; }   /* (IR-4: the tests read V from here) */
        else if (!strcmp(argv[i], "--limits")) limits = 1;
        else if (!strcmp(argv[i], "--i-accept-the-risk")) risk = 1;
        else if (!strncmp(argv[i], "--accept-agreement=", 19)) {
            char *e;
            long v;
            errno = 0;
            v = strtol(argv[i] + 19, &e, 10);
            if (errno || e == argv[i] + 19 || *e || v < 0 || v > 1000000) { fprintf(stderr, "srs-burnerd: --accept-agreement needs a version number\n"); return 2; }
            accept = (int)v;
        }
        else if (!strncmp(argv[i], "--accept-cpu-agreement=", 23)) {
            char *e;
            long v;
            errno = 0;
            v = strtol(argv[i] + 23, &e, 10);
            if (errno || e == argv[i] + 23 || *e || v < 0 || v > 1000000) { fprintf(stderr, "srs-burnerd: --accept-cpu-agreement needs a version number\n"); return 2; }
            cpu_accept = (int)v;
        }
        else if (!strcmp(argv[i], "--set-limit") && i + 1 < argc) limit = argv[++i];
        else if (!strncmp(argv[i], "--set-limit=", 12)) limit = argv[i] + 12;
        else if (!strcmp(argv[i], "--user") && i + 1 < argc) user = argv[++i];
        else { fprintf(stderr, "srs-burnerd: unknown option '%s'\n", argv[i]); usage(stderr); return 2; }
    }
    if (setup + rem + paths + agreement + cpu_agr + limits + (limit != NULL) > 1 || (user && !setup && !rem) || (accept >= 0 && !setup) || (cpu_accept >= 0 && !setup) ||
        (risk && !limit)) { usage(stderr); return 2; }
    if (agreement) { print_agreement(stdout); printf("\nTo accept it: pkexec %s --setup --accept-agreement=%d\n", BD_PROGRAM, BD_AGREEMENT_VERSION); return 0; }
    if (cpu_agr) { print_cpu_agreement(stdout); printf("\nTo accept it: pkexec %s --setup %s\n", BD_PROGRAM, CPU_ACCEPT_OPT); return 0; }
    if (paths_init(why, sizeof why)) { fprintf(stderr, "srs-burnerd: %s\n", why); return 2; }
    if (paths) {
        printf("socket    %s\nsettings  %s\nlimits    %s\ncpu       %s\nstate     %s\nresets    %s\nsystem    %s\nsystemctl %s\nnvidia    %s (drop-in %s)\nbuild     %s\n", P.socket, P.config, P.limits, P.cpu_conf,
               P.state[0] ? P.state : "(none: kept in memory only)", P.test ? P.uevents : "the kernel's device events (netlink uevent)",
               P.root[0] ? P.root : "the real /sys", P.systemctl[0] ? P.systemctl : "(not found)",
               P.test ? (P.nvml_lib[0] ? P.nvml_lib : "(no stand-in NVML: nothing is loaded)") : "libnvidia-ml.so.1, libnvidia-api.so.1 (only for an NVIDIA card)",
               P.dropin[0] ? P.dropin : "none", P.test ? "TEST" : "release");
        return 0;
    }
    if (limits) return do_limits();
    /* root first, before anything is read or touched (the test build, run by a test, is the one exception) */
    if (!P.test && geteuid() != 0) {
        fprintf(stderr, "srs-burnerd: this must run as root: %s\n",
                setup ? "pkexec " BD_PROGRAM " --setup" : rem ? "pkexec " BD_PROGRAM " --remove" :
                limit ? "pkexec " BD_PROGRAM " --set-limit NAME=VALUE" : "systemd starts it (srs-burnerd.socket)");
        return 2;
    }
    umask(022);
    if (setup) return do_setup(user, accept, cpu_accept);
    if (rem) return do_remove(user);
    if (limit) return do_set_limit(limit, risk);
    cs_smu_writes_enable();   /* 4.0: SMU writes are switched on only in srs-burnerd's own main: here, and in --remove's return (cpu_remove_return,
                                 the start values only, with the service stopped); make test-co-search checks that no other file calls it */
    return serve();
}
