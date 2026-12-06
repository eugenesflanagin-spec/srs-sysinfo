/* tests/load_gate_harness.c - load_gate.c (the one cross-chain load gate, 4.0) for tests/load-gate-test.sh.
 *
 *   load-gate-harness hold NAME READY     take the run lock NAME (rr_lock_take) in this process, make the file READY, then
 *                                         wait until killed: a run of another process holding its lock
 *   load-gate-harness matrix [NAME]       (NAME: first take that run lock in THIS process, as another page of the same
 *                                         window would) then one line per kind of load, in enum order:
 *                                           KIND <tab> lg_blocked <tab> lg_ask <tab> blocked-why <tab> ask-why
 *
 * Real: load_gate.c, run_record.c (the lock files in $XDG_STATE_HOME/srs) and bench.c's bench_lock_other (bench.lock at
 * $SRS_TEST_BENCH_LOCK). Stand-ins for the probes this test does not own (their own tests cover them): burn_active
 * (LG_FAKE_BURN=1), gpu_busy (LG_FAKE_GPU=1) and gtr_running (LG_FAKE_SEARCH=1).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "load_gate.h"
#include "run_record.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int env_on(const char *name)
{
    const char *v = getenv(name);
    return v && !strcmp(v, "1");
}

int burn_active(void) { return env_on("LG_FAKE_BURN"); }
int gpu_busy(void) { return env_on("LG_FAKE_GPU"); }
int gtr_running(int *pid, char *run, size_t rn)
{
    int on = env_on("LG_FAKE_SEARCH");
    if (pid) *pid = on ? 4242 : 0;
    if (rn) snprintf(run, rn, "%s", on ? "fake-run" : "");
    return on;
}

static const char *const kind_name[] = { "STRESS", "GPU", "BENCH", "BURNER_SEARCH", "CYCLER", "CO_SEARCH", "MEMTEST",
                                         "CPU_CHECK", "CPU_WRITE" };

int main(int argc, char **argv)
{
    int k;
    if (argc == 4 && !strcmp(argv[1], "hold")) {
        int fd = rr_lock_take(argv[2]), r;
        if (fd < 0) { perror("rr_lock_take"); return 3; }
        if ((r = open(argv[3], O_WRONLY | O_CREAT | O_CLOEXEC, 0600)) < 0) { perror("ready file"); return 3; }
        close(r);
        for (;;) pause();
    }
    if ((argc == 2 || argc == 3) && !strcmp(argv[1], "matrix")) {
        int own = -1;
        if (argc == 3 && (own = rr_lock_take(argv[2])) < 0) { perror("rr_lock_take (own)"); return 3; }
        for (k = 0; k < (int)(sizeof kind_name / sizeof kind_name[0]); k++) {
            char bw[400] = "x", aw[400] = "x";
            int b = lg_blocked(k, bw, sizeof bw), a = lg_ask(k, aw, sizeof aw);
            printf("%s\t%d\t%d\t%s\t%s\n", kind_name[k], b, a, bw, aw);
        }
        {   /* a kind that does not exist is never refused nor asked, and its why is empty */
            char bw[40] = "x", aw[40] = "x";
            int b = lg_blocked(99, bw, sizeof bw), a = lg_ask(-1, aw, sizeof aw);
            printf("BADKIND\t%d\t%d\t%s\t%s\n", b, a, bw, aw);
        }
        if (own >= 0) close(own);
        return 0;
    }
    fprintf(stderr, "usage: %s hold NAME READY | matrix [NAME]\n", argv[0]);
    return 2;
}
