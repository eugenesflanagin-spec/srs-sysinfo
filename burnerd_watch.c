/* burnerd_watch.c - srs-burnerd's reset watch (see burnerd_watch.h): the kernel's DRM device events on a netlink
 * socket, kept for the quiet wait and the gpu_reset_events request.
 *
 * The events of a GPU reset, as Linux 7.4 sends them (drivers/gpu/drm/drm_drv.c drm_dev_wedged_event, called by
 * amdgpu_device_gpu_recover, amdgpu_job_timedout, amdgpu_userq and kfd after a recovery):
 *   change@/devices/pci0000:00/.../0000:03:00.0/drm/card0  ACTION=change  DEVPATH=...  SUBSYSTEM=drm  WEDGED=none
 *   [PID=1234  TASK=kwin_wayland]  SEQNUM=...
 * Nothing here reads the kernel log, opens a device or a file under /sys, or needs a capability.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_watch.h"
#include "burnerd_boot.h"
#include "burner_card.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
static rw_event ring[RW_MAXEV];
static int nring;
static rw_info info = { 0, "", "", 0, 0, 0, RW_QUIET_MS };
static int sock_fd = -1, feed_fd = -1, running;   /* (feed_fd stays -1 outside the test build) */
static volatile int stop_now;
static pthread_t th;

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static double boot_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_BOOTTIME, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* a value from the event, kept only when it is plain: letters, digits and a few signs (else "?" for each other byte) */
static void plain(char *out, size_t n, const char *s, size_t l, int any_printable)
{
    size_t o = 0, i;
    for (i = 0; i < l && o + 1 < n; i++) {
        unsigned char c = (unsigned char)s[i];
        int ok = isalnum(c) || c == ',' || c == '_' || c == '-' || c == '.' || (any_printable && c >= 0x20 && c < 0x7f && c != '"' && c != '\\');
        out[o++] = ok ? (char)c : '?';
    }
    out[o] = 0;
}

int rw_parse(const char *buf, size_t len, rw_event *e)
{
    const char *p, *end = buf + len, *at, *nul;
    const char *action = NULL, *devpath = NULL, *subsystem = NULL, *wedged = NULL, *task = NULL, *pid = NULL;
    size_t al = 0, dl = 0, sl = 0, wl = 0, tl = 0, pl = 0;
    const char *card, *slash;
    memset(e, 0, sizeof *e);
    e->pid = -1;
    if (!buf || !len || !(nul = memchr(buf, 0, len))) return -1;
    if (!(at = memchr(buf, '@', (size_t)(nul - buf))) || at == buf) return -1;   /* "libudev" and anything else: not the kernel's */
    for (p = nul + 1; p < end; ) {
        const char *z = memchr(p, 0, (size_t)(end - p)), *eq;
        size_t l = z ? (size_t)(z - p) : (size_t)(end - p);
        if ((eq = memchr(p, '=', l))) {
            size_t kl = (size_t)(eq - p), vl = l - kl - 1;
            const char *v = eq + 1;
#define K(name, var, varl) if (kl == sizeof name - 1 && !memcmp(p, name, kl)) { var = v; varl = vl; }
            K("ACTION", action, al) else K("DEVPATH", devpath, dl) else K("SUBSYSTEM", subsystem, sl) else K("WEDGED", wedged, wl)
            else K("TASK", task, tl) else K("PID", pid, pl)
#undef K
        }
        p += l + 1;
    }
    if (!subsystem || sl != 3 || memcmp(subsystem, "drm", 3)) return 0;
    if (!action) { action = buf; al = (size_t)(at - buf); }
    if (!devpath) { devpath = at + 1; dl = (size_t)(nul - at - 1); }
    /* .../<PCI address>/drm/cardN: the card itself (not a connector, not renderD) */
    {
        size_t i;
        char dp[300];
        if (dl >= sizeof dp) return 0;
        memcpy(dp, devpath, dl);
        dp[dl] = 0;
        if (!(card = strstr(dp, "/drm/card"))) return 0;
        for (i = 9; card[i]; i++) if (!isdigit((unsigned char)card[i])) return 0;
        if (i == 9) return 0;
        *(char *)card = 0;   /* dp ends at the PCI device now */
        slash = strrchr(dp, '/');
        if (!slash || !bc_pci_ok(slash + 1)) return 0;
        for (i = 0; slash[1 + i] && i + 1 < sizeof e->pci; i++) e->pci[i] = (char)tolower((unsigned char)slash[1 + i]);
        e->pci[i] = 0;
    }
    if (al == 6 && !memcmp(action, "change", 6) && wedged) {
        plain(e->detail, sizeof e->detail, wedged, wl, 0);
        snprintf(e->kind, sizeof e->kind, "%s", wl == 4 && !memcmp(wedged, "none", 4) ? "gpu-reset" : "gpu-wedged");
    } else if (al == 6 && !memcmp(action, "remove", 6)) snprintf(e->kind, sizeof e->kind, "card-removed");
    else { e->pci[0] = 0; return 0; }
    if (task) plain(e->task, sizeof e->task, task, tl, 1);
    if (pid && pl && pl < 10) {
        size_t i;
        int v = 0;
        for (i = 0; i < pl && isdigit((unsigned char)pid[i]); i++) v = v * 10 + (pid[i] - '0');
        if (i == pl) e->pid = v;
    }
    return 1;
}

static void logw(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void logw(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("<4>srs-burnerd: ", stderr);   /* <4> = a warning in the journal */
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static void add(rw_event *e)
{
    e->boot_s = boot_s();
    e->mono_ms = mono_ms();
    pthread_mutex_lock(&lk);
    if (nring == RW_MAXEV) { memmove(ring, ring + 1, sizeof ring[0] * (RW_MAXEV - 1)); nring--; }
    ring[nring++] = *e;
    if (!strcmp(e->kind, "events-lost")) info.lost++;
    else info.resets++;
    pthread_mutex_unlock(&lk);
    /* the start-up profile: a GPU reset (or a GPU that needs recovery) of its card in a boot in which it was applied
       turns it off. Lost events and a removed card do not: the first names no card, the second is found at the next apply */
    if (!strcmp(e->kind, "gpu-reset") || !strcmp(e->kind, "gpu-wedged") || !strcmp(e->kind, "gpu-lost")) bb_note_reset(e->pci);
    if (!strcmp(e->kind, "gpu-lost"))
        logw("NVML reports the NVIDIA card at PCI %s lost or in need of a reset (%s): no change is written to it for %d s", e->pci, e->detail,
             info.quiet_ms / 1000);
    else if (!strcmp(e->kind, "events-lost"))
        logw("the kernel could not deliver some device events (its buffer overran); a GPU reset may have been among them, so no change "
             "is written to any card for %d s", info.quiet_ms / 1000);
    else
        logw("the kernel reports %s of the graphics card at PCI %s%s%s%s%s%s: no change is written to it for %d s",
             !strcmp(e->kind, "gpu-reset") ? "a GPU reset" : !strcmp(e->kind, "gpu-wedged") ? "a GPU that still needs recovery" : "the removal",
             e->pci, e->detail[0] ? " (WEDGED=" : "", e->detail, e->detail[0] ? ")" : "", e->task[0] ? ", program named by the kernel: " : "",
             e->task, info.quiet_ms / 1000);
}

static void take(const char *buf, size_t len)
{
    rw_event e;
    pthread_mutex_lock(&lk);
    info.seen++;
    pthread_mutex_unlock(&lk);
    if (rw_parse(buf, len, &e) == 1) add(&e);
}

void rw_note_lost(const char *pci, const char *what)
{
    rw_event e;
    int i, recent = 0;
    long long now = mono_ms();
    /* one event per card in 5 s: a card that stays lost answers every request so, and must not flood the event list
       (the quiet wait still starts again with each recorded one) */
    pthread_mutex_lock(&lk);
    for (i = 0; i < nring; i++) if (!strcmp(ring[i].kind, "gpu-lost") && !strcmp(ring[i].pci, pci ? pci : "") && now - ring[i].mono_ms < 5000) recent = 1;
    pthread_mutex_unlock(&lk);
    if (recent) return;
    memset(&e, 0, sizeof e);
    e.pid = -1;
    snprintf(e.kind, sizeof e.kind, "gpu-lost");
    snprintf(e.pci, sizeof e.pci, "%s", pci ? pci : "");
    snprintf(e.detail, sizeof e.detail, "%s", what && !strncmp(what, "NVML", 4) ? "NVML" : "");
    add(&e);
}

static void lost(void)
{
    rw_event e;
    memset(&e, 0, sizeof e);
    e.pid = -1;
    snprintf(e.kind, sizeof e.kind, "events-lost");
    add(&e);
}

static void *watch_main(void *arg)
{
    char buf[8193], feed[16384];
    size_t have = 0;
    (void)arg;
    while (!stop_now) {
        struct pollfd pf = { sock_fd, POLLIN, 0 };
#ifdef SRS_BURNERD_TEST
        if (feed_fd >= 0) {   /* the test build: a text file, followed */
            ssize_t r;
            struct timespec nap = { 0, 50 * 1000000L };
            while ((r = read(feed_fd, feed + have, sizeof feed - 1 - have)) > 0) {
                char *s = feed, *nl;
                have += (size_t)r;
                feed[have] = 0;
                while ((nl = memchr(s, '\n', have - (size_t)(s - feed)))) {
                    size_t l = (size_t)(nl - s), i;
                    if (l == 4 && !memcmp(s, "LOST", 4)) lost();
                    else if (l) {
                        for (i = 0; i < l; i++) if (s[i] == '|') s[i] = 0;
                        s[l] = 0;
                        take(s, l + 1);
                    }
                    s = nl + 1;
                }
                have -= (size_t)(s - feed);
                memmove(feed, s, have);
                if (have >= sizeof feed - 1) have = 0;   /* one line longer than the buffer: dropped */
            }
            nanosleep(&nap, NULL);
            continue;
        }
#else
        (void)feed;
        (void)have;
#endif
        if (poll(&pf, 1, 250) <= 0) continue;
        for (;;) {
            struct sockaddr_nl sa;
            struct iovec iov = { buf, sizeof buf - 1 };
            struct msghdr m;
            ssize_t k;
            memset(&m, 0, sizeof m);
            memset(&sa, 0, sizeof sa);
            m.msg_name = &sa;
            m.msg_namelen = sizeof sa;
            m.msg_iov = &iov;
            m.msg_iovlen = 1;
            k = recvmsg(sock_fd, &m, MSG_DONTWAIT);
            if (k < 0) {
                if (errno == ENOBUFS) { lost(); continue; }   /* events were dropped: one of them may have been a reset */
                break;                                        /* EAGAIN: nothing more now */
            }
            /* only what the kernel itself sent (sender port 0); a message cut short is not read */
            if (m.msg_namelen != sizeof sa || sa.nl_family != AF_NETLINK || sa.nl_pid != 0 || (m.msg_flags & MSG_TRUNC)) continue;
            buf[k] = 0;
            take(buf, (size_t)k);
        }
    }
    return NULL;
}

int rw_start(const char *test_feed, int quiet_ms, char *why, size_t n)
{
    if (n) why[0] = 0;
    if (running) return 0;
    info.quiet_ms = quiet_ms > 0 ? quiet_ms : RW_QUIET_MS;
    if (test_feed) {
#ifndef SRS_BURNERD_TEST
        snprintf(why, n, "a feed of made-up device events exists only in srs-burnerd's test build");
        snprintf(info.why, sizeof info.why, "%s", why);
        return -1;
#else
        if ((feed_fd = open(test_feed, O_RDONLY | O_CLOEXEC | O_NONBLOCK)) < 0) {
            snprintf(why, n, "the test feed %s cannot be read (%s)", test_feed, strerror(errno));
            snprintf(info.why, sizeof info.why, "%s", why);
            return -1;
        }
        snprintf(info.source, sizeof info.source, "a test feed of kernel device events (the test build)");
#endif
    } else {
        struct sockaddr_nl sa;
        int sz = 1024 * 1024;
        memset(&sa, 0, sizeof sa);
        sa.nl_family = AF_NETLINK;
        sa.nl_groups = 1;   /* the kernel's own uevents (udev re-sends them in group 2; not those) */
        snprintf(info.source, sizeof info.source, "the kernel's device events for graphics cards (uevent WEDGED, netlink)");
        if ((sock_fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT)) < 0 ||
            bind(sock_fd, (struct sockaddr *)&sa, sizeof sa)) {
            snprintf(why, n, "the kernel's device events cannot be received (%s)", strerror(errno));
            snprintf(info.why, sizeof info.why, "%s", why);
            if (sock_fd >= 0) close(sock_fd);
            sock_fd = -1;
            return -1;
        }
        if (setsockopt(sock_fd, SOL_SOCKET, SO_RCVBUF, &sz, sizeof sz)) { /* the default buffer then; overruns count as resets */ }
    }
    stop_now = 0;
    if (pthread_create(&th, NULL, watch_main, NULL)) {
        snprintf(why, n, "the reset watch could not start a thread");
        snprintf(info.why, sizeof info.why, "%s", why);
        if (sock_fd >= 0) close(sock_fd);
        if (feed_fd >= 0) close(feed_fd);
        sock_fd = feed_fd = -1;
        return -1;
    }
    running = 1;
    info.listening = 1;
    return 0;
}

void rw_stop(void)
{
    if (!running) return;
    stop_now = 1;
    pthread_join(th, NULL);
    if (sock_fd >= 0) close(sock_fd);
    if (feed_fd >= 0) close(feed_fd);
    sock_fd = feed_fd = -1;
    running = 0;
    info.listening = 0;
}

void rw_status(rw_info *i)
{
    pthread_mutex_lock(&lk);
    *i = info;
    if (!i->source[0]) snprintf(i->source, sizeof i->source, "none");
    pthread_mutex_unlock(&lk);
}

long long rw_quiet_left_ms(const char *pci)
{
    long long now = mono_ms(), left = 0;
    int k;
    pthread_mutex_lock(&lk);
    for (k = 0; k < nring; k++) {
        const rw_event *e = &ring[k];
        long long l = e->mono_ms + info.quiet_ms - now;
        if (pci && pci[0] && e->pci[0] && strcmp(e->pci, pci)) continue;
        if (l > left) left = l;
    }
    pthread_mutex_unlock(&lk);
    return left;
}

int rw_events(rw_event *out, int max, const char *pci, double since_boot_s)
{
    int k, n = 0;
    pthread_mutex_lock(&lk);
    for (k = 0; k < nring && n < max; k++) {
        const rw_event *e = &ring[k];
        if (pci && pci[0] && e->pci[0] && strcmp(e->pci, pci)) continue;
        if (e->boot_s < since_boot_s) continue;
        out[n++] = *e;
    }
    pthread_mutex_unlock(&lk);
    return n;
}

void rw_forget(void)
{
    pthread_mutex_lock(&lk);
    nring = 0;
    pthread_mutex_unlock(&lk);
}
