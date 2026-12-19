/* tests/x3d_probe.c - SRS 4.3 stream F: the link probe. Calls the F / G functions that other streams call from code whose
 * tests link only $(T43LIB) (cycler.c, the CPU checks, the benchmarks), and is itself linked from tests/x3d_probe.c and
 * $(T43LIB) alone (no sec_core.c, plat_posix.c or bench.c), so a later task that makes one of them reach so_*, plat_* or
 * bench.c fails here first. Points every reader at a made-up root that does not exist, so nothing real is read.
 * Tasks 26 / 30 / 34 / 37 add their functions. Built and run by: make test-x3d
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "x3d_cache.h"
#include "irq_map.h"
#include "aod.h"

int main(void)
{
    char cwd[PATH_MAX], root[PATH_MAX + 64];
    setenv("SRS_TESTING", "1", 1);
    /* absolute, as the test-root rule wants (a relative root counts as none and would read this PC's /sys) */
    if (!getcwd(cwd, sizeof cwd)) { puts("x3d-t43-probe: no working folder"); return 1; }
    snprintf(root, sizeof root, "%s/tests/x3d_fixtures/no-such-root", cwd);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    setenv("SRS_TEST_PROC_ROOT", "tests/irq_fixtures/no-such-root", 1);

    x3d_info x;
    char mode[16], note[160];
    (void)x3d_read(&x);
    (void)x3d_mode_value(mode, sizeof mode);

    irq_snap *a = calloc(1, sizeof *a), *b = calloc(1, sizeof *b);
    if (!a || !b) { free(a); free(b); puts("x3d-t43-probe: out of memory"); return 1; }
    (void)irq_snap_take(0, a);
    (void)irq_snap_parse("", 0, 1000, b);
    (void)irq_core_note(a, b, 0, note, sizeof note);
    free(a); free(b);

    aod_info d;
    char line[200];
    (void)aod_read(&d);
    aod_line(&d, line, sizeof line);

    puts("x3d-t43-probe ok: x3d_read x3d_mode_value irq_snap_take irq_snap_parse irq_core_note aod_read aod_line link against T43LIB alone");
    return 0;
}
