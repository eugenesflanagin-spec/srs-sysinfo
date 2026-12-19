/* tests/fake_notifyd.c - SRS 4.3: a stand-in desktop notification daemon (org.freedesktop.Notifications) on a private
 * D-Bus bus, for the Boot Check notification tests (tests/bootcheck-notify-test.sh). Never run it on the real desktop bus:
 * it would take the desktop's notification name (it refuses when SRS_TEST_PRIVATE_BUS is not set).
 * Build: make dist/test/fake-notifyd (pkg-config gio-2.0)
 *
 * Environment:
 *   FAKE_NOTIFYD_LOG=FILE     each Notify call is appended to FILE, one field per line:
 *                               notify <id>
 *                               app <app name>
 *                               icon <icon>
 *                               title <summary>
 *                               body <body, newlines written as \n, backslashes as \\>
 *                               action <key> <label>     (one per action pair)
 *                               hint <name> <value>      (strings as they are, other types printed by GLib)
 *                               expire <ms>
 *                               end
 *   FAKE_NOTIFYD_READY=FILE   written once the name is owned (the test waits for it before it sends anything)
 *   FAKE_NOTIFYD_CLICK=WHAT   after each Notify (100 ms later, from the main loop, not inside the call):
 *                               open | keep | <any action key>  ActionInvoked(id, WHAT), then NotificationClosed(id, 2)
 *                               close                           NotificationClosed(id, 1) only (expired)
 *                               none (default)                  nothing
 * GetCapabilities answers "actions", "body"; GetServerInformation "fake-notifyd"; CloseNotification(id) is logged as
 * "close <id>".
 * The daemon ends with SIGTERM / SIGINT or when the bus goes away.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include <gio/gio.h>
#include <glib-unix.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char introspection_xml[] =
    "<node>"
    " <interface name='org.freedesktop.Notifications'>"
    "  <method name='Notify'>"
    "   <arg type='s' name='app_name' direction='in'/>"
    "   <arg type='u' name='replaces_id' direction='in'/>"
    "   <arg type='s' name='app_icon' direction='in'/>"
    "   <arg type='s' name='summary' direction='in'/>"
    "   <arg type='s' name='body' direction='in'/>"
    "   <arg type='as' name='actions' direction='in'/>"
    "   <arg type='a{sv}' name='hints' direction='in'/>"
    "   <arg type='i' name='expire_timeout' direction='in'/>"
    "   <arg type='u' name='id' direction='out'/>"
    "  </method>"
    "  <method name='CloseNotification'><arg type='u' name='id' direction='in'/></method>"
    "  <method name='GetCapabilities'><arg type='as' name='caps' direction='out'/></method>"
    "  <method name='GetServerInformation'>"
    "   <arg type='s' name='name' direction='out'/><arg type='s' name='vendor' direction='out'/>"
    "   <arg type='s' name='version' direction='out'/><arg type='s' name='spec_version' direction='out'/>"
    "  </method>"
    "  <signal name='NotificationClosed'><arg type='u' name='id'/><arg type='u' name='reason'/></signal>"
    "  <signal name='ActionInvoked'><arg type='u' name='id'/><arg type='s' name='action_key'/></signal>"
    " </interface>"
    "</node>";

static GMainLoop *g_loop;
static guint32 g_next_id = 41;   /* the first id is 42 */

typedef struct { GDBusConnection *c; guint32 id; char *what; } click_t;

static void log_line(FILE *f, const char *field, const char *v)
{
    fprintf(f, "%s ", field);
    for (; v && *v; v++) {
        if (*v == '\n') fputs("\\n", f);
        else if (*v == '\\') fputs("\\\\", f);
        else fputc(*v, f);
    }
    fputc('\n', f);
}

static gboolean click_cb(gpointer p)
{
    click_t *k = p;
    if (!strcmp(k->what, "close")) {
        g_dbus_connection_emit_signal(k->c, NULL, "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                                      "NotificationClosed", g_variant_new("(uu)", k->id, 1u), NULL);
    } else {
        g_dbus_connection_emit_signal(k->c, NULL, "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                                      "ActionInvoked", g_variant_new("(us)", k->id, k->what), NULL);
        g_dbus_connection_emit_signal(k->c, NULL, "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                                      "NotificationClosed", g_variant_new("(uu)", k->id, 2u), NULL);
    }
    g_dbus_connection_flush_sync(k->c, NULL, NULL);
    g_object_unref(k->c);
    g_free(k->what);
    g_free(k);
    return G_SOURCE_REMOVE;
}

static void on_call(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method,
                    GVariant *params, GDBusMethodInvocation *inv, gpointer ud)
{
    (void)sender; (void)path; (void)iface; (void)ud;
    if (!strcmp(method, "Notify")) {
        const char *app, *icon, *summary, *body, *logp = g_getenv("FAKE_NOTIFYD_LOG"), *click = g_getenv("FAKE_NOTIFYD_CLICK");
        guint32 rep;
        gint32 expire;
        GVariant *acts, *hints;
        guint32 id = ++g_next_id;
        g_variant_get(params, "(&su&s&s&s@as@a{sv}i)", &app, &rep, &icon, &summary, &body, &acts, &hints, &expire);
        if (logp && *logp) {
            FILE *f = fopen(logp, "a");
            if (f) {
                gsize n = 0, i;
                const char **a = g_variant_get_strv(acts, &n);
                GVariantIter it;
                const char *hk;
                GVariant *hv;
                fprintf(f, "notify %u\n", id);
                log_line(f, "app", app);
                log_line(f, "icon", icon);
                log_line(f, "title", summary);
                log_line(f, "body", body);
                for (i = 0; i + 1 < n; i += 2) fprintf(f, "action %s %s\n", a[i], a[i + 1]);
                g_free(a);
                g_variant_iter_init(&it, hints);
                while (g_variant_iter_next(&it, "{&sv}", &hk, &hv)) {
                    if (g_variant_is_of_type(hv, G_VARIANT_TYPE_STRING)) fprintf(f, "hint %s %s\n", hk, g_variant_get_string(hv, NULL));
                    else { char *s = g_variant_print(hv, FALSE); fprintf(f, "hint %s %s\n", hk, s); g_free(s); }
                    g_variant_unref(hv);
                }
                fprintf(f, "expire %d\nend\n", expire);
                fclose(f);
            }
        }
        g_variant_unref(acts);
        g_variant_unref(hints);
        g_dbus_method_invocation_return_value(inv, g_variant_new("(u)", id));
        if (click && *click && strcmp(click, "none")) {
            click_t *k = g_new0(click_t, 1);
            k->c = g_object_ref(c);
            k->id = id;
            k->what = g_strdup(click);
            g_timeout_add(100, click_cb, k);
        }
    } else if (!strcmp(method, "CloseNotification")) {
        const char *logp = g_getenv("FAKE_NOTIFYD_LOG");
        guint32 id;
        g_variant_get(params, "(u)", &id);
        if (logp && *logp) {
            FILE *f = fopen(logp, "a");
            if (f) { fprintf(f, "close %u\n", id); fclose(f); }
        }
        g_dbus_method_invocation_return_value(inv, NULL);
    } else if (!strcmp(method, "GetCapabilities")) {
        const char *caps[] = { "actions", "body", NULL };
        g_dbus_method_invocation_return_value(inv, g_variant_new("(^as)", caps));
    } else if (!strcmp(method, "GetServerInformation")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(ssss)", "fake-notifyd", "SRS tests", "1", "1.2"));
    } else {
        g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.UnknownMethod", "no such method");
    }
}

static const GDBusInterfaceVTable vtable = { on_call, NULL, NULL, { 0 } };

static void on_bus(GDBusConnection *c, const char *name, gpointer ud)
{
    GDBusNodeInfo *info = ud;
    GError *e = NULL;
    (void)name;
    if (!g_dbus_connection_register_object(c, "/org/freedesktop/Notifications", info->interfaces[0], &vtable, NULL, NULL, &e)) {
        fprintf(stderr, "fake-notifyd: %s\n", e ? e->message : "cannot register the object");
        g_clear_error(&e);
        exit(1);
    }
}

static void on_name(GDBusConnection *c, const char *name, gpointer ud)
{
    const char *ready = g_getenv("FAKE_NOTIFYD_READY");
    (void)c; (void)name; (void)ud;
    if (ready && *ready) g_file_set_contents(ready, "ready\n", -1, NULL);
}

static void on_lost(GDBusConnection *c, const char *name, gpointer ud)
{
    (void)name; (void)ud;
    fprintf(stderr, "fake-notifyd: %s\n", c ? "the name is taken by another program" : "no session bus");
    exit(1);
}

static gboolean on_signal(gpointer ud) { (void)ud; g_main_loop_quit(g_loop); return G_SOURCE_REMOVE; }

int main(void)
{
    GDBusNodeInfo *info;
    guint own;
    if (!g_getenv("SRS_TEST_PRIVATE_BUS")) {
        fprintf(stderr, "fake-notifyd: refusing to run outside a test's private bus (SRS_TEST_PRIVATE_BUS is not set)\n");
        return 2;
    }
    info = g_dbus_node_info_new_for_xml(introspection_xml, NULL);
    if (!info) return 1;
    g_loop = g_main_loop_new(NULL, FALSE);
    own = g_bus_own_name(G_BUS_TYPE_SESSION, "org.freedesktop.Notifications", G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
                         on_bus, on_name, on_lost, info, NULL);
    g_unix_signal_add(SIGTERM, on_signal, NULL);
    g_unix_signal_add(SIGINT, on_signal, NULL);
    g_main_loop_run(g_loop);
    g_bus_unown_name(own);
    g_main_loop_unref(g_loop);
    g_dbus_node_info_unref(info);
    return 0;
}
