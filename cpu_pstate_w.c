/* cpu_pstate_w.c - the three writers of the kernel's power files: the global boost switch, EPP on every policy, one core's
 * highest clock on both its threads' policies (see cpu_pstate.h for the rules).
 *
 * LINKED INTO srs-burnerd AND ITS TEST BUILDS ONLY (M14). It is not in SECS: srs-gui and sysreport-search carry no cpufreq
 * writer, and tests/never-list-test.sh fails if one ever does.
 *
 * Every file is opened with openat() relative to the root folder (as the GPU writer does), so the made-up sysfs of the
 * tests sees every path; the folders are walked one component at a time with O_NOFOLLOW (no link is followed anywhere
 * below the root) and the file itself is opened with O_NOFOLLOW too. Each writer: read the whole state, refuse before any write what cannot work (an EPP word the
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

#define PSW_SETTLE_TRIES 10   /* research B.3: the kernel applies a boost-on AND every scaling_max_freq write later, from a work queue */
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
    case ELOOP: return "ELOOP: a link where a file was expected";
    case ENOTDIR: return "ENOTDIR: a link where a folder was expected";
    default: return "an error";
    }
}

static void sleep_ms(int ms) { struct timespec t = { 0, (long)ms * 1000000L }; nanosleep(&t, NULL); }

/* walk "a/b/c" below dfd one component at a time, no link followed; returns an O_PATH fd of the last folder, or -1 */
static int open_chain(int dfd, const char *path)
{
    char buf[200], *c, *sv = NULL;
    int cur = -1, nx;
    snprintf(buf, sizeof buf, "%s", path);
    for (c = strtok_r(buf, "/", &sv); c; c = strtok_r(NULL, "/", &sv)) {
        nx = openat(cur < 0 ? dfd : cur, c, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (cur >= 0) close(cur);
        if (nx < 0) return -1;
        cur = nx;
    }
    return cur;
}

/* write text + newline to FILE in the folder dfd, in one write(); 0 = accepted, else the errno */
static int put_at(int dfd, const char *file, const char *text)
{
    char line[80];
    int fd, e = 0, l;
    ssize_t w;
    l = snprintf(line, sizeof line, "%s\n", text);
    if ((fd = openat(dfd, file, O_WRONLY | O_CLOEXEC | O_NOCTTY | O_NOFOLLOW)) < 0) return errno ? errno : EIO;
    w = write(fd, line, (size_t)l);
    if (w < 0) e = errno ? errno : EIO;
    else if (w != l) e = EIO;   /* a short write: the kernel took part of it */
    if (close(fd) < 0 && !e) e = errno;
    return e;
}

#define CPUFREQ_DIR "sys/devices/system/cpu/cpufreq"

/* a policy's folder (below the root fd) and one file in it; 0 or the errno */
static int put_policy(int rfd, int cpu, const char *file, const char *text)
{
    char dir[120];
    int d, e;
    snprintf(dir, sizeof dir, CPUFREQ_DIR "/policy%d", cpu);
    if ((d = open_chain(rfd, dir)) < 0) return errno ? errno : EIO;
    e = put_at(d, file, text);
    close(d);
    return e;
}
static int put_boost(int rfd, const char *text)
{
    int d = open_chain(rfd, CPUFREQ_DIR), e;
    if (d < 0) return errno ? errno : EIO;
    e = put_at(d, "boost", text);
    close(d);
    return e;
}

static int open_root(const char *root) { return open(root && root[0] ? root : "/", O_PATH | O_DIRECTORY | O_CLOEXEC); }

/* After the writes. werr = the first errno (0 = none), accepted = how many writes the kernel took before it. Decide OK / REFUSED /
 * MISMATCH / IOERR.
 *  - a failure after any accepted write is NEVER a refusal: the kernel applies a max clock later, so "nothing changed" cannot be
 *    known; the state is MISMATCH (a new change: SRS stops; a return: see cpu_pstate.h);
 *  - no error: poll for the expected whole state (the kernel's deferred update, at most PSW_SETTLE_TRIES x PSW_SETTLE_MS);
 *  - relax_up (a boost-on made WITHOUT a record): a core that was shown AT the boost-off ceiling has a request this writer cannot see; it
 *    may come back anywhere from the expected value up to the top, but only after two equal reads. Every other core is compared
 *    exactly. A RETURN has the record: cpw_ps_return_boost compares exactly (relax_up 0). */
static int finish(const char *root, const cpw_ps_state *before, const cpw_ps_state *expect, int werr, int accepted, int relax_up, char *why, size_t n)
{
    cpw_ps_state got, prev, ex;
    char diff[240] = "";
    int i, tries;
    memset(&prev, 0, sizeof prev);
    if (werr) {
        if (cpw_ps_read(root, &got) < 0) { set_why(why, n, "the write failed (%s) and the files could not be read back", errname(werr)); return CPW_PS_IOERR; }
        if (accepted > 0) {
            set_why(why, n, "a write failed (%s) after %d were accepted; part of the change may still be applied: SRS stops here", errname(werr), accepted);
            return CPW_PS_MISMATCH;
        }
        if (cpw_ps_equal(&got, before)) { set_why(why, n, "the kernel refused the write: %s; nothing changed", errname(werr)); return CPW_PS_REFUSED; }
        ex = *expect;
        cpw_ps_same(&got, &ex, diff, sizeof diff);
        set_why(why, n, "the write failed (%s) but the state changed%s%s: SRS stops here", errname(werr), diff[0] ? "; " : "", diff);
        return CPW_PS_MISMATCH;
    }
    for (tries = 0; tries < PSW_SETTLE_TRIES; tries++) {
        int stable;
        if (tries > 0) prev = got;
        if (cpw_ps_read(root, &got) < 0) { set_why(why, n, "the files could not be read back"); return CPW_PS_IOERR; }
        ex = *expect;
        stable = tries > 0 && cpw_ps_equal(&got, &prev);
        if (relax_up)
            for (i = 0; i < got.n && i < ex.n; i++) {
                int hidden = before->max_khz[i] >= before->top_khz[i] - CPW_MAX_TOL_KHZ;   /* only a core the coupling moves: shown at the boost-off ceiling */
                if (hidden && got.max_khz[i] >= expect->max_khz[i] - CPW_MAX_TOL_KHZ && got.max_khz[i] <= got.top_khz[i]) {
                    ex.max_khz[i] = got.max_khz[i];
                    if (got.smin_khz[i] >= ex.smin_khz[i] && got.smin_khz[i] <= got.max_khz[i]) ex.smin_khz[i] = got.smin_khz[i];
                }
            }
        if (cpw_ps_same(&got, &ex, diff, sizeof diff) && (!relax_up || stable)) { if (why && n) why[0] = 0; return CPW_PS_OK; }
        sleep_ms(PSW_SETTLE_MS);
    }
    set_why(why, n, "the files do not read as the kernel should show them: %s", diff);
    return CPW_PS_MISMATCH;
}

/* the writers never go beyond what the service unit grants: policy0 .. policy15 */
static int bound_ok(const cpw_ps_state *b, int core, char *why, size_t n)
{
    int i, j;
    for (i = 0; i < b->n; i++) {
        if (core >= 0 && i != core) continue;
        for (j = 0; j < b->ncpu[i]; j++)
            if (b->cpu[i][j] < 0 || b->cpu[i][j] > CPW_MAX_POLICY) {
                set_why(why, n, "cpu%d is beyond policy%d, the last file the service may write: SRS does not change this PC's CPU settings", b->cpu[i][j], CPW_MAX_POLICY);
                return 0;
            }
    }
    return 1;
}

/* the precondition of a NEW change: usable PC, every core's threads agreeing */
static int new_ok(const cpw_ps_state *b, char *why, size_t n)
{
    if (!b->usable) { set_why(why, n, "%s", b->why[0] ? b->why : "the CPU's power files could not be read"); return 0; }
    if (!b->ok) { set_why(why, n, "%s", b->why); return 0; }
    return 1;
}

/* the current state, with the record's requested clocks (start's req_max_khz, else its shown max) filled in, so the expect rule and the
   read-back are exact; 0 = fits, else the sentence for a record that does not fit this PC */
static int with_record(cpw_ps_state *cur, const cpw_ps_state *start, char *why, size_t n)
{
    int i;
    if (!start || start->n != cur->n) { set_why(why, n, "the start record does not fit this PC (%d cores in it, %d now)", start ? start->n : 0, cur->n); return -1; }
    for (i = 0; i < cur->n; i++) {
        cur->req_max_khz[i] = start->req_max_khz[i] > 0 ? start->req_max_khz[i] : start->max_khz[i];
        cur->req_min_khz[i] = start->req_min_khz[i] > 0 ? start->req_min_khz[i] : start->smin_khz[i];
    }
    return 0;
}

/* start = NULL: a NEW change (checks, relaxed boost-on); else a RETURN of the record's boost */
static int do_boost(const char *root, int on, const cpw_ps_state *start, char *why, size_t n)
{
    cpw_ps_state before, ex;
    int rfd, e;
    if (why && n) why[0] = 0;
    if (cpw_ps_read(root, &before) < 0) { set_why(why, n, "the CPU's power files could not be read"); return start ? CPW_PS_IOERR : CPW_PS_REFUSED; }
    if (!start) {
        if (!new_ok(&before, why, n)) return CPW_PS_REFUSED;
        if (before.boost < 0) { set_why(why, n, "this PC has no boost switch (cpufreq/boost)"); return CPW_PS_REFUSED; }
    } else {
        if (start->boost < 0) { set_why(why, n, "the start record has no boost switch: nothing to put back"); return CPW_PS_REFUSED; }
        if (with_record(&before, start, why, n)) return CPW_PS_IOERR;
        on = start->boost;
    }
    cpw_ps_expect(&before, CPW_W_BOOST, on, NULL, 0, 0, &ex);
    if ((rfd = open_root(root)) < 0) { set_why(why, n, "the root folder could not be opened"); return CPW_PS_IOERR; }
    e = put_boost(rfd, on ? "1" : "0");
    close(rfd);
    return finish(root, &before, &ex, e, 0, (on && !start) ? 1 : 0, why, n);
}

/* word = a NEW change's word; start != NULL = a RETURN: each thread's own start word */
static int do_epp(const char *root, const char *word, const cpw_ps_state *start, char *why, size_t n)
{
    cpw_ps_state before, ex;
    int rfd, e = 0, i, j, accepted = 0, concrete = 0;
    char tok[CPW_EPP_MAX + 2];
    static const char *const w4[] = { "performance", "balance_performance", "balance_power", "power", NULL };
    if (why && n) why[0] = 0;
    if (!start && !cpw_ps_epp_word_ok(word)) { set_why(why, n, "'%s' is not an EPP word (lower-case letters and _ only)", word ? word : ""); return CPW_PS_REFUSED; }
    if (cpw_ps_read(root, &before) < 0) { set_why(why, n, "the CPU's power files could not be read"); return start ? CPW_PS_IOERR : CPW_PS_REFUSED; }
    if (!bound_ok(&before, -1, why, n)) return CPW_PS_REFUSED;
    if (!start) {
        if (!new_ok(&before, why, n)) return CPW_PS_REFUSED;
        /* owner Q-D1: no governor switch; EPP stays unavailable on such a PC. Checked BEFORE any write. A PC where ANY policy's start
           EPP is not a word SRS can put back (default, dynamic(profile:x), a number, no file) is locked for good: SRS never changes what
           it cannot restore. Only the performance governor's lock lets "performance" through (every policy reads a concrete word then). */
        if (before.epp_locked && !(before.epp_lock_gov && !strcmp(word, "performance"))) { set_why(why, n, "%s", before.epp_why); return CPW_PS_REFUSED; }
        for (i = 0; w4[i]; i++) if (!strcmp(word, w4[i])) concrete = 1;
        if (!concrete) { set_why(why, n, "'%s' is not an EPP setting SRS uses (performance, balance_performance, balance_power, power)", word); return CPW_PS_REFUSED; }
        snprintf(tok, sizeof tok, " %s ", word);
        {   /* in the kernel's own list (energy_performance_available_preferences) */
            char lst[sizeof before.epp_avail + 2];
            snprintf(lst, sizeof lst, " %s ", before.epp_avail);
            if (before.epp_avail[0] && !strstr(lst, tok)) { set_why(why, n, "'%s' is not one of this kernel's EPP settings (%s)", word, before.epp_avail); return CPW_PS_REFUSED; }
        }
        cpw_ps_expect(&before, CPW_W_EPP, 0, word, 0, 0, &ex);
    } else {
        if (start->n != before.n) { set_why(why, n, "the start record does not fit this PC (%d cores in it, %d now)", start->n, before.n); return CPW_PS_IOERR; }
        ex = before;   /* the record's words, per thread */
        memcpy(ex.epp_code, start->epp_code, sizeof ex.epp_code);
        memcpy(ex.epp, start->epp, sizeof ex.epp);
        ex.epp_mixed = start->epp_mixed;
    }
    if ((rfd = open_root(root)) < 0) { set_why(why, n, "the root folder could not be opened"); return CPW_PS_IOERR; }
    for (i = 0; i < before.n && !e; i++)
        for (j = 0; j < before.ncpu[i] && !e; j++) {   /* every policy; the first failure stops, as the kernel's own loops do */
            const char *w = word;
            if (start) { int c = start->epp_code[i][j]; if (c < 0 || c > 3) continue; w = w4[c]; }   /* a word SRS cannot write is never written */
            e = put_policy(rfd, before.cpu[i][j], "energy_performance_preference", w);
            if (!e) accepted++;
        }
    close(rfd);
    return finish(root, &before, &ex, e, accepted, 0, why, n);
}

/* start = NULL: a NEW change of khz (L14 bound); else a RETURN of the record's highest clock of the core (khz ignored) */
static int do_max(const char *root, int core, long khz, const cpw_ps_state *start, char *why, size_t n)
{
    cpw_ps_state before, ex;
    int rfd, e = 0, j, accepted = 0;
    char val[24];
    if (why && n) why[0] = 0;
    if (cpw_ps_read(root, &before) < 0) { set_why(why, n, "the CPU's power files could not be read"); return start ? CPW_PS_IOERR : CPW_PS_REFUSED; }
    if (core < 0 || core >= before.n) { set_why(why, n, "Core %d does not exist", core); return CPW_PS_REFUSED; }
    if (start) {
        if (with_record(&before, start, why, n)) return CPW_PS_IOERR;
        khz = before.req_max_khz[core];   /* the record's value, nothing else */
    }
    if (khz <= 0) { set_why(why, n, "%ld kHz is not a clock", khz); return CPW_PS_REFUSED; }
    if (!bound_ok(&before, core, why, n)) return CPW_PS_REFUSED;
    if (!start) {
        /* L14, enforced here: between the core's lowest clock and the top in effect now; fails closed when either is not known. */
        if (!new_ok(&before, why, n)) return CPW_PS_REFUSED;
        if (!cpw_ps_max_allowed(&before, core, khz, 0, why, n)) return CPW_PS_REFUSED;
    }
    cpw_ps_expect(&before, CPW_W_MAX, 0, NULL, core, khz, &ex);
    if ((rfd = open_root(root)) < 0) { set_why(why, n, "the root folder could not be opened"); return CPW_PS_IOERR; }
    snprintf(val, sizeof val, "%ld", khz);
    for (j = 0; j < before.ncpu[core] && !e; j++) {   /* both SMT siblings' policies */
        e = put_policy(rfd, before.cpu[core][j], "scaling_max_freq", val);
        if (!e) accepted++;
    }
    close(rfd);
    return finish(root, &before, &ex, e, accepted, 0, why, n);
}

int cpw_ps_set_boost(const char *root, int on, char *why, size_t n) { return do_boost(root, on, NULL, why, n); }
int cpw_ps_set_epp(const char *root, const char *word, char *why, size_t n) { return do_epp(root, word, NULL, why, n); }
int cpw_ps_set_max(const char *root, int core, long khz, char *why, size_t n) { return do_max(root, core, khz, NULL, why, n); }
int cpw_ps_return_boost(const char *root, const cpw_ps_state *start, char *why, size_t n) { return start ? do_boost(root, 0, start, why, n) : CPW_PS_IOERR; }
int cpw_ps_return_epp(const char *root, const cpw_ps_state *start, char *why, size_t n) { return start ? do_epp(root, NULL, start, why, n) : CPW_PS_IOERR; }
int cpw_ps_return_max(const char *root, const cpw_ps_state *start, int core, char *why, size_t n) { return start ? do_max(root, core, 0, start, why, n) : CPW_PS_IOERR; }
