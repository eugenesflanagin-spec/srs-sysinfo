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
    printf(fails ? "gui_hooks_unit: %d FAILED\n" : "gui_hooks_unit: all passed\n", fails);
    return fails != 0;
}
