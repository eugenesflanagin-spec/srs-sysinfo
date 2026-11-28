/* gpu_tune_gui_dlg.h - the one way the SRS Burner tab's pages run a dialog, and the gate of their test scripts (SRS 3.0).
 *
 * A dialog made with GTK_DIALOG_DESTROY_WITH_PARENT is destroyed with its window - for example when the tray's "Quit SRS"
 * destroys the main window while the dialog is up (the tray menu is a D-Bus menu: the dialog's modal grab does not block
 * it). gtk_dialog_run then returns and drops its own reference, so the dialog and every field in it are gone: reading an
 * entry or destroying the dialog afterwards touches freed memory (RTM review M7 / M14; phase 12 fixed it for Try a setting
 * and the expert pages only). gtd_run watches the caller's own pointer to the dialog with a weak pointer: when the dialog
 * went, the pointer is NULL and the answer is Cancel. The caller reads the dialog's fields only while the pointer is set,
 * then calls gtd_end, which destroys the dialog only if it is still there. The page's "hold" counter is raised while the
 * dialog runs, so the page's own memory is kept until the dialog is closed.
 *
 * gtd_test_hooks_ok: a page's test script (SRS_TEST_*_SCRIPT) drives dialogs and presses buttons, so it runs only in a test
 * on a MADE-UP /sys - SRS_TESTING=1 and an absolute SRS_TEST_SYSFS_ROOT, the only kind the card readers take (a relative
 * one is ignored by them, so the page would read the real card) - and, for the pages that talk to SRS's GPU service,
 * with SRS_BURNERD_SOCKET set to a socket that is not the real service's (RTM review L60 / L43).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef GPU_TUNE_GUI_DLG_H
#define GPU_TUNE_GUI_DLG_H

#include <gtk/gtk.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "gpu_tune.h"

/* run *dl modally (shown, the focus on its "cancel" button when it has one); *cur (may be NULL) points at it while it
   runs (the test scripts read it). Returns the response, or GTK_RESPONSE_CANCEL when the dialog was destroyed meanwhile
   (then *dl is NULL). The dialog stays: read its fields while *dl is set, then gtd_end(dl) */
static inline int gtd_run(GtkWidget **dl, int *hold, GtkWidget **cur)
{
    int r;
    GtkWidget *d = *dl, *c = g_object_get_data(G_OBJECT(d), "cancel");
    gtk_widget_show_all(d);
    if (c) gtk_widget_grab_focus(c);
    g_object_add_weak_pointer(G_OBJECT(d), (gpointer *)dl);
    if (cur) *cur = d;
    if (hold) (*hold)++;
    r = gtk_dialog_run(GTK_DIALOG(d));
    if (hold) (*hold)--;
    if (cur && *cur == d) *cur = NULL;   /* (a pointer compare only: d may be gone) */
    return *dl ? r : GTK_RESPONSE_CANCEL;
}

/* the dialog of gtd_run goes (if it is still there) */
static inline void gtd_end(GtkWidget **dl)
{
    GtkWidget *d = *dl;
    if (!d) return;
    g_object_remove_weak_pointer(G_OBJECT(d), (gpointer *)dl);
    *dl = NULL;
    gtk_widget_destroy(d);
}

#define GTD_RELEASE_SOCKET "/run/srs-burnerd.sock"   /* the real service's socket (gpu_tune.c BD_SOCKET) */

/* 1 = this process may run a page's test script (see above); need_socket: the page talks to SRS's GPU service */
static inline int gtd_test_hooks_ok(int need_socket)
{
    const char *t = getenv("SRS_TESTING"), *s = getenv("SRS_BURNERD_SOCKET");
    char *rs, *rr;
    int real;
    if (!t || strcmp(t, "1") || !gtune_test_root()[0]) return 0;   /* an absolute made-up root, as the card readers take it */
    if (!need_socket) return 1;
    if (!s || s[0] != '/') return 0;
    rs = realpath(s, NULL);
    rr = realpath(GTD_RELEASE_SOCKET, NULL);
    real = !strcmp(s, GTD_RELEASE_SOCKET) || (rs && !strcmp(rs, GTD_RELEASE_SOCKET)) || (rs && rr && !strcmp(rs, rr));
    free(rs);
    free(rr);
    return !real;
}

#endif
