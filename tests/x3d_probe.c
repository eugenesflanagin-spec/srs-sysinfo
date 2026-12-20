/* tests/x3d_probe.c - SRS 4.3 stream F: the link probe. Calls the F / G functions that other streams call from code whose
 * tests link only $(T43LIB) (cycler.c, the CPU checks, the benchmarks), and is itself linked from tests/x3d_probe.c and
 * $(T43LIB) alone (no sec_core.c, plat_posix.c or bench.c), so a later task that makes one of them reach so_*, plat_* or
 * bench.c fails here first. Points every reader at a made-up root that does not exist, so nothing real is read.
 * Tasks 26 / 30 / 34 / 37 add their functions (Task 30: x3d_run_*, pse_read, pse_render; Task 34: the eight rc_* of
 * runcond.h - with the test root and no SRS_TEST_THP_DIR, THP is not read either; Task 37: pcie_pm_read, pcie_pm_line,
 * which A's Task 38 calls from sec_os.c). Built and run by: make test-x3d
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sec.h"
#include "x3d_cache.h"
#include "irq_map.h"
#include "aod.h"
#include "pstate_extra.h"
#include "runcond.h"
#include "pcie_pm.h"

static void p_text(srs_out *o, int c, int bold, int mono, const char *s) { (void)o; (void)c; (void)bold; (void)mono; (void)s; }
static void p_tab(srs_out *o) { (void)o; }
static void p_tabs(srs_out *o, const int *px, int n) { (void)o; (void)px; (void)n; }

int main(void)
{
    char cwd[PATH_MAX], root[PATH_MAX + 64], proot[PATH_MAX + 64];
    setenv("SRS_TESTING", "1", 1);
    /* absolute, as the test-root rule wants (a relative root counts as none and would read this PC's /sys) */
    if (!getcwd(cwd, sizeof cwd)) { puts("x3d-t43-probe: no working folder"); return 1; }
    snprintf(root, sizeof root, "%s/tests/x3d_fixtures/no-such-root", cwd);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    snprintf(proot, sizeof proot, "%s/tests/irq_fixtures/no-such-root", cwd);
    setenv("SRS_TEST_PROC_ROOT", proot, 1);      /* absolute too; and with a test root and no stand-in systemctl, none runs */
    unsetenv("SRS_TEST_SYSTEMCTL");

    x3d_info x;
    char mode[16], note[160];
    (void)x3d_read(&x);
    (void)x3d_mode_value(mode, sizeof mode);

    irq_snap *a = calloc(1, sizeof *a), *b = calloc(1, sizeof *b);
    irq_map *m = calloc(1, sizeof *m);
    if (!a || !b || !m) { free(a); free(b); free(m); puts("x3d-t43-probe: out of memory"); return 1; }
    (void)irq_snap_take(0, a);
    (void)irq_snap_parse("", 0, 1000, b);
    (void)irq_core_note(a, b, 0, note, sizeof note);
    (void)irq_core_note_at(a, b, 0, 1, note, sizeof note);
    (void)irq_read(m);
    (void)irq_group(m);
    {   /* irq_render writes through the srs_out callbacks only (no so_*): a do-nothing srs_out */
        srs_out o;
        memset(&o, 0, sizeof o);
        o.text = p_text; o.tab = p_tab; o.par = p_tab; o.tabs = p_tabs;
        irq_render(&o, m, 1);
    }
    free(a); free(b); free(m);

    aod_info d;
    char line[200];
    (void)aod_read(&d);
    aod_line(&d, line, sizeof line);

    {   /* Task 30: "Run on" (C's Task 31 calls these from bench code) and the amd-pstate extras */
        int ccd[4], cpus[8], c = 0;
        char label[4][40], l[40];
        srs_out o;
        pse_info *p = calloc(1, sizeof *p);
        if (!p) { puts("x3d-t43-probe: out of memory"); return 1; }
        (void)x3d_run_choices(&x, ccd, label, 4);
        (void)x3d_run_parse("all", &x, &c);
        (void)x3d_run_cpus(&x, c, cpus, 8);
        x3d_run_label(&x, c, l, sizeof l);
        (void)pse_read(p);
        memset(&o, 0, sizeof o);
        o.text = p_text; o.tab = p_tab; o.par = p_tab; o.tabs = p_tabs;
        pse_render(&o, p);
        free(p);
    }

    {   /* Task 34: the run conditions (C's Task 36 calls them from bench code, D's Task 35 from bench_cmp.c) */
        rc_info rc, rd;
        char t[400], w[300];
        (void)rc_read(&rc, "nvme0n1");
        rc_capture(NULL);
        (void)rc_last(&rc);
        rc_line(&rc, t, sizeof t);
        (void)rc_warning(&rc, w, sizeof w);
        rc_encode(&rc, t, sizeof t);
        (void)rc_decode(t, &rd);
        (void)rc_diff(&rc, &rd, t, sizeof t);
    }

    {   /* Task 37: the PCIe power-saving summary */
        pcie_pm pp;
        char t[400];
        (void)pcie_pm_read(&pp);
        pcie_pm_line(&pp, t, sizeof t);
    }

    puts("x3d-t43-probe ok: x3d_read x3d_mode_value irq_snap_take irq_snap_parse irq_core_note irq_core_note_at irq_read irq_group irq_render aod_read aod_line "
         "x3d_run_choices x3d_run_parse x3d_run_cpus x3d_run_label pse_read pse_render "
         "rc_read rc_capture rc_last rc_line rc_warning rc_encode rc_decode rc_diff pcie_pm_read pcie_pm_line link against T43LIB alone");
    return 0;
}
