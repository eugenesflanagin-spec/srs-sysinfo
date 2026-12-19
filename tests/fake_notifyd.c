/* tests/fake_notifyd.c - SRS 4.3: a stand-in desktop notification daemon (org.freedesktop.Notifications) on a private
 * D-Bus bus, for the Boot Check notification tests. Task 1 (the shared scaffold): an empty GLib main; stream A fills it
 * in (Task 7). Build: make dist/test/fake-notifyd (pkg-config gio-2.0)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include <gio/gio.h>

int main(void)
{
    GMainLoop *loop = g_main_loop_new(NULL, FALSE);
    g_main_loop_unref(loop);
    return 0;
}
