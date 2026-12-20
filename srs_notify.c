/* srs_notify.c - desktop notifications with actions over D-Bus, for srs-gui (SRS 4.3). See srs_notify.h.
 *
 * The Notify call is the one power.c sent before 4.3 (moved here): app "SRS", replaces 0, icon "srs", hint
 * desktop-entry=srs-gui, 5 s for the daemon's answer. srs_notify_post sends it exactly as power.c did (no answer waited
 * for); srs_notify_send (new in 4.3) adds actions, waits for the id, and listens for the answer (ActionInvoked /
 * NotificationClosed) from before the call, queued here and taken by srs_notify_wait.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "srs_notify.h"

#include <gio/gio.h>
#include <string.h>

#define NQ 32
static struct {
    GDBusConnection *c;   /* kept while anything listens */
    guint sub_act, sub_close;
    int n;
    struct { guint32 id; int closed; char key[64]; } q[NQ];   /* answers that came, oldest first */
} S;

static void on_answer(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *sig,
                      GVariant *params, gpointer ud)
{
    guint32 id = 0, reason = 0;
    const char *key = "";
    (void)c; (void)sender; (void)path; (void)iface; (void)ud;
    if (!strcmp(sig, "ActionInvoked") && g_variant_is_of_type(params, G_VARIANT_TYPE("(us)"))) g_variant_get(params, "(u&s)", &id, &key);
    else if (!strcmp(sig, "NotificationClosed") && g_variant_is_of_type(params, G_VARIANT_TYPE("(uu)"))) g_variant_get(params, "(uu)", &id, &reason);
    else return;
    if (!id) return;
    if (S.n == NQ) { memmove(&S.q[0], &S.q[1], sizeof S.q[0] * (NQ - 1)); S.n--; }
    S.q[S.n].id = id;
    S.q[S.n].closed = !strcmp(sig, "NotificationClosed");
    g_strlcpy(S.q[S.n].key, key, sizeof S.q[S.n].key);
    S.n++;
}

static void listen_on(GDBusConnection *c)
{
    if (S.c == c) return;
    if (S.c) {
        g_dbus_connection_signal_unsubscribe(S.c, S.sub_act);
        g_dbus_connection_signal_unsubscribe(S.c, S.sub_close);
        g_object_unref(S.c);
    }
    S.c = g_object_ref(c);
    S.n = 0;
    S.sub_act = g_dbus_connection_signal_subscribe(c, "org.freedesktop.Notifications", "org.freedesktop.Notifications", "ActionInvoked",
                                                   "/org/freedesktop/Notifications", NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_answer, NULL, NULL);
    S.sub_close = g_dbus_connection_signal_subscribe(c, "org.freedesktop.Notifications", "org.freedesktop.Notifications", "NotificationClosed",
                                                     "/org/freedesktop/Notifications", NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_answer, NULL, NULL);
}

/* the Notify call's arguments (the same for every SRS notification): app SRS, replaces 0, icon srs, hint desktop-entry=srs-gui;
   *nact = the number of action strings (pairs) */
static GVariant *notify_args(const char *title, const char *body, const char *const *actions, int expire_ms, int *nact)
{
    GVariantBuilder acts, hints;
    int i;
    g_variant_builder_init(&acts, G_VARIANT_TYPE("as"));
    for (i = 0; actions && actions[i] && actions[i + 1]; i += 2) {
        g_variant_builder_add(&acts, "s", actions[i]);
        g_variant_builder_add(&acts, "s", actions[i + 1]);
    }
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("srs-gui"));
    if (nact) *nact = i;
    return g_variant_new("(susssasa{sv}i)", "SRS", 0u, "srs", title ? title : "", body ? body : "", &acts, &hints, expire_ms);
}

guint32 srs_notify_send(const char *title, const char *body, const char *const *actions, int expire_ms, GError **err)
{
    GDBusConnection *c = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, err);
    GVariant *args, *r;
    guint32 id = 0;
    int nact = 0;
    if (!c) return 0;
    args = notify_args(title, body, actions, expire_ms, &nact);
    if (nact) listen_on(c);   /* before the call: an answer that comes at once is queued, not lost */
    r = g_dbus_connection_call_sync(c, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                                    "Notify", args, G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, err);
    if (r) {
        g_variant_get(r, "(u)", &id);
        g_variant_unref(r);
    }
    g_object_unref(c);
    return id;
}

void srs_notify_post(const char *title, const char *body)
{
    GDBusConnection *c = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (!c) return;
    g_dbus_connection_call(c, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                           "Notify", notify_args(title, body, NULL, -1, NULL), NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, NULL, NULL);
    g_object_unref(c);
}

typedef struct { GMainLoop *loop; } waiter;

static gboolean wait_tick(gpointer p) { g_main_loop_quit(((waiter *)p)->loop); return G_SOURCE_CONTINUE; }

/* the first queued answer for id: 1 action (key copied), 0 closed, -1 none yet; answers for id are taken off the queue */
static int take(guint32 id, char *key, size_t kn)
{
    int i, r = -1;
    for (i = 0; i < S.n && r < 0; i++) {
        if (S.q[i].id != id) continue;
        r = S.q[i].closed ? 0 : 1;
        if (r == 1) g_strlcpy(key, S.q[i].key, kn);
        memmove(&S.q[i], &S.q[i + 1], sizeof S.q[0] * (size_t)(S.n - i - 1));
        S.n--;
        i--;
    }
    return r;
}

int srs_notify_wait(guint32 id, int max_s, srs_notify_action_cb cb, void *ud)
{
    waiter w;
    gint64 end = g_get_monotonic_time() + (gint64)(max_s > 0 ? max_s : 0) * G_USEC_PER_SEC;
    char key[64] = "";
    int r = -1;
    guint tick;
    if (!id || !S.c) return 0;
    w.loop = g_main_loop_new(NULL, FALSE);
    tick = g_timeout_add(200, wait_tick, &w);   /* the loop wakes 5 times a second to look at the queue and the clock */
    while ((r = take(id, key, sizeof key)) < 0 && g_get_monotonic_time() < end && !g_dbus_connection_is_closed(S.c)) g_main_loop_run(w.loop);
    if (r < 0) {   /* the answer of the last moment: what the loop already has */
        while (g_main_context_iteration(NULL, FALSE)) {}
        r = take(id, key, sizeof key);
    }
    g_source_remove(tick);
    g_main_loop_unref(w.loop);
    if (r == 1) {
        if (cb) cb(key, ud);
        return 1;
    }
    return 0;
}
