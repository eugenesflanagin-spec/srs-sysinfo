/* tests/ctw_hook_probe.c - TEST ONLY (SRS 4.0, chain C, task 13): the one thing chain D will do, in miniature. It defines the weak build
 * hook ctw_install_pages() (cpu_tuning_gui.h), packs one label into the Limits tab through ctw_tab_box(), and is linked into
 * $(DIST)/test/srs-gui-hookprobe only. tests/cpu-tuning-gui-test.sh counts that label: exactly one per window build, also after the
 * window was closed and opened again. The normal srs-gui does not define the hook.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "cpu_tuning_gui.h"

void ctw_install_pages(void)
{
    GtkWidget *box = ctw_tab_box(CTW_TAB_LIMITS);
    if (!box) return;
    gtk_box_pack_start(GTK_BOX(box), gtk_label_new("ctw-hook-probe: installed by ctw_install_pages"), FALSE, FALSE, 0);
}
