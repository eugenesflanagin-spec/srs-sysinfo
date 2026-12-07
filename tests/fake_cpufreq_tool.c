/* tests/fake_cpufreq_tool.c - builds chain D's made-up cpufreq tree (tests/fake_hw_d.c fake_cpufreq_build) under a scratch root,
 * for the shell tests of srs-burnerd's CPU session (tests/burnerd-cpu-write-test.sh). Test code only: it writes below ROOT and
 * nowhere else, and refuses a ROOT that is not an absolute path below /tmp or $TMPDIR.
 *
 *   fake-cpufreq ROOT [governor=W] [epp=W|none] [boost=0|1] [mode=W] [driver=W] [req_max=KHZ] [req_min=KHZ] [ncore=N]
 *
 * The defaults are this PC's (fake_cpufreq_defaults: 8 cores, amd-pstate-epp, active, boost 1, nominal 4201 MHz, top 5053 MHz).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "fake_hw_d.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int under_scratch(const char *root)
{
    const char *t = getenv("TMPDIR");
    if (root[0] != '/' || strstr(root, "/../") || strstr(root, "/./")) return 0;
    if (!strncmp(root, "/tmp/", 5)) return 1;
    return t && t[0] == '/' && strlen(t) > 1 && !strncmp(root, t, strlen(t)) && root[strlen(t)] == '/';
}

int main(int argc, char **argv)
{
    fake_cpufreq_cfg c;
    int i;
    if (argc < 2 || !under_scratch(argv[1])) { fprintf(stderr, "usage: fake-cpufreq ROOT (below /tmp or $TMPDIR) [key=value ...]\n"); return 2; }
    fake_cpufreq_defaults(&c);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = strchr(a, '=');
        if (!v) { fprintf(stderr, "fake-cpufreq: %s is not key=value\n", a); return 2; }
        v++;
        if (!strncmp(a, "governor=", 9)) c.governor = v;
        else if (!strncmp(a, "epp=", 4)) c.epp = strcmp(v, "none") ? v : NULL;
        else if (!strncmp(a, "boost=", 6)) c.boost = atoi(v);
        else if (!strncmp(a, "mode=", 5)) c.mode = v;
        else if (!strncmp(a, "driver=", 7)) c.driver = v;
        else if (!strncmp(a, "req_max=", 8)) c.req_max_khz = atol(v);
        else if (!strncmp(a, "req_min=", 8)) c.req_min_khz = atol(v);
        else if (!strncmp(a, "ncore=", 6)) c.ncore = atoi(v);
        else { fprintf(stderr, "fake-cpufreq: unknown key %s\n", a); return 2; }
    }
    if (fake_cpufreq_build(argv[1], &c)) { fprintf(stderr, "fake-cpufreq: could not build the tree under %s\n", argv[1]); return 1; }
    return 0;
}
