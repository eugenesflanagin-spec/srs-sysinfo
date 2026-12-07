/* cpu_pstate_w.c - the three writers of the kernel's power files: the global boost switch, EPP on every policy, one core's
 * highest clock on both its threads' policies (see cpu_pstate.h for the rules).
 *
 * LINKED INTO srs-burnerd AND ITS TEST BUILDS ONLY (M14). It is not in SECS: srs-gui and sysreport-search carry no cpufreq
 * writer, and tests/never-list-test.sh fails if one ever does.
 *
 * Every file is opened with openat() relative to the root folder (as the GPU writer does), so the made-up sysfs of the
 * tests sees every path. Each writer: read the whole state, refuse before any write what cannot work (an EPP word the
 * kernel will not take, the performance governor), write, then read back and compare with cpw_ps_expect's whole state. An
 * errno from the kernel while the files still read the old values is a REFUSAL with the kernel's reason; a changed state
 * after a failed write, or a value that reads differently from the rules, is a MISMATCH (the caller stops).
 * "Warn, don't refuse": the sentences here are the service's answers; the UI shows them as they are.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_pstate.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define PSW_SETTLE_TRIES 10   /* research B.3: the kernel applies a boost-on later, from a work queue */
#define PSW_SETTLE_MS 10

static void set_why(char *why, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void set_why(char *why, size_t n, const char *fmt, ...)
{
    va_list ap;
    if (!why || !n) return;
    va_start(ap, fmt);
    vsnprintf(why, n, fmt, ap);
    va_end(ap);
}

static const char *errname(int e)
{
    switch (e) {
    case EIO: return "EIO: input/output error";
    case EINVAL: return "EINVAL: the kernel does not accept this value";
    case EBUSY: return "EBUSY: the kernel says it is busy (EPP cannot be set under the performance governor)";
    case EACCES: return "EACCES: permission denied";
    case EPERM: return "EPERM: not permitted";
    case ENOENT: return "ENOENT: no such file";
    case EROFS: return "EROFS: read-only";
    default: return "an error";
    }
}

static void sleep_ms(int ms) { struct timespec t = { 0, (long)ms * 1000000L }; nanosleep(&t, NULL); }

/* openat(root, rel) for writing; writes text + newline in one write(); 0 = ok, else the errno */
static int put_file(int rfd, const char *rel, const char *text)
{
    char line[80];
    int fd, e = 0, l;
    ssize_t w;
    l = snprintf(line, sizeof line, "%s\n", text);
    if ((fd = openat(rfd, rel, O_WRONLY | O_CLOEXEC | O_NOCTTY | O_NOFOLLOW)) < 0) return errno ? errno : EIO;
    w = write(fd, line, (size_t)l);
    if (w != l) e = errno ? errno : EIO;
    if (close(fd) < 0 && !e) e = errno;
    return e;
}

static int open_root(const char *root) { return open(root && root[0] ? root : "/", O_PATH | O_DIRECTORY | O_CLOEXEC); }

/* After the writes: werr = the first errno (0 = none). Decide OK / REFUSED / MISMATCH / IOERR. relax_up = a boost-on: a
 * highest clock may be anywhere from the expected value up to the top (the kernel returns the REQUEST, which this writer
 * cannot know, so it accepts a higher value up to the top; the return, which knows its record, checks exactly). */
static int finish(const char *root, const cpw_ps_state *before, const cpw_ps_state *expect, int werr, int relax_up, char *why, size_t n)
{
    cpw_ps_state got, prev, ex = *expect;
    char diff[240] = "";
    int i, tries;
    if (werr) {
        if (cpw_ps_read(root, &got) < 0) { set_why(why, n, "the write failed (%s) and the files could not be read back", errname(werr)); return CPW_PS_IOERR; }
        if (cpw_ps_equal(&got, before)) { set_why(why, n, "the kernel refused the write: %s; nothing changed", errname(werr)); return CPW_PS_REFUSED; }
        cpw_ps_same(&got, &ex, diff, sizeof diff);
        set_why(why, n, "the write failed (%s) but the state changed%s%s: SRS stops here", errname(werr), diff[0] ? "; " : "", diff);
        return CPW_PS_MISMATCH;
    }
    for (tries = 0; tries < PSW_SETTLE_TRIES; tries++) {
        if (tries > 0) prev = got;
        if (cpw_ps_read(root, &got) < 0) { set_why(why, n, "the files could not be read back"); return CPW_PS_IOERR; }
        if (relax_up)
            for (i = 0; i < got.n && i < ex.n; i++)
                if (got.max_khz[i] >= expect->max_khz[i] - CPW_MAX_TOL_KHZ && got.max_khz[i] <= got.top_khz[i]) {
                    ex.max_khz[i] = got.max_khz[i];
                    ex.smin_khz[i] = got.smin_khz[i];
                }
        /* a boost-on is accepted only once two reads in a row agree: the kernel's deferred update may not have run yet */
        if (cpw_ps_same(&got, &ex, diff, sizeof diff) && (!relax_up || (tries > 0 && cpw_ps_equal(&got, &prev)))) { if (why && n) why[0] = 0; return CPW_PS_OK; }
        /* not as expected: the kernel may still be applying it. Two equal reads in a row = it has settled. */
        if (tries > 0 && cpw_ps_equal(&got, &prev)) break;   /* (for relax_up that already failed the match above) */
        sleep_ms(PSW_SETTLE_MS);
    }
    set_why(why, n, "the files do not read as the kernel should show them: %s", diff);
    return CPW_PS_MISMATCH;
}

int cpw_ps_set_boost(const char *root, int on, char *why, size_t n)
{
    cpw_ps_state before, ex;
    int rfd, e;
    if (why && n) why[0] = 0;
    if (cpw_ps_read(root, &before) < 0 || !before.ok) { set_why(why, n, "%s", before.why[0] ? before.why : "the CPU's power files could not be read"); return CPW_PS_REFUSED; }
    if (before.boost < 0) { set_why(why, n, "this PC has no boost switch (cpufreq/boost)"); return CPW_PS_REFUSED; }
    cpw_ps_expect(&before, CPW_W_BOOST, on, NULL, 0, 0, &ex);
    if ((rfd = open_root(root)) < 0) { set_why(why, n, "the root folder could not be opened"); return CPW_PS_IOERR; }
    e = put_file(rfd, "sys/devices/system/cpu/cpufreq/boost", on ? "1" : "0");
    close(rfd);
    return finish(root, &before, &ex, e, on ? 1 : 0, why, n);
}

int cpw_ps_set_epp(const char *root, const char *word, char *why, size_t n)
{
    cpw_ps_state before, ex;
    ct_core cores[CT_MAX_CORES];
    int nc, rfd, e = 0, i, j;
    char tok[CPW_EPP_MAX + 2], rel[160];
    if (why && n) why[0] = 0;
    if (!cpw_ps_epp_word_ok(word)) { set_why(why, n, "'%s' is not an EPP word (lower-case letters and _ only)", word ? word : ""); return CPW_PS_REFUSED; }
    if (cpw_ps_read(root, &before) < 0 || !before.ok) { set_why(why, n, "%s", before.why[0] ? before.why : "the CPU's power files could not be read"); return CPW_PS_REFUSED; }
    /* owner Q-D1: no governor switch; EPP stays unavailable on such a PC. Checked BEFORE any write. */
    if (before.epp_locked && (!before.epp[0] || strcmp(word, "performance"))) { set_why(why, n, "%s", before.epp_why); return CPW_PS_REFUSED; }
    snprintf(tok, sizeof tok, " %s ", word);
    {   /* in the kernel's own list (energy_performance_available_preferences) */
        char lst[sizeof before.epp_avail + 2];
        snprintf(lst, sizeof lst, " %s ", before.epp_avail);
        if (before.epp_avail[0] && !strstr(lst, tok)) { set_why(why, n, "'%s' is not one of this kernel's EPP settings (%s)", word, before.epp_avail); return CPW_PS_REFUSED; }
    }
    cpw_ps_expect(&before, CPW_W_EPP, 0, word, 0, 0, &ex);
    if ((nc = ct_cores_at(root && root[0] ? root : "", cores, CT_MAX_CORES)) <= 0) { set_why(why, n, "the CPU list could not be read"); return CPW_PS_IOERR; }
    if ((rfd = open_root(root)) < 0) { set_why(why, n, "the root folder could not be opened"); return CPW_PS_IOERR; }
    for (i = 0; i < nc && !e; i++)
        for (j = 0; j < cores[i].ncpu && !e; j++) {   /* every policy; the first failure stops, as the kernel's own loops do */
            snprintf(rel, sizeof rel, "sys/devices/system/cpu/cpufreq/policy%d/energy_performance_preference", cores[i].cpu[j]);
            e = put_file(rfd, rel, word);
        }
    close(rfd);
    return finish(root, &before, &ex, e, 0, why, n);
}

int cpw_ps_set_max(const char *root, int core, long khz, char *why, size_t n)
{
    cpw_ps_state before, ex;
    ct_core cores[CT_MAX_CORES];
    int nc, rfd, e = 0, j;
    char rel[160], val[24];
    if (why && n) why[0] = 0;
    if (cpw_ps_read(root, &before) < 0 || !before.ok) { set_why(why, n, "%s", before.why[0] ? before.why : "the CPU's power files could not be read"); return CPW_PS_REFUSED; }
    if (core < 0 || core >= before.n) { set_why(why, n, "Core %d does not exist", core); return CPW_PS_REFUSED; }
    if (khz <= 0) { set_why(why, n, "%ld kHz is not a clock", khz); return CPW_PS_REFUSED; }
    cpw_ps_expect(&before, CPW_W_MAX, 0, NULL, core, khz, &ex);
    if ((nc = ct_cores_at(root && root[0] ? root : "", cores, CT_MAX_CORES)) <= core) { set_why(why, n, "the CPU list could not be read"); return CPW_PS_IOERR; }
    if ((rfd = open_root(root)) < 0) { set_why(why, n, "the root folder could not be opened"); return CPW_PS_IOERR; }
    snprintf(val, sizeof val, "%ld", khz);
    for (j = 0; j < cores[core].ncpu && !e; j++) {   /* both SMT siblings' policies */
        snprintf(rel, sizeof rel, "sys/devices/system/cpu/cpufreq/policy%d/scaling_max_freq", cores[core].cpu[j]);
        e = put_file(rfd, rel, val);
    }
    close(rfd);
    return finish(root, &before, &ex, e, 0, why, n);
}
