/* bootcheck_notify_gui.c - srs-gui's no-window Boot Check notification (srs-gui --boot-check-notify FILE; SRS 4.3).
 *
 * The login step (sysreport-search boot-check --notify, Task 8) works out what is due, writes FILE (notify-pending.txt)
 * and execs "srs-gui --boot-check-notify FILE". This shows the ONE notification, marks what it told, and waits up to
 * 30 minutes for its buttons: "Open Boot Check" starts SRS on the Boot Check page, "Keep this change" adds the told items
 * to the good settings. No window, no GTK, no display: GLib/GIO and the session bus only.
 *
 * FILE (plain text, one field per line, "<name> <value>"; read as untrusted: at most 64 KiB, lines of other names ignored):
 *   boot_id <32 lower-case hex digits>   the start-up whose stored snapshot the items are read from (required)
 *   title <text>                         the notification's title (required; at most 255 bytes)
 *   body <text>                          the body on ONE line: "\n" stands for a new line, "\\" for a backslash
 *                                        (at most 2047 bytes after decoding; other control characters become spaces)
 *   due <key>                            one per item told (keys as bootcheck.h: letters, digits, . _ -; at most 256)
 *   end 0|1                              1 = the last start-up's ending is told too
 * At least one due line or "end 1" is required.
 *
 * Exit status: 0 shown (whatever the user did with it), 2 a bad or missing FILE or no stored snapshot for its boot (nothing
 * shown, nothing marked, FILE kept), 3 not shown (no session bus / no notification daemon: the title and body are printed
 * on standard output, nothing is marked and FILE is kept, so the next login tries again).
 * Once the daemon has taken the notification (it gave an id): bc_mark_notified for exactly the due keys (each key's value
 * as the stored snapshot has it; a key the snapshot no longer has is told as removed, if the good settings have it - else it
 * is not a Boot Check item and is skipped) and the ending, then FILE is deleted.
 * Keep: bc_keep for the due keys, leaving out any key of a part (root / user) the good settings do not have (never widened).
 * Open: "srs-gui --gui-open=bootcheck" from PATH, or, in the AppImage, "$APPIMAGE --gui-open=bootcheck" (the AppImage's
 * AppRun hands its arguments to srs-gui); argv, no shell.
 * The body is sent markup-escaped (g_markup_escape_text: & < > ' "), for daemons that read the body as markup; the title
 * is plain text in the notification spec and is sent as it is; the text printed for exit 3 is not escaped. GLib 2.72 is
 * the oldest build (the AppImage, Ubuntu 22.04): G_SPAWN_STDIN_FROM_DEV_NULL (2.74) is guarded. The notification's expire timeout is the wait (1800 s), so the desktop removes
 * it when its buttons stop working (a desktop that keeps a history may keep it there). Test hook (SRS_TESTING=1 only): SRS_TEST_BOOTCHECK_NOTIFY_WAIT_S
 * (digits, at most 1800) stands in for the 1800 s.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bootcheck.h"
#include "bootcheck_gui.h"
#include "srs_notify.h"
#include "runenv.h"   /* srs_exe_beside */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <glib.h>
#include <glib/gstdio.h>

#define BCN_WAIT_S 1800
#define BCN_MAX_FILE (64 * 1024)

typedef struct {
    char boot_id[33];
    char title[256], body[2048];
    int ndue, end, have_id, have_title;
    char due[BC_MAX_ITEMS][BC_KEY];
} bcn_pending;

static int is_id(const char *s)
{
    if (strlen(s) != 32) return 0;
    for (; *s; s++)
        if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f'))) return 0;
    return 1;
}

static int key_ok(const char *k)
{
    size_t l = strlen(k);
    if (!l || l >= BC_KEY) return 0;
    for (; *k; k++)
        if (!g_ascii_isalnum(*k) && *k != '.' && *k != '_' && *k != '-') return 0;
    return 1;
}

/* text into out (n bytes): control characters become spaces; body: "\n" → new line, "\\" → backslash */
static void put_text(char *out, size_t n, const char *in, int body)
{
    size_t o = 0;
    for (; *in && o + 1 < n; in++) {
        unsigned char c = (unsigned char)*in;
        if (body && c == '\\' && (in[1] == 'n' || in[1] == '\\')) { out[o++] = in[1] == 'n' ? '\n' : '\\'; in++; }
        else out[o++] = c < ' ' || c == 0x7f ? ' ' : (char)c;
    }
    out[o] = 0;
}

/* 0 = read and complete; -1 = missing, not a regular file, too big, or a required field missing / bad */
static int read_pending(const char *path, bcn_pending *p)
{
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    struct stat st;
    char *buf;
    ssize_t got = 0, r;
    memset(p, 0, sizeof *p);
    if (fd < 0) { fprintf(stderr, "srs-gui --boot-check-notify: cannot open %s: %s\n", path, g_strerror(errno)); return -1; }
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size > BCN_MAX_FILE) {
        fprintf(stderr, "srs-gui --boot-check-notify: %s is not a notification file\n", path);
        close(fd);
        return -1;
    }
    buf = g_malloc(BCN_MAX_FILE + 1);
    while (got < BCN_MAX_FILE && ((r = read(fd, buf + got, (size_t)(BCN_MAX_FILE - got))) > 0 || (r < 0 && errno == EINTR)))
        if (r > 0) got += r;
    close(fd);
    buf[got] = 0;
    for (char *line = buf, *nl; line < buf + got; line = nl + 1) {
        nl = memchr(line, '\n', (size_t)(buf + got - line));
        if (!nl) nl = buf + got;
        *nl = 0;
        if (strlen(line) != (size_t)(nl - line)) continue;   /* a NUL inside: the line is dropped */
        if (nl > line && nl[-1] == '\r') nl[-1] = 0;
        char *sp = strchr(line, ' ');
        if (!sp) continue;
        *sp = 0;
        const char *v = sp + 1;
        if (!strcmp(line, "boot_id")) {
            if (!is_id(v)) { fprintf(stderr, "srs-gui --boot-check-notify: the boot ID in the file is not 32 hex digits\n"); g_free(buf); return -1; }
            g_strlcpy(p->boot_id, v, sizeof p->boot_id);
            p->have_id = 1;
        } else if (!strcmp(line, "title")) { put_text(p->title, sizeof p->title, v, 0); p->have_title = p->title[0] != 0; }
        else if (!strcmp(line, "body")) put_text(p->body, sizeof p->body, v, 1);
        else if (!strcmp(line, "due")) {
            int i;
            if (!key_ok(v) || p->ndue >= BC_MAX_ITEMS) continue;
            for (i = 0; i < p->ndue && strcmp(p->due[i], v); i++) {}
            if (i == p->ndue) g_strlcpy(p->due[p->ndue++], v, BC_KEY);
        } else if (!strcmp(line, "end")) p->end = !strcmp(v, "1");
    }
    g_free(buf);
    if (!p->have_id || !p->have_title || (!p->ndue && !p->end)) {
        fprintf(stderr, "srs-gui --boot-check-notify: the file has no boot ID, no title or nothing to tell\n");
        return -1;
    }
    return 0;
}

static void got_action(const char *key, void *ud) { g_strlcpy(ud, key, 16); }

/* "Open Boot Check": SRS on the Boot Check page, detached (GLib's spawn reaps through an intermediate child). Which SRS:
   the AppImage file when there is one; else the srs-gui beside this program's own file (the same install also where it is
   not on PATH or another version is; 4.3 final review X4); else srs-gui on PATH */
static void open_page(void)
{
    const char *ai = g_getenv("APPIMAGE");
    char *argv[3] = { (char *)"srs-gui", (char *)"--gui-open=bootcheck", NULL };
    char beside[4200];
    GError *e = NULL;
    if (ai && ai[0] == '/' && g_file_test(ai, G_FILE_TEST_IS_EXECUTABLE)) argv[0] = (char *)ai;
    else if (srs_exe_beside("srs-gui", beside, sizeof beside)) argv[0] = beside;
    gboolean ok;
#if GLIB_CHECK_VERSION(2, 74, 0)
    ok = g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDIN_FROM_DEV_NULL, NULL, NULL, NULL, &e);
#else   /* GLib < 2.74 (the AppImage builds on Ubuntu 22.04): the child gets /dev/null as stdin by default there */
    ok = g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &e);
#endif
    if (!ok) {
        fprintf(stderr, "srs-gui --boot-check-notify: could not start SRS: %s\n", e ? e->message : "?");
        g_clear_error(&e);
    }
}

/* "Keep this change": the due keys into the good settings, except a key of a part good does not have */
static void keep_due(const bcn_pending *p)
{
    bc_snap *now = g_malloc0(sizeof *now), *good = g_malloc0(sizeof *good);
    const char **keys = g_new0(const char *, (gsize)p->ndue + 1);
    int n = 0;
    if (bc_snap_for_boot(p->boot_id, now) || bc_good(good)) {
        fprintf(stderr, "srs-gui --boot-check-notify: Keep: no stored snapshot or no good settings\n");
    } else {
        for (int i = 0; i < p->ndue; i++) {
            const bc_item *it = bc_snap_get(now, p->due[i]);
            if (it && !(good->parts & it->part)) continue;   /* never widen the good settings to a part they lack */
            keys[n++] = p->due[i];
        }
        if (n && bc_keep(now, keys, n)) fprintf(stderr, "srs-gui --boot-check-notify: Keep: the good settings could not be saved\n");
    }
    g_free(keys);
    g_free(now);
    g_free(good);
}

int bootcheck_notify_main(const char *pending_path)
{
    bcn_pending *p;
    bc_snap *now, *good;
    bc_diffs *due;
    GError *err = NULL;
    const char *acts[5] = { "open", "Open Boot Check", NULL, NULL, NULL };
    char action[16] = "";
    int wait_s = BCN_WAIT_S, rc, have_good;
    guint32 id;
    if (!pending_path || !*pending_path) {
        fprintf(stderr, "usage: srs-gui --boot-check-notify FILE\n");
        return 2;
    }
    p = g_malloc0(sizeof *p);
    now = g_malloc0(sizeof *now);
    if (read_pending(pending_path, p)) { rc = 2; goto out; }
    if (bc_snap_for_boot(p->boot_id, now)) {
        fprintf(stderr, "srs-gui --boot-check-notify: no stored Boot Check snapshot for that start-up\n");
        rc = 2;
        goto out;
    }
    if (p->ndue) { acts[2] = "keep"; acts[3] = "Keep this change"; }
    {
        const char *t = g_getenv("SRS_TESTING"), *w = g_getenv("SRS_TEST_BOOTCHECK_NOTIFY_WAIT_S");
        if (t && !strcmp(t, "1") && w && *w && strspn(w, "0123456789") == strlen(w) && strlen(w) <= 4) {
            wait_s = atoi(w);
            if (wait_s > BCN_WAIT_S) wait_s = BCN_WAIT_S;
        }
    }
    {   /* the daemon may read the body as markup (body-markup): & < > escaped; the title is plain text in the spec, sent as
           it is. It lasts as long as its buttons work (the wait); the text printed when it cannot be shown stays as it is */
        char *eb = g_markup_escape_text(p->body, -1);
        id = srs_notify_send(p->title, eb, acts, (wait_s > 0 ? wait_s : 1) * 1000, &err);   /* never 0 (= forever) */
        g_free(eb);
    }
    if (!id) {
        printf("%s\n%s\n", p->title, p->body);
        fprintf(stderr, "srs-gui --boot-check-notify: the notification could not be shown (%s); it is tried again at the next login\n",
                err ? err->message : "no notification service");
        g_clear_error(&err);
        rc = 3;
        goto out;
    }
    /* shown: mark exactly what it told (each key's value from the stored snapshot), then the pending file goes */
    due = g_malloc0(sizeof *due);
    good = g_malloc0(sizeof *good);
    have_good = bc_good(good) == 0;
    for (int i = 0; i < p->ndue; i++) {
        const bc_item *it = bc_snap_get(now, p->due[i]);
        if (!it && !(have_good && bc_snap_get(good, p->due[i]))) continue;   /* in neither: nothing to remember */
        bc_diff *d = &due->d[due->n++];
        g_strlcpy(d->key, p->due[i], sizeof d->key);
        d->kind = bc_kind_of(d->key);
        d->state = it ? BC_D_CHANGED : BC_D_REMOVED;   /* gone from the snapshot: told as removed */
        g_strlcpy(d->now, it ? it->val : "", sizeof d->now);
    }
    if (bc_mark_notified(now, due, p->end))
        fprintf(stderr, "srs-gui --boot-check-notify: could not record what was told; the file is kept\n");
    else if (g_unlink(pending_path) && errno != ENOENT)
        fprintf(stderr, "srs-gui --boot-check-notify: could not remove %s: %s\n", pending_path, g_strerror(errno));
    g_free(due);
    g_free(good);
    srs_notify_wait(id, wait_s, got_action, action);
    if (!strcmp(action, "open")) open_page();
    else if (!strcmp(action, "keep") && p->ndue) keep_due(p);
    rc = 0;
out:
    g_free(now);
    g_free(p);
    return rc;
}
