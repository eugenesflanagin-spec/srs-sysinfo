/* run_record.c - the run-record helpers (see run_record.h): moved out of cycler.c unchanged (4.0), so the CO search and
 * Memory Test keep their records and run locks the way the Core Cycler keeps its own.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "run_record.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void nap(double s)
{
    struct timespec ts = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    while (nanosleep(&ts, &ts) && errno == EINTR) { }
}

static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

static int mkdirs(const char *path, mode_t mode)   /* as gpu_tune_run.c */
{
    char p[512];
    size_t i;
    snprintf(p, sizeof p, "%s", path);
    for (i = 1; p[i]; i++) if (p[i] == '/') { p[i] = 0; mkdir(p, 0700); p[i] = '/'; }
    return mkdir(p, mode) && errno != EEXIST ? -1 : 0;
}

/* the gpu_tune_run.c base_dir pattern: $XDG_STATE_HOME/srs or ~/.local/state/srs, made 0700 when mk */
static const char *base_dir(char *b, size_t n, const char *env, const char *dflt, int mk)
{
    const char *x = getenv(env), *h = getenv("HOME");
    if (x && *x == '/') snprintf(b, n, "%s/srs", x);
    else snprintf(b, n, "%s/%s/srs", h && *h ? h : ".", dflt);
    if (mk) mkdirs(b, 0700);
    return b;
}

const char *rr_state_path(char *b, size_t n, const char *name, int mk)
{
    char d[480];
    snprintf(b, n, "%s/%s", base_dir(d, sizeof d, "XDG_STATE_HOME", ".local/state", mk), name);
    return b;
}

void rr_boot_ident(char *uuid, size_t un, char *bt, size_t bn)
{
    const char *h = testing() ? getenv("SRS_TEST_CYCLER_BOOT") : NULL;
    char line[128];
    FILE *f;
    uuid[0] = bt[0] = 0;
    if (h && !strcmp(h, "none")) return;
    if (!(h && !strcmp(h, "btime")) && (f = fopen("/proc/sys/kernel/random/boot_id", "r"))) {
        if (!fgets(uuid, (int)un, f)) uuid[0] = 0;
        fclose(f);
        uuid[strcspn(uuid, "\n")] = 0;
    }
    if (!(f = fopen("/proc/stat", "r"))) return;
    while (fgets(line, sizeof line, f)) {
        long long t;
        if (sscanf(line, "btime %lld", &t) == 1 && t > 0) { snprintf(bt, bn, "%lld", t); break; }
    }
    fclose(f);
}

int rr_boot_kind(const char *ruuid, const char *rbt)
{
    char uuid[64], bt[32];
    rr_boot_ident(uuid, sizeof uuid, bt, sizeof bt);
    if (ruuid[0] && uuid[0]) return strcmp(ruuid, uuid) ? RR_OTHER : RR_SAME;
    if (rbt[0] && bt[0]) return strcmp(rbt, bt) ? RR_UNSURE : RR_SAME;
    return RR_UNSURE;
}

int rr_lock_take(const char *name)
{
    char p[600];
    int fd, i, e;
    if ((fd = open(rr_state_path(p, sizeof p, name, 1), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600)) < 0) return -1;
    for (i = 0; i < 5; i++) {   /* a reader's short LOCK_SH probe (rr_lock_share) is not a run: try a few times */
        if (!flock(fd, LOCK_EX | LOCK_NB)) return fd;
        if (errno != EWOULDBLOCK && errno != EINTR) break;
        nap(0.02);
    }
    e = errno;
    close(fd);
    errno = e;
    return -1;
}

int rr_lock_share(const char *name, int *busy)
{
    char p[600];
    int fd = open(rr_state_path(p, sizeof p, name, 0), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    *busy = 0;
    if (fd < 0) return -1;
    if (flock(fd, LOCK_SH | LOCK_NB)) { *busy = errno == EWOULDBLOCK; close(fd); return -1; }
    return fd;
}

int rr_lock_busy(const char *name)
{
    char p[600];
    int fd = open(rr_state_path(p, sizeof p, name, 0), O_RDONLY | O_CLOEXEC | O_NOFOLLOW), busy;
    if (fd < 0) return 0;   /* no lock file: no run ever took it */
    busy = flock(fd, LOCK_SH | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);   /* lets go of the probe's shared hold too */
    return busy;
}

/* (gpu_tune_run.c write_synced) */
int rr_write_synced(const char *path, const char *body)
{
    char tmp[600], dir[600], *sl;
    int fd, rc = 0, e = 0;
    size_t l = strlen(body), o = 0;
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if ((fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600)) < 0) return -1;
    while (o < l) {
        ssize_t w = write(fd, body + o, l - o);
        if (w <= 0) { if (w < 0 && errno == EINTR) continue; e = w < 0 ? errno : ENOSPC; rc = -1; break; }
        o += (size_t)w;
    }
    if (!rc && fsync(fd)) { e = errno; rc = -1; }
    close(fd);
    if (!rc && rename(tmp, path)) { e = errno; rc = -1; }
    if (rc) { unlink(tmp); errno = e; return -1; }
    snprintf(dir, sizeof dir, "%s", path);
    if ((sl = strrchr(dir, '/'))) {
        *sl = 0;
        if ((fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) < 0) return -2;
        if (fsync(fd)) { e = errno; close(fd); errno = e; return -2; }
        close(fd);
    }
    return 0;
}
