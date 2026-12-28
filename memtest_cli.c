/* memtest_cli.c - sysreport-search memtest (SRS 4.0): the Memory Test on the command line.
 *
 * mtest_cli_main(argc, argv, risk, ask) is called by cli.c's thin cmd_memtest (argv[0] = the program, argv[1] = "memtest").
 * It loads the profile, asks the controller (memtest.c) for the refusals and the warnings, asks the load gate, starts the run
 * and follows it: one line per step, the controller's log lines as they come (the first 100 error lines, then counts), the
 * report (mtest_render) printed and saved.
 *
 * Exit codes (C section 5 defines code 3 per command; never cleaner than the verdict):
 *   1 red (errors, a crash, a failed step ...), also after a stop     130 stopped by Ctrl+C / SIGTERM / SIGHUP (and not red)
 *   3 orange (no error found, but less certain)                       0 green
 *   2 not started, or a usage error
 *
 * Records: a record that is DAMAGED or FOREIGN is never resumed and never run over; the plain reason is printed. A damaged
 * one (and a finished or cut-short one) can be removed with --discard-record; a foreign one never (it is another PC's or
 * user's). A cut-short run is reported with the hint to --resume it; a new run does not replace it silently.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "memtest.h"
#include "memtest_profile.h"
#include "memtest_sys.h"
#include "load_gate.h"
#include "run_record.h"
#include "bench.h"
#include "sec.h"

#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>

/* the controller can produce up to 13 warnings (sizing 8 at most, lock limit, battery, DIMM temperature, heavy programs, steps
   not available, profile notes); room for all of them, none is dropped */
#define MT_CLI_MAXW 16
_Static_assert(MT_CLI_MAXW >= 8 + 5, "room for every warning mtest_precheck can give");

static volatile sig_atomic_t g_sig;
static void on_sig(int s) { (void)s; g_sig = 1; }

/* a quit signal the command was started with ignored (nohup's SIGHUP) stays ignored; as cycle and the window */
static void catch_signals(void)
{
    static const int qs[3] = { SIGINT, SIGTERM, SIGHUP };
    int i;
    signal(SIGPIPE, SIG_IGN);
    for (i = 0; i < 3; i++) {
        struct sigaction old;
        if (sigaction(qs[i], NULL, &old) == 0 && old.sa_handler == SIG_IGN) continue;
        signal(qs[i], on_sig);
    }
}

static int usage(const char *msg)
{
    fprintf(stderr, "memtest: %s\n", msg);
    fprintf(stderr, "usage: sysreport-search memtest [--profile quick|light|standard|heavy|extreme|FILE.srsmt|FILE.cfg] [--cycles N]\n"
                    "       [--time-pct P] [--workers N] [--memory-gb G | --per-worker-mb MB] [--headroom-mb MB] [--stop-on-error]\n"
                    "       [--no-lock] [--resume] [--skip-late-wait] [--no-redact] [--yes]\n"
                    "       sysreport-search memtest --list-profiles | --import FILE.cfg --print | --discard-record [--yes]\n");
    return 2;
}

static void help(const char *risk)
{
    puts("usage: sysreport-search memtest [--profile quick|light|standard|heavy|extreme|FILE.srsmt|FILE.cfg] [--cycles N]\n"
         "                               [--time-pct P] [--workers N] [--memory-gb G | --per-worker-mb MB] [--headroom-mb MB]\n"
         "                               [--stop-on-error] [--no-lock] [--resume] [--skip-late-wait] [--no-redact] [--yes]\n"
         "       sysreport-search memtest --list-profiles\n"
         "       sysreport-search memtest --import FILE.cfg --print\n"
         "       sysreport-search memtest --discard-record [--yes]\n"
         "\n"
         "Memory Test: tests the PC's RAM with software test patterns (the default profile is standard).\n"
         "  --profile       a built-in profile, a .srsmt file, a TestMem5 .cfg file, or the name of a .srsmt file in\n"
         "                  ~/.config/srs/memtest/\n"
         "  --cycles N      cycles to run (0 = until Ctrl+C), --time-pct P the time scale in percent, --workers N threads (0 = one per CPU)\n"
         "  --memory-gb G   memory to test in total, or --per-worker-mb MB per worker; --headroom-mb MB left to the desktop\n"
         "  --stop-on-error stop at the first error; --no-lock does not lock the area in RAM; --skip-late-wait skips the wait for late errors\n"
         "  --no-redact     keeps host name, serials, addresses and user name in the saved report (it is redacted by default)\n"
         "  --resume        continues a run that a crash, a restart or a closed SRS cut short (takes no other run option)\n"
         "  --discard-record  removes a damaged, finished or cut-short run record (a cut-short one needs --yes); never a record of another PC or user\n"
         "  --import FILE --print  shows how a TestMem5 file reads in SRS and runs nothing\n"
         "  --yes           answers the warnings and the other-load question with yes (that counts as agreeing to the notice below)\n"
         "Exit codes: 0 green, 1 red (errors found), 3 orange (no error found, but less certain), 130 stopped, 2 not started or usage error.");
    puts(risk);
}

/* ------------------------------------------------------------ small helpers */
static int num_long(const char *v, long lo, long hi, long *out)
{
    char *e;
    long x;
    if (!v || !*v) return -1;
    errno = 0;
    x = strtol(v, &e, 10);
    if (*e || errno || x < lo || x > hi) return -1;
    *out = x;
    return 0;
}

static const char *testing_env(const char *name) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1") ? getenv(name) : NULL; }

static void say(const char *s) { fputs(s, stdout); fflush(stdout); }

static void print_wrapped(FILE *f, const char *lead, const char *s)
{
    size_t col = strlen(lead), i;
    fputs(lead, f);
    for (i = 0; s[i]; ) {
        size_t j = i, w;
        while (s[j] && s[j] != ' ') j++;
        w = j - i;
        if (col + w + 1 > 110 && col > strlen(lead)) { fprintf(f, "\n%*s", (int)strlen(lead), ""); col = strlen(lead); }
        fprintf(f, "%s%.*s", col > strlen(lead) ? " " : "", (int)w, s + i);
        col += w + (col > strlen(lead) ? 1 : 0);
        i = j;
        while (s[i] == ' ') i++;
    }
    fputc('\n', f);
}

/* ------------------------------------------------------------ the profile */
static int load_profile(const char *arg, mtest_profile *p, char *why, size_t n)
{
    char path[640], dir[512];
    if (!mtp_builtin(arg, p)) return 0;
    if (access(arg, F_OK) == 0) return mtp_load(arg, p, why, n);
    if (!strchr(arg, '/') && !mtp_user_dir(dir, sizeof dir, 0)) {   /* a user profile by its file name, with or without .srsmt */
        size_t l = strlen(arg);
        snprintf(path, sizeof path, "%s/%s%s", dir, arg, l > 6 && !strcmp(arg + l - 6, ".srsmt") ? "" : ".srsmt");
        if (access(path, F_OK) == 0) return mtp_load(path, p, why, n);
    }
    snprintf(why, n, "'%s' is not a built-in profile (quick, light, standard, heavy, extreme) and no such file exists.", arg);
    return -1;
}

static int list_profiles(void)
{
    const char *const *ids;
    int n = mtp_builtin_ids(&ids), i;
    char (*paths)[512] = malloc(256 * sizeof *paths);
    printf("Built-in profiles:\n");
    for (i = 0; i < n; i++) {
        mtest_profile p;
        if (mtp_builtin(ids[i], &p)) continue;
        printf("  %-10s %s%s%s\n", ids[i], p.name, p.desc[0] ? " - " : "", p.desc);
        mtp_free(&p);
    }
    if (paths) {
        int k = mtp_user_list(paths, 256);
        printf("Your profiles (~/.config/srs/memtest/):\n");
        if (k <= 0) printf("  none\n");
        for (i = 0; i < k; i++) {
            mtest_profile p;
            char why[200];
            const char *base = strrchr(paths[i], '/');
            base = base ? base + 1 : paths[i];
            if (mtp_load(paths[i], &p, why, sizeof why)) { printf("  %-24s not readable: %s\n", base, why); continue; }
            printf("  %-24s %s%s%s\n", base, p.name, p.desc[0] ? " - " : "", p.desc);
            mtp_free(&p);
        }
        free(paths);
    }
    fflush(stdout);
    return 0;
}

/* --import FILE --print: how the file reads in SRS (spec 6.5); runs nothing. The ISA name and the CPU count do not depend on
   the host in test mode (SRS_TEST_MEMTEST_ISA, the made-up root) */
static int import_print(const char *file)
{
    mtest_profile p;
    char why[300], isa[32];
    static char sheet[65536];
    int cpus[MTEST_MAX_WORKERS], ncpu;
    const char *t = testing_env("SRS_TEST_MEMTEST_ISA");
    if (mtp_load(file, &p, why, sizeof why)) { fprintf(stderr, "memtest: can't read %s: %s\n", file, why); return 2; }
    ncpu = mtest_cpus_allowed(cpus, MTEST_MAX_WORKERS);
    snprintf(isa, sizeof isa, "%s", t && *t ? t : mtest_isa_name(mtest_resolve_isa(0, NULL, 0)));
    mtp_summary(&p, ncpu > 0 ? ncpu : 1, isa, sheet, sizeof sheet);
    fputs(sheet, stdout);
    if (sheet[0] && sheet[strlen(sheet) - 1] != '\n') putchar('\n');
    fflush(stdout);
    mtp_free(&p);
    return 0;
}

/* ------------------------------------------------------------ the record */
static void record_path(char *b, size_t n)
{
    const char *r = rr_state_path(b, n, "memtest-run.json", 0);
    if (!r) snprintf(b, n, "(the memtest-run.json run record)");
}

static int discard_record(int yes)
{
    mtest_status st;
    struct stat sb;
    int crashed = 0, have, fd;
    char path[700];
    record_path(path, sizeof path);
    /* the file itself first: only a regular file of this user is ever classified or removed (a symlink, a directory or another
       user's file in the state folder is not SRS's record to touch) */
    if (lstat(path, &sb) == 0 && (!S_ISREG(sb.st_mode) || sb.st_uid != geteuid())) {
        fprintf(stderr, "memtest: not touched - %s is not a plain file of this user (%s). Remove it yourself if it is not needed.\n", path,
                S_ISLNK(sb.st_mode) ? "a symbolic link" : !S_ISREG(sb.st_mode) ? "not a regular file" : "owned by another user");
        return 2;
    }
    have = mtest_record_get(&st, NULL, &crashed);
    if (!have) { printf("There is no memory test record to remove.\n"); return 0; }
    if (st.rec_kind == MT_REC_FOREIGN) {
        fprintf(stderr, "memtest: not touched - %s\n        It is %s. Remove it yourself only if you know it is not needed.\n", st.status, path);
        return 2;
    }
    if (st.rec_kind == MT_REC_LIVE) {
        fprintf(stderr, "memtest: not removed - a memory test is running in another SRS window or terminal. Stop it there first.\n");
        return 2;
    }
    if (crashed && !yes) {   /* the record of a cut-short run is evidence: it is only removed on a plain yes */
        fprintf(stderr, "memtest: not removed - %s\n        That record says a test was cut short; removing it forgets that. Pass --yes to remove it anyway, "
                        "or \"sysreport-search memtest --resume\" to continue the run.\n", st.status);
        return 2;
    }
    /* a run that starts between the look above and the removal would lose its fresh record: the run lock is held for the removal
       (taken after the record was read, or this process's own hold would read as a live run) */
    if ((fd = rr_lock_take("memtest.lock")) < 0) {
        if (errno == EWOULDBLOCK) fprintf(stderr, "memtest: not removed - a memory test is running (or has just started) in another SRS window or terminal. Stop it there first.\n");
        else fprintf(stderr, "memtest: not removed - the run lock could not be taken (%s).\n", strerror(errno));
        return 2;
    }
    mtest_record_clear();
    close(fd);
    if (access(path, F_OK) == 0) { fprintf(stderr, "memtest: the record could not be removed (%s)\n", path); return 2; }
    printf("The memory test record was removed.\n");
    return 0;
}

/* ------------------------------------------------------------ the boxes at Start */
static void four_boxes(mtest_profile *p, const mtest_opts *o, const mtest_size_out *sz)
{
    char cpu[200];
    double bw = 0, est;
    int cyc = o && o->cycles >= 0 ? o->cycles : p->cycles, tp = o && o->time_pct > 0 ? o->time_pct : p->time_pct;
    int saved = p->time_pct, saved_cyc = p->cycles;
    mtest_cpu_line(cpu, sizeof cpu);
    p->time_pct = tp;   /* only to ask the estimate with the Time % and cycles that will run; put back at once */
    p->cycles = cyc > 0 ? cyc : 1;
    mtest_ref_bw(&bw);
    est = mtest_estimate_s(p, (double)sz->total_mib * 1048576.0, bw);   /* all the cycles (one cycle for "until Ctrl+C") */
    p->time_pct = saved;
    p->cycles = saved_cyc;
    printf("Memory Test\n");
    printf("  Processor   %s\n              %d worker%s\n", cpu[0] ? cpu : "CPU not read", sz->workers, sz->workers == 1 ? "" : "s");
    printf("  Memory      testing %ld MB: %d worker%s x %ld MB; %ld MB left to the desktop\n", sz->total_mib, sz->workers,
           sz->workers == 1 ? "" : "s", sz->per_mib, sz->headroom_mib);
    printf("  Tests       %s (%s), %d step%s in the sequence\n", p->name[0] ? p->name : "(unnamed)", p->source[0] ? p->source : "-", p->nseq,
           p->nseq == 1 ? "" : "s");
    if (cyc > 0) printf("  Run         %d cycle%s at %d %% time", cyc, cyc == 1 ? "" : "s", tp);
    else printf("  Run         until Ctrl+C at %d %% time", tp);
    if (est > 0) {
        double total = est;     /* mtest_estimate_s already counts the cycles (they used to be multiplied in twice) */
        if (total >= 90) printf(", about %.0f min%s", total / 60.0, cyc > 0 ? "" : " per cycle");
        else printf(", about %.0f s%s", total, cyc > 0 ? "" : " per cycle");
        printf(" (an estimate)");
    }
    printf("; %s\n", o && o->no_lock ? "memory not locked (--no-lock)" : p->lock ? "memory locked in RAM" : "memory not locked");
    fflush(stdout);
}

/* ------------------------------------------------------------ following the run */
static void drain_log(int *from)
{
    char lines[16][240];
    int n, total;
    while ((n = mtest_log(lines, *from, 16, &total)) > 0) {
        int i;
        for (i = 0; i < n; i++) puts(lines[i]);
        *from += n;
    }
    fflush(stdout);
}

/* one line for each step of the sequence as it begins (also a step that began and ended between two looks), in order, once per cycle */
static void step_lines(const mtest_status *st, int *printed, int *printed_cycle)
{
    int r;
    if (st->cycle != *printed_cycle) { *printed_cycle = st->cycle; *printed = 0; }
    if (st->phase == 0) return;
    for (r = *printed; r < st->nrows; r++) {
        int t = st->row[r].test;
        if (st->row[r].state == MTR_WAIT && st->phase != 3) break;   /* not begun yet */
        printf("Step %d of %d: %s", r + 1, st->nrows, t >= 0 && t < MT_NTESTS ? mtest_test_name[t] : "(not available)");
        if (st->cycles != 1) printf(", cycle %d%s", st->cycle + 1, st->cycles > 0 ? "" : " (until Ctrl+C)");
        if (st->row[r].state == MTR_SKIP) printf(" - skipped, not available");
        putchar('\n');
        *printed = r + 1;
    }
    fflush(stdout);
}

static void follow(int skip, int *by_signal)
{
    mtest_status st;
    int running, log_from = 0, last_phase = -2, stopped = 0, printed = 0, printed_cycle = -1;
    for (;;) {
        running = mtest_tick(&st);
        if (g_sig && running && !stopped) {
            stopped = 1;
            *by_signal = 1;
            drain_log(&log_from);
            say("Stopping - the engine ends the step it is in; this usually takes 1 to 3 s and at most about 6.5 s.\n");
            mtest_stop();   /* blocks until the engine is gone (never from the handler) */
            running = mtest_tick(&st);
        }
        drain_log(&log_from);
        if (running) step_lines(&st, &printed, &printed_cycle);
        if (running && st.phase == 2 && last_phase != 2) {
            printf("Waiting for late errors, up to %.0f s (--skip-late-wait skips it)\n", ceil(st.late_left_s));
            fflush(stdout);
        }
        if (running) last_phase = st.phase;
        if (!running) break;
        if (skip) mtest_skip_late_wait();
        {
            struct timespec t = { 0, 100 * 1000000L };
            nanosleep(&t, NULL);
        }
    }
    drain_log(&log_from);
}

static int finish(int by_signal)
{
    mtest_status st;
    srs_out o;
    char sentence[600], path[1200];
    int v;
    mtest_tick(&st);
    putchar('\n');
    so_text_init(&o, stdout);
    mtest_render(&o, &st);
    if (o.col) putchar('\n');
    if (mtest_save_report(&st, path, sizeof path) == 0) printf("Report saved to %s\n", path);
    else printf("The report could not be saved (no ~/.cache/srs folder to write in).\n");
    v = mtest_verdict(&st, sentence, sizeof sentence);
    fflush(stdout);
    if (v == MTV_RED) return 1;                       /* a failure is never hidden by a stop */
    if (by_signal) return 130;
    if (v == MTV_GREEN) return 0;
    return 3;                                         /* orange, or no verdict at all: never cleaner than that */
}

/* ------------------------------------------------------------ main */
int mtest_cli_main(int argc, char **argv, const char *risk, int (*ask)(const char *cmd, const char *what))
{
    mtest_opts o;
    mtest_profile p;
    mtest_size_out sz;
    mtest_status rec;
    char why[400], warn[MT_CLI_MAXW][200], gwhy[400], path[700];
    const char *profile = NULL, *import = NULL;
    long v;
    int i, yes = 0, resume = 0, skip = 0, print = 0, discard = 0, list = 0, run_opts = 0, nw, crashed = 0, have, rc, by_signal = 0;
    int gask = 0, mem_gb = 0, per_mb = 0;
    mtest_opts_default(&o);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *val = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--profile") || !strcmp(a, "--cycles") || !strcmp(a, "--time-pct") || !strcmp(a, "--workers") ||
                   !strcmp(a, "--memory-gb") || !strcmp(a, "--per-worker-mb") || !strcmp(a, "--headroom-mb") || !strcmp(a, "--import");
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { help(risk); return 0; }
        if (need && !val) { snprintf(why, sizeof why, "%s needs a value", a); return usage(why); }
        if (!strcmp(a, "--profile")) { profile = val; run_opts++; i++; }
        else if (!strcmp(a, "--cycles")) {
            if (num_long(val, 0, 9999, &v)) return usage("--cycles must be a whole number from 0 (until Ctrl+C) to 9999");
            o.cycles = (int)v; run_opts++; i++;
        } else if (!strcmp(a, "--time-pct")) {
            if (num_long(val, 1, 10000, &v)) return usage("--time-pct must be a whole number from 1 to 10000");
            o.time_pct = (int)v; run_opts++; i++;
        } else if (!strcmp(a, "--workers")) {
            if (num_long(val, 0, MTEST_MAX_WORKERS, &v)) { snprintf(why, sizeof why, "--workers must be a whole number from 0 (one per CPU) to %d", MTEST_MAX_WORKERS); return usage(why); }
            o.workers = (int)v; run_opts++; i++;
        } else if (!strcmp(a, "--memory-gb")) {
            char *e;
            double g = val ? strtod(val, &e) : -1;
            if (!val || *e || !isfinite(g) || g <= 0 || g > 1048576.0) return usage("--memory-gb must be a number above 0");
            o.total_mib = (long)(g * 1024.0 + 0.5);
            if (o.total_mib < 1) o.total_mib = 1;
            mem_gb = 1; run_opts++; i++;
        } else if (!strcmp(a, "--per-worker-mb")) {
            if (num_long(val, 1, 1L << 30, &v)) return usage("--per-worker-mb must be a whole number of MB above 0");
            o.per_worker_mib = v; per_mb = 1; run_opts++; i++;
        } else if (!strcmp(a, "--headroom-mb")) {
            if (num_long(val, 0, 1L << 30, &v)) return usage("--headroom-mb must be a whole number of MB");
            o.headroom_mib = v; run_opts++; i++;
        } else if (!strcmp(a, "--import")) { import = val; i++; }
        else if (!strcmp(a, "--stop-on-error")) { o.stop_on_error = 1; run_opts++; }
        else if (!strcmp(a, "--no-lock")) { o.no_lock = 1; run_opts++; }
        else if (!strcmp(a, "--resume")) resume = 1;
        else if (!strcmp(a, "--skip-late-wait")) skip = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--print")) print = 1;
        else if (!strcmp(a, "--discard-record")) discard = 1;
        else if (!strcmp(a, "--list-profiles")) list = 1;
        else { snprintf(why, sizeof why, "unknown option '%s'", a); return usage(why); }
    }
    if (mem_gb && per_mb) return usage("use either --memory-gb or --per-worker-mb, not both");
    if (list) return run_opts || import || resume || discard ? usage("--list-profiles takes no other option") : list_profiles();
    if (import || print) {
        if (!import || !print) return usage("--import FILE.cfg needs --print (it only shows how the file reads; --profile FILE.cfg runs it)");
        if (run_opts || resume || discard) return usage("--import FILE.cfg --print takes no run option");
        return import_print(import);
    }
    if (discard) return run_opts || resume ? usage("--discard-record takes no run option") : discard_record(yes);
    if (resume && run_opts)
        return usage("--resume continues the run as it was set up; it takes no --profile, --cycles, --time-pct, --workers, --memory-gb, "
                     "--per-worker-mb, --headroom-mb, --stop-on-error or --no-lock");
    o.skip_late = skip;
    if (!mtest_available()) { fprintf(stderr, "memtest: not started - Memory Test needs an x86-64 CPU\n"); return 2; }
    memset(&p, 0, sizeof p);
    memset(&sz, 0, sizeof sz);

    /* the record first: it decides whether a run may start at all */
    memset(&rec, 0, sizeof rec);
    record_path(path, sizeof path);
    have = mtest_record_get(&rec, NULL, &crashed);
    if (have && rec.rec_kind == MT_REC_FOREIGN) {
        fprintf(stderr, "memtest: not started - %s\n        SRS does not touch it. Remove %s yourself if it is not needed.\n", rec.status, path);
        return 2;
    }
    if (have && rec.rec_kind == MT_REC_DAMAGED) {
        fprintf(stderr, "memtest: not started - %s\n        \"sysreport-search memtest --discard-record\" removes it.\n", rec.status);
        return 2;
    }
    if (have && rec.rec_kind == MT_REC_LIVE) {
        fprintf(stderr, "memtest: not started - A memory test is running in another SRS window or terminal. Stop it there first (one run per PC).\n");
        return 2;
    }
    if (!resume && have && crashed) {
        fprintf(stderr, "memtest: not started - %s\n        Continue that run with \"sysreport-search memtest --resume\", or remove its record with "
                        "\"sysreport-search memtest --discard-record --yes\" and start again.\n", rec.status);
        return 2;
    }
    if (resume && !(have && crashed)) {
        fprintf(stderr, "memtest: nothing to resume - there is no interrupted memory test (the last one finished or was stopped).\n");
        return 2;
    }

    /* the refusals and the warnings (the controller's, spec 10.1) */
    nw = 0;
    if (!resume) {
        if (load_profile(profile ? profile : "standard", &p, why, sizeof why)) { fprintf(stderr, "memtest: not started - %s\n", why); return 2; }
        nw = mtest_precheck(&p, &o, &sz, warn, MT_CLI_MAXW, why, sizeof why);
        if (nw < 0) { fprintf(stderr, "memtest: not started - %s\n", why); mtp_free(&p); return 2; }
    } else {   /* a Resume shows the same warnings as a Start (the record's profile and sizes, this machine now); its refusals, the
                  interlock among them, are mtest_resume's own */
        nw = mtest_resume_precheck(warn, MT_CLI_MAXW, why, sizeof why);
        if (nw < 0) { fprintf(stderr, "memtest: not started - %s\n", why); return 2; }
    }

    /* the load gate: refused (R) loads never start; another process's bench.lock is Ask */
    if (lg_blocked(LG_MEMTEST, gwhy, sizeof gwhy)) {
        fprintf(stderr, "memtest: not started - %s\n", gwhy);
        mtp_free(&p);
        return 2;
    }
    gask = lg_ask(LG_MEMTEST, gwhy, sizeof gwhy);

    for (i = 0; i < nw; i++) { fprintf(stderr, "Warning: "); print_wrapped(stderr, "", warn[i]); }
    if (gask) {
        char what[500];
        if (yes) fprintf(stderr, "memtest: warning - %s Starting anyway (--yes).\n", gwhy);
        else {
            snprintf(what, sizeof what, "%s Start anyway?", gwhy);
            if (!ask("memtest", what)) { mtp_free(&p); return 2; }
        }
    }
    if (nw > 0 && !yes && !gask) {   /* one confirmation for all the warnings (the gate question, when asked, covered them) */
        if (!ask("memtest", nw == 1 ? "the warning above needs your OK. The test can still run." : "the warnings above need your OK. The test can still run.")) {
            mtp_free(&p);
            return 2;
        }
    } else if (nw > 0 && yes) fprintf(stderr, "memtest: %d warning%s above - starting anyway (--yes).\n", nw, nw == 1 ? "" : "s");

    /* start (one load at a time across SRS processes: bench.lock, as cycle) */
    catch_signals();
    bench_lock_take("memtest");
    if (resume) {
        printf("%s\nResuming.\n", rec.status);
        if (mtest_resume(why, sizeof why)) {
            fprintf(stderr, "memtest: not started - %s\n", why);
            bench_lock_release();
            return 2;
        }
    } else {
        if (mtest_start(&p, &o, why, sizeof why)) {
            fprintf(stderr, "memtest: not started - %s\n", why);
            bench_lock_release();
            mtp_free(&p);
            return 2;
        }
        four_boxes(&p, &o, &sz);
    }
    fprintf(stderr, "%s\n", risk);
    follow(skip, &by_signal);
    rc = finish(by_signal);
    bench_lock_release();
    mtp_free(&p);
    return rc;
}
