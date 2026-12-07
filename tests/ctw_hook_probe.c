/* tests/ctw_hook_probe.c - TEST ONLY (SRS 4.0, chain C, tasks 13 and 14): the one thing chain D will do, in miniature. It defines the weak build
 * hook ctw_install_pages() (cpu_tuning_gui.h), packs one label into the Limits tab through ctw_tab_box(), and is linked into
 * $(DIST)/test/srs-gui-hookprobe only. tests/cpu-tuning-gui-test.sh counts that label: exactly one per window build, also after the
 * window was closed and opened again. The normal srs-gui does not define the hook.
 *
 * Task 14 (IR-15 (a)): with SRS_TEST_PROBE_RO_HIDE=1 (and SRS_TESTING=1) the probe also does what chain D's pages will do when they replace C's
 * read-only rows: it calls ctw_ro_hide(CTW_TAB_LIMITS, 1) and ctw_ro_hide(CTW_TAB_PROFILES, 1) while the window is built, calls it for the
 * Monitor tab (which must answer -1 and change nothing), and 1.5 s later shows both again (ctw_ro_hide(..., 0)). Each answer is printed as
 * "SRS-TEST: probe ctw_ro_hide(Tab, n) = r" on standard error.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "cpu_tuning_gui.h"

#include <stdlib.h>
#include <string.h>

static const char *const tabname[CTW_TAB_N] = { "Monitor", "Per core", "Checks", "Limits", "Curve Optimizer", "Profiles" };

static void call(int tab, int hide)
{
    int r = ctw_ro_hide(tab, hide);
    fprintf(stderr, "SRS-TEST: probe ctw_ro_hide(%s, %d) = %d\n", tabname[tab], hide, r);
}

static gboolean show_again(gpointer d)
{
    (void)d;
    call(CTW_TAB_LIMITS, 0);
    call(CTW_TAB_PROFILES, 0);
    return G_SOURCE_REMOVE;
}

/* SRS_TEST_PROBE_RO_HIDE=early: hide Limits BEFORE the window exists (the choice is remembered and applied when the tab is built) */
__attribute__((constructor)) static void early(void)
{
    const char *t = getenv("SRS_TESTING"), *h = getenv("SRS_TEST_PROBE_RO_HIDE");
    if (t && !strcmp(t, "1") && h && !strcmp(h, "early")) {
        int r = ctw_ro_hide(CTW_TAB_LIMITS, 1);
        fprintf(stderr, "SRS-TEST: probe ctw_ro_hide(Limits, 1) before the window = %d\n", r);
    }
}

void ctw_install_pages(void)
{
    const char *t = getenv("SRS_TESTING"), *h = getenv("SRS_TEST_PROBE_RO_HIDE");
    GtkWidget *box = ctw_tab_box(CTW_TAB_LIMITS);
    if (!box) return;
    gtk_box_pack_start(GTK_BOX(box), gtk_label_new("ctw-hook-probe: installed by ctw_install_pages"), FALSE, FALSE, 0);
    if (t && !strcmp(t, "1") && h && !strcmp(h, "1")) {
        call(CTW_TAB_MONITOR, 1);
        call(CTW_TAB_LIMITS, 1);
        call(CTW_TAB_PROFILES, 1);
        g_timeout_add(1500, show_again, NULL);
    }
}
