/* srs_notify.h - desktop notifications with actions over D-Bus (org.freedesktop.Notifications), for srs-gui (SRS 4.3).
 *
 * One sender for every SRS notification: Power & Cost's alarms (power.c) and Boot Check's login notification
 * (bootcheck_notify_gui.c). Every notification is sent as app "SRS", icon "srs", with the hint desktop-entry=srs-gui.
 *
 *   srs_notify_send  shows a notification; actions = key, label, key, label, ..., NULL (NULL or empty: none); expire_ms as
 *                    the spec's expire_timeout (-1 = the desktop's default, 0 = until the user closes it). Returns the
 *                    notification's id, or 0 when it was not shown (no session bus, no notification daemon, an error:
 *                    *err says why). A call with actions starts listening for its answer BEFORE it is sent, so a click
 *                    that comes at once is not lost; srs_notify_wait collects it. Synchronous (at most 5 s for the
 *                    daemon's answer): for srs-gui's no-window mode, not for a window's thread.
 *   srs_notify_post  power.c's alarms: no actions, the desktop's default expiry, sent without waiting for the daemon's
 *                    answer (never blocks the window's thread on a slow daemon; as before 4.3). Nothing is returned.
 *   srs_notify_wait  waits up to max_s seconds (runs a main loop on the calling thread's default context) for the
 *                    notification id to be answered: an action → cb(key, ud) once and 1; closed (by the user, expired,
 *                    or by the desktop) or the time is over → 0. The notification is left as it is when the time is
 *                    over (a user who was away still reads it; its buttons then do nothing). For a notification sent
 *                    with actions only.
 *
 * GLib/GIO only (no GTK, no display): srs-gui's no-window mode uses it before any window exists.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_NOTIFY_H
#define SRS_NOTIFY_H

#include <stddef.h>
#include <glib.h>

typedef void (*srs_notify_action_cb)(const char *action_key, void *ud);
guint32 srs_notify_send(const char *title, const char *body, const char *const *actions /* key,label,... NULL */,
                        int expire_ms, GError **err);           /* 0 = not shown (no daemon / no bus) */
void srs_notify_post(const char *title, const char *body);   /* fire and forget, no actions */
int srs_notify_wait(guint32 id, int max_s, srs_notify_action_cb cb, void *ud);   /* 1 = an action came, 0 = closed/timeout */

#endif
