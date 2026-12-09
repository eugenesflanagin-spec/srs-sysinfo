/* cpw_limits.c - srs-burnerd's one read of the four PBO limits from the PM table (4.0 chain D, Task 11). See cpw_limits.h.
 *
 * Chain C's reader in C's gated order (cpu_pm.h: "header -> gate -> table -> decode: the order that sends no SMU transfer for an
 * unknown layout"), each read under cs_smu_lock, values only through cpm_get. Only tables read from the SMU after the call began count
 * (cpu_pm.c's limiter would otherwise hand an older table back for a second). No SMU message is sent here.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpw_limits.h"
#include "cpu_pm.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CPW_PM_FLOATS 1024          /* the table buffer (0x540104 has 426 floats; cpm_load uses the same size) */

static const int cpw_ids[CS_LIM_N] = { CPMF_PPT_LIMIT, CPMF_TDC_LIMIT, CPMF_EDC_LIMIT, CPMF_THM_LIMIT };
static void (*cpw_progress)(void);
void cpw_pm_limits_progress(void (*fn)(void)) { cpw_progress = fn; }

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* CLOCK_BOOTTIME seconds: the clock cpu_pm.c's limiter keeps its table times in (so a table's age can be turned into when it was read) */
static double boot_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_BOOTTIME, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static void nap_ms(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) && errno == EINTR) ;
}

/* the test build's read log (SRS_TEST_CPUTUNE_PMLOG, with SRS_TESTING=1): one line per real table read */
static void pm_log(void)
{
#ifdef SRS_BURNERD_TEST
    const char *t = getenv("SRS_TESTING"), *f = getenv("SRS_TEST_CPUTUNE_PMLOG");
    int fd;
    if (!t || strcmp(t, "1") || !f || f[0] != '/') return;
    fd = open(f, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return;
    if (write(fd, "pm_table read\n", 14) != 14) { /* a test file: nothing to do */ }
    close(fd);
#endif
}

/* one read of the four limits through C's reader: 1 = read (v[] filled, -1 = not read); -1 = the table cannot be read (*state, why).
   *lo .. *hi = when the table itself was read from the SMU (CLOCK_BOOTTIME seconds): the limiter's age, taken from its own "now", which
   lies between the two clock reads around the call, so the true moment is inside this window (a table the limiter hands out again keeps
   its first read's moment) */
static int one_read(const char *dir, float *t, double *v, double *lo, double *hi, int *state, char *why, size_t wn)
{
    unsigned ver = 0;
    int cn = -1, n = 0, eacces = 0, i;
    double age = 0, t0, t1;
    cpm_vals vals;
    cs_smu_lock();   /* every PM-table reader of the service holds the one SMU lock (chain C's cpu_pm_read too) */
    if (cpm_read_header(dir, &ver, &cn, why, wn)) { cs_smu_unlock(); *state = COS_NO_DRIVER; return -1; }   /* stat + small files: no transfer */
    if (cpm_gate(ver, CPM_MAXC, why, wn)) { cs_smu_unlock(); *state = COS_NOT_YET; return -1; }   /* an unknown layout costs no SMU transfer */
    t0 = boot_s();
    if (cpm_read_table_aged(dir, t, CPW_PM_FLOATS, &n, &eacces, why, wn, &age)) { cs_smu_unlock(); *state = COS_FAILED; return -1; }
    t1 = boot_s();
    cs_smu_unlock();
    *lo = t0 - age;
    *hi = t1 - age;
    if (age <= 0) pm_log();   /* a real read by this call */
    /* the limits are package fields: the core count only picks the table's per-core lists, which are not used here (A's write gate
       already holds the session to an 8-core one-CCD Raphael) */
    if (cpm_decode(ver, t, n, CPM_MAXC, &vals, why, wn)) { *state = COS_FAILED; return -1; }
    for (i = 0; i < CS_LIM_N; i++) {
        double x = 0;
        v[i] = cpm_get(&vals, cpw_ids[i], &x) == CPM_OK ? x : -1;   /* out of range / not mapped / not read: never a value */
    }
    return 1;
}

static int agree(const double *a, const double *b)
{
    int i;
    for (i = 0; i < CS_LIM_N; i++) {
        double d = a[i] - b[i];
        if ((a[i] < 0) != (b[i] < 0)) return 0;
        if (a[i] >= 0 && (d > 0.5 || d < -0.5)) return 0;
    }
    return 1;
}

int cpw_pm_limits(const char *root, cpw_limits *out)
{
    char dir[PATH_MAX];
    double a[CS_LIM_N], b[CS_LIM_N], after;
    float *t;
    int reads = 0, have_a = 0, i, st = COS_FAILED;
    memset(out, 0, sizeof *out);
    out->state = COS_FAILED;
    out->tjmax = out->fmax_mhz = out->scalar_x10 = -1;   /* no fused Tjmax / Fmax / scalar field is mapped (IR-16): R-10 */
    for (i = 0; i < CS_LIM_N; i++) out->v[i] = -1;
    if (!root) { snprintf(out->why, sizeof out->why, "no root folder"); return -1; }
    snprintf(dir, sizeof dir, "%s/sys/kernel/ryzen_smu_drv", root);
    if (!(t = malloc(CPW_PM_FLOATS * sizeof *t))) { snprintf(out->why, sizeof out->why, "out of memory"); return -1; }
    after = boot_s();   /* the first table counts only when it was read from the SMU after this call began (after a write before it) */
    while (reads < CS_TRIES + 1) {
        long long t0 = mono_ms();
        double lo = 0, hi = 0;
        int r;
        for (;;) {   /* until a table read after `after` (the limiter's copy of an older one is never counted), at most CPW_PM_READ_WAIT_MS */
            long left, ms;
            double w;
            r = one_read(dir, t, b, &lo, &hi, &st, out->why, sizeof out->why);
            if (cpw_progress) cpw_progress();
            if (r < 0 || lo >= after) break;
            left = CPW_PM_READ_WAIT_MS - (long)(mono_ms() - t0);
            if (left <= 0) {
                snprintf(out->why, sizeof out->why, "the PM table could not be read fresh within %d ms (its once-a-second limiter kept handing out an older table)", CPW_PM_READ_WAIT_MS);
                out->state = COS_FAILED;
                goto done;
            }
            w = cpm_read_wait_s(dir);
            ms = w > 0 ? (long)(w * 1000) + 2 : 20;
            nap_ms(ms < left ? ms : left);
            if (cpw_progress) cpw_progress();
        }
        if (r < 0) { out->state = st; goto done; }
        reads++;
        if (have_a && agree(a, b)) {
            memcpy(out->v, b, sizeof out->v);
            out->state = COS_OK;
            out->why[0] = 0;
            goto done;
        }
        memcpy(a, b, sizeof a);
        have_a = 1;
        after = hi;   /* the next read must be ANOTHER table: read from the SMU after the latest moment this one can have been read */
    }
    snprintf(out->why, sizeof out->why, "the PM table's limits did not read the same twice in a row (%d reads)", reads);
    out->state = COS_FAILED;
done:
    free(t);
    return out->state == COS_OK ? 0 : -1;
}
