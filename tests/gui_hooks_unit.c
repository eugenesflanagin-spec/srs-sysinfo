/* tests/gui_hooks_unit.c - RTM review L60 / L43: the gate of the SRS Burner pages' test scripts (gtd_test_hooks_ok in
 * gpu_tune_gui_dlg.h), without a window: a script runs only with SRS_TESTING=1 and an ABSOLUTE made-up root - the same
 * rule as the card readers' t_root (gpu_tune.c, linked here) - and, for the pages that talk to SRS's GPU service, an
 * absolute socket that is not the real service's. It reads no card file (tests/gui-hooks-test.sh checks that under
 * strace) and never connects to any socket.
 *
 *   gui-hooks-unit SCRATCH-DIR
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "gpu_tune_gui_dlg.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

static int fails;
#define CHECK(c, what) do { if (c) printf("  ok    %s\n", what); else { printf("  FAIL  %s (line %d)\n", what, __LINE__); fails++; } } while (0)

static void set(const char *testing, const char *root, const char *sock)
{
    if (testing) setenv("SRS_TESTING", testing, 1); else unsetenv("SRS_TESTING");
    if (root) setenv("SRS_TEST_SYSFS_ROOT", root, 1); else unsetenv("SRS_TEST_SYSFS_ROOT");
    if (sock) setenv("SRS_BURNERD_SOCKET", sock, 1); else unsetenv("SRS_BURNERD_SOCKET");
}

int main(int argc, char **argv)
{
    char root[300], sock[320], longroot[260];
    if (argc < 2 || argv[1][0] != '/') { fprintf(stderr, "usage: gui-hooks-unit SCRATCH-DIR (absolute)\n"); return 2; }
    snprintf(root, sizeof root, "%s/root", argv[1]);
    snprintf(sock, sizeof sock, "%s/bd.sock", argv[1]);
    memset(longroot, 'r', sizeof longroot - 1);
    longroot[0] = '/';
    longroot[sizeof longroot - 1] = 0;

    set("1", root, sock);
    CHECK(gtd_test_hooks_ok(1) == 1 && gtd_test_hooks_ok(0) == 1, "an absolute made-up root and a test socket: the scripts run");
    set("1", "root", sock);
    CHECK(gtd_test_hooks_ok(1) == 0 && gtd_test_hooks_ok(0) == 0, "L60: a RELATIVE root (the card readers ignore it and would read the real card): no script");
    set("1", "", sock);
    CHECK(gtd_test_hooks_ok(1) == 0 && gtd_test_hooks_ok(0) == 0, "  ... an empty root: no script");
    set("1", longroot, sock);
    CHECK(gtd_test_hooks_ok(1) == 0 && gtd_test_hooks_ok(0) == 0, "  ... a root of 200 characters or more (t_root ignores it): no script");
    set("1", NULL, sock);
    CHECK(gtd_test_hooks_ok(1) == 0 && gtd_test_hooks_ok(0) == 0, "  ... no root: no script");
    set("0", root, sock);
    CHECK(gtd_test_hooks_ok(1) == 0 && gtd_test_hooks_ok(0) == 0, "  ... SRS_TESTING not 1: no script");
    set("1", root, NULL);
    CHECK(gtd_test_hooks_ok(1) == 0 && gtd_test_hooks_ok(0) == 1, "no socket named: no script of a page that talks to the service (the live strip only reads)");
    set("1", root, GTD_RELEASE_SOCKET);
    CHECK(gtd_test_hooks_ok(1) == 0, "L43: the real service's socket (/run/srs-burnerd.sock): no script");
    set("1", root, "/run/../run/srs-burnerd.sock");
    CHECK(gtd_test_hooks_ok(1) == 0 || access(GTD_RELEASE_SOCKET, F_OK), "  ... the same path written another way (when it exists here): no script");
    set("1", root, "bd.sock");
    CHECK(gtd_test_hooks_ok(1) == 0, "  ... a relative socket: no script");
    {   /* 3.0 RTM final fixes (F2 L1, review L42): gtune_fan_read looks at the card's sleep state again before it opens the fan
           files - a snapshot that says "awake" (an old page refresh) of a card that is asleep now: nothing is read. A made-up
           card under SCRATCH-DIR/root only (its fan_curve file exists, so a read would show as curve_state 1) */
        static gtune_status st;
        gtune_fan f;
        char d[700], p[800];
        FILE *o;
        snprintf(d, sizeof d, "%s/sys/class/drm/card0/device", root);
        snprintf(p, sizeof p, "mkdir -p '%s/power' '%s/gpu_od/fan_ctrl' '%s/proc'", d, d, root);
        if (system(p)) { printf("  FAIL  the made-up card could not be made\n"); fails++; }
        snprintf(p, sizeof p, "%s/gpu_od/fan_ctrl/fan_curve", d);
        if ((o = fopen(p, "w"))) { fputs("OD_FAN_CURVE:\n0: 40C 30%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n", o); fclose(o); }
        snprintf(p, sizeof p, "%s/power/runtime_status", d);
        set("1", root, sock);
        st.ngpu = 1;
        snprintf(st.gpu[0].card, sizeof st.gpu[0].card, "card0");
        st.gpu[0].asleep = 0;   /* the stale snapshot */
        if ((o = fopen(p, "w"))) { fputs("active\n", o); fclose(o); }
        CHECK(gtune_fan_read(&st, 0, &f) == 0 && !f.asleep && f.curve_state == 1, "L42 positive control: an awake card's fan curve is read");
        if ((o = fopen(p, "w"))) { fputs("suspended\n", o); fclose(o); }
        CHECK(gtune_fan_read(&st, 0, &f) == 0 && f.asleep == 1 && f.curve_state == 0, "L42: the snapshot says awake, the card is asleep now: its fan files are not read (not woken)");
    }
    {   /* owner F1, Limits and LACT...: the argv of each limit change (never a shell) and what a call did, in plain words */
        const char *av[8];
        char spec[48], res[400];
        const char *pk = "/usr/bin/pkexec", *bd = "/usr/lib/srs/srs-burnerd";
        int n;
        n = gtune_limit_argv(pk, bd, BP_LIM_FLOOR, -130, 1, spec, sizeof spec, av, 8);
        CHECK(n == 5 && !strcmp(av[0], pk) && !strcmp(av[1], bd) && !strcmp(av[2], "--set-limit") && !strcmp(av[3], "voltage-floor=-130") &&
              !strcmp(av[4], "--i-accept-the-risk") && !av[5], "F1: floor -130 mV (past -110), typed words given: pkexec srs-burnerd --set-limit voltage-floor=-130 --i-accept-the-risk");
        CHECK(gtune_limit_argv(pk, bd, BP_LIM_FLOOR, -130, 0, spec, sizeof spec, av, 8) == -2, "F1: ... without the typed words: nothing to send (-2)");
        CHECK(gtune_limit_argv(pk, bd, BP_LIM_CEILING, 1200, 0, spec, sizeof spec, av, 8) == -2, "F1: ceiling +1200 MHz without the typed words: nothing to send");
        CHECK(gtune_limit_argv(pk, bd, BP_LIM_LACT, 1, 0, spec, sizeof spec, av, 8) == -2, "F1: Test anyway allowed without the typed words: nothing to send");
        n = gtune_limit_argv(pk, bd, BP_LIM_LACT, 1, 1, spec, sizeof spec, av, 8);
        CHECK(n == 5 && !strcmp(av[3], "allow-lact-override=1") && !strcmp(av[4], "--i-accept-the-risk"), "F1: Test anyway allowed, typed: allow-lact-override=1 --i-accept-the-risk");
        n = gtune_limit_argv(pk, bd, BP_LIM_CEILING, 800, 0, spec, sizeof spec, av, 8);
        CHECK(n == 4 && !strcmp(av[3], "sclk-ceiling=800") && !av[4], "F1: ceiling +800 MHz (stricter): no typed words needed, no --i-accept-the-risk");
        n = gtune_limit_argv(pk, bd, BP_LIM_CEILING, 800, 1, spec, sizeof spec, av, 8);
        CHECK(n == 4 && !av[4], "F1: ... a stricter value never gets --i-accept-the-risk, even with the words");
        n = gtune_limit_argv(pk, bd, BP_LIM_FLOOR, -110, 0, spec, sizeof spec, av, 8);
        CHECK(n == 4 && !strcmp(av[3], "voltage-floor=default"), "F1: the default floor (-110 mV) is sent as voltage-floor=default");
        n = gtune_limit_argv(pk, bd, BP_LIM_LACT, 0, 0, spec, sizeof spec, av, 8);
        CHECK(n == 4 && !strcmp(av[3], "allow-lact-override=default"), "F1: Test anyway off is allow-lact-override=default");
        n = gtune_limit_argv(NULL, bd, BP_LIM_FLOOR, -80, 0, spec, sizeof spec, av, 8);
        CHECK(n == 3 && !strcmp(av[0], bd) && !strcmp(av[2], "voltage-floor=-80"), "F1: the window runs as root: srs-burnerd itself, the same words without pkexec");
        CHECK(gtune_limit_argv(pk, bd, BP_LIM_FLOOR, -501, 1, spec, sizeof spec, av, 8) == -1 && gtune_limit_argv(pk, bd, BP_LIM_FLOOR, 5, 1, spec, sizeof spec, av, 8) == -1 &&
              gtune_limit_argv(pk, bd, BP_LIM_CEILING, 5001, 1, spec, sizeof spec, av, 8) == -1 && gtune_limit_argv(pk, bd, BP_LIM_LACT, 2, 1, spec, sizeof spec, av, 8) == -1,
              "F1: values outside srs-burnerd's bounds (-501 / +5 mV, 5001 MHz, override 2): refused");
        CHECK(gtune_limit_argv(pk, "srs-burnerd", BP_LIM_FLOOR, -80, 0, spec, sizeof spec, av, 8) == -1 && gtune_limit_argv("pkexec", bd, BP_LIM_FLOOR, -80, 0, spec, sizeof spec, av, 8) == -1,
              "F1: a program or pkexec that is not an absolute path: refused");
        CHECK(gtune_limit_result(127, 1, "", "Error executing command as another user: Not authorized", res, sizeof res) == 1 &&
              !strcmp(res, "not changed: the administrator password was not given"), "F1: pkexec 127 (prompt dismissed): \"not changed: the administrator password was not given\"");
        CHECK(gtune_limit_result(126, 1, "", "", res, sizeof res) == 1 && !strcmp(res, "not changed: the administrator password was not given"), "F1: pkexec 126: the same");
        CHECK(gtune_limit_result(127, 0, "", "x", res, sizeof res) == 1 && strstr(res, "srs-burnerd ended with 127"), "F1: 127 without pkexec (as root) is srs-burnerd's own exit");
        CHECK(gtune_limit_result(0, 1, "MOVE THE UNDERVOLT FLOOR...\nsrs-burnerd's limits: voltage-floor -130 mV.\n", "", res, sizeof res) == 0 &&
              !strcmp(res, "changed: srs-burnerd's limits: voltage-floor -130 mV."), "F1: success: srs-burnerd's own last line");
        CHECK(gtune_limit_result(1, 1, "", "srs-burnerd: not changed. To confirm, run it again with --i-accept-the-risk\n", res, sizeof res) == 1 &&
              strstr(res, "not changed (srs-burnerd ended with 1): srs-burnerd: not changed."), "F1: a refusal: srs-burnerd's words");
    }
    printf(fails ? "gui_hooks_unit: %d FAILED\n" : "gui_hooks_unit: all passed\n", fails);
    return fails != 0;
}
