/* sensor_log_gui.c - SRS 4.2.1: the Sensors tab's "Log to file" button and status line (see sensor_log_gui.h).
 * The log runs on a thread of its own (slog_run); the window's main loop only starts it, asks it to stop, gives it the name
 * of the SRS test that is running (bench.lock, read on the main thread like the window's other load checks) and shows how
 * far it is.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "sensor_log_gui.h"
#include "sensor_log.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static struct {
    GMutex mx;
    GThread *th;
    slog_job job;
    volatile int stop;
    int running, ran, rc;
    char path[1100], patbuf[1024];
    const char *pats[64];
    int npat;
    char run[100];                 /* the test running now (set on the main loop, read by the log's thread) */
    /* copies of the job's progress for the main loop (under mx) */
    long rows;
    double elapsed;
    int ncol;
    char why[80], err[300], sumpath[1100], cur_run[100];
    GSList *buttons, *labels;
    guint timer;
    int exit_hook;
} S;

static const char *base_name(const char *p)
{
    const char *b = strrchr(p, '/');
    return b ? b + 1 : p;
}

/* ---------------------------------------------------------------- the log's thread */
static void get_run(char *out, size_t n, void *ud)
{
    (void)ud;
    g_mutex_lock(&S.mx);
    snprintf(out, n, "%s", S.run);
    g_mutex_unlock(&S.mx);
}

static void progress(const slog_job *j, void *ud)
{
    (void)ud;
    g_mutex_lock(&S.mx);
    S.rows = j->rows;
    S.elapsed = j->elapsed;
    S.ncol = j->ncol;
    snprintf(S.cur_run, sizeof S.cur_run, "%s", j->run);
    g_mutex_unlock(&S.mx);
}

static void refresh(void);
static void status_text(char *s, size_t n);

static gboolean on_done(gpointer d)
{
    (void)d;
    if (S.th) { g_thread_join(S.th); S.th = NULL; }
    S.running = 0;
    if (S.timer) { g_source_remove(S.timer); S.timer = 0; }
    refresh();
    {
        const char *t = getenv("SRS_TESTING");
        if (t && !strcmp(t, "1")) {
            char st[1600];
            status_text(st, sizeof st);
            fprintf(stderr, "SRS-TEST: sensor log: %s\n", st);
        }
    }
    if (S.rc == 2) {   /* it never started: say why */
        GtkWidget *dl = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK,
                                               "The sensor log did not start: %s.", S.err);
        gtk_window_set_title(GTK_WINDOW(dl), "Sensor log");
        gtk_dialog_run(GTK_DIALOG(dl));
        gtk_widget_destroy(dl);
    }
    return G_SOURCE_REMOVE;
}

static gpointer thread_fn(gpointer d)
{
    int rc;
    (void)d;
    rc = slog_run(&S.job);
    g_mutex_lock(&S.mx);
    S.rc = rc;
    snprintf(S.why, sizeof S.why, "%s", S.job.why ? S.job.why : "");
    snprintf(S.err, sizeof S.err, "%s", S.job.err);
    snprintf(S.sumpath, sizeof S.sumpath, "%s", S.job.sumpath);
    g_mutex_unlock(&S.mx);
    g_idle_add(on_done, NULL);
    return NULL;
}

/* SRS closes while a log runs: end it as Stop does, so the summary is written (at exit, and from the window's SIGTERM /
   SIGHUP / SIGINT handler, which ends the process without exit handlers) */
void slog_gui_shutdown(void)
{
    if (!S.th) return;
    S.stop = 1;
    g_thread_join(S.th);
    S.th = NULL;
}

/* ---------------------------------------------------------------- the button and the status line */
static void status_text(char *s, size_t n)
{
    char d[32], iv[32];
    g_mutex_lock(&S.mx);
    slog_hms(S.elapsed, d, sizeof d);
    slog_num(S.job.interval, S.job.interval == floor(S.job.interval) ? 0 : 1, iv, sizeof iv);
    if (S.running)
        snprintf(s, n, "Logging %d sensors every %s s to %s, %s so far (%ld rows)%s%s%s", S.ncol, iv, base_name(S.path), d, S.rows,
                 S.cur_run[0] ? ". Test running: " : "", S.cur_run, S.cur_run[0] ? "" : ".");
    else if (S.rc == 2)
        snprintf(s, n, "The sensor log did not start: %s.", S.err);
    else
        snprintf(s, n, "Sensor log ended (%s): %ld rows over %s in %s; minimum, average and maximum in %s%s%s", S.why[0] ? S.why : "-",
                 S.rows, d, base_name(S.path), S.sumpath[0] ? base_name(S.sumpath) : "(the summary could not be written)",
                 S.rc == 1 && S.err[0] ? ". " : ".", S.rc == 1 ? S.err : "");
    g_mutex_unlock(&S.mx);
}

static void set_button(GtkWidget *b)
{
    /* no Alt+letter: every letter of these labels is taken on the item tabs (tools/check-mnemonics.py), as for Reset view */
    gtk_button_set_label(GTK_BUTTON(b), S.running ? "Stop logging" : "Log to file...");
    gtk_widget_set_tooltip_text(b, S.running ? "End the sensor log now; its summary (minimum, average, maximum) is written beside it"
                                             : "Write the sensors' readings to a CSV file every second (or another interval) until you "
                                               "press Stop or for a set time, with a summary when it ends. Only reads.");
}

static void refresh(void)
{
    GSList *i;
    char s[1600];
    status_text(s, sizeof s);
    for (i = S.buttons; i; i = i->next) set_button(i->data);
    for (i = S.labels; i; i = i->next) {
        gtk_label_set_text(GTK_LABEL(i->data), s);
        gtk_widget_set_tooltip_text(i->data, S.path[0] ? S.path : NULL);
        gtk_widget_set_visible(i->data, S.running || S.ran);
    }
}

static gboolean on_timer(gpointer d)
{
    char run[100];
    (void)d;
    slog_current_run(run, sizeof run);   /* bench.lock, on the main loop */
    g_mutex_lock(&S.mx);
    snprintf(S.run, sizeof S.run, "%s", run);
    g_mutex_unlock(&S.mx);
    refresh();
    return G_SOURCE_CONTINUE;
}

static void forget(gpointer w, GObject *gone)
{
    (void)w;
    S.buttons = g_slist_remove(S.buttons, gone);
    S.labels = g_slist_remove(S.labels, gone);
}

static void begin(const char *fn, double interval, double duration, const char *patterns, int with_pm);
static void start_log(GtkWidget *b)
{
    GtkWidget *top = gtk_widget_get_toplevel(b), *dl, *g, *iv, *du, *pat, *pm, *note;
    char name[80], *fn = NULL;
    const char *dir = g_get_user_special_dir(G_USER_DIRECTORY_DOCUMENTS);
    time_t now = time(NULL);
    struct tm tm;
    int resp;
    dl = gtk_file_chooser_dialog_new("Log the sensors to a CSV file", GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, GTK_FILE_CHOOSER_ACTION_SAVE,
                                     "_Cancel", GTK_RESPONSE_CANCEL, "_Start logging", GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dl), TRUE);
    if (dir && g_file_test(dir, G_FILE_TEST_IS_DIR)) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dl), dir);
    localtime_r(&now, &tm);
    strftime(name, sizeof name, "srs-sensors-%Y-%m-%d-%H%M%S.csv", &tm);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dl), name);
    g = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(g), 6);
    gtk_grid_set_column_spacing(GTK_GRID(g), 8);
    iv = gtk_spin_button_new_with_range(SLOG_MIN_INTERVAL, SLOG_MAX_INTERVAL, 0.5);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(iv), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(iv), S.job.interval > 0 ? S.job.interval : 1);
    du = gtk_spin_button_new_with_range(0, 24 * 60, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(du), S.job.duration > 0 ? S.job.duration / 60 : 0);
    pat = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(pat), "every sensor (or e.g. k10temp*, *fan*, amdgpu*)");
    gtk_entry_set_text(GTK_ENTRY(pat), S.patbuf);
    gtk_widget_set_hexpand(pat, TRUE);
    pm = gtk_check_button_new_with_label("Add the CPU's PM table values (needs the ryzen_smu driver; read at most once a second)");
    gtk_widget_set_tooltip_text(pm, "Off by default. Each read of the PM table is a request to the CPU's own controller, so SRS reads it at "
                                    "most once a second; without the ryzen_smu driver there is nothing to add.");
    note = gtk_label_new("The file gets the time, the SRS test running at that moment (if any) and each sensor's reading, with a dot "
                         "as the decimal mark. No host name, user name or serial number. Each row is saved to the disk at once, so "
                         "a log that ends in a crash keeps its rows. When the log ends, a summary (minimum, average, maximum) is "
                         "written beside it as FILE.summary.txt.");
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(note), 0);
    gtk_label_set_max_width_chars(GTK_LABEL(note), 90);
    gtk_grid_attach(GTK_GRID(g), gtk_label_new("Every (seconds):"), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), iv, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), gtk_label_new("Stop after (minutes, 0 = when you press Stop):"), 2, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), du, 3, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), gtk_label_new("Only these sensors:"), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(g), pat, 1, 1, 3, 1);
    gtk_grid_attach(GTK_GRID(g), pm, 0, 2, 4, 1);
    gtk_grid_attach(GTK_GRID(g), note, 0, 3, 4, 1);
    gtk_widget_show_all(g);
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(dl), g);
    resp = gtk_dialog_run(GTK_DIALOG(dl));
    if (resp == GTK_RESPONSE_ACCEPT) fn = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dl));
    if (fn) {
        begin(fn, gtk_spin_button_get_value(GTK_SPIN_BUTTON(iv)), gtk_spin_button_get_value(GTK_SPIN_BUTTON(du)) * 60,
              gtk_entry_get_text(GTK_ENTRY(pat)), gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(pm)));
        g_free(fn);
    }
    gtk_widget_destroy(dl);
    refresh();
}

/* start a log (the dialog's answers, or a test's) */
static void begin(const char *fn, double interval, double duration, const char *patterns, int with_pm)
{
    {
        char *s, *t;
        memset(&S.job, 0, sizeof S.job);
        snprintf(S.path, sizeof S.path, "%s", fn);
        snprintf(S.patbuf, sizeof S.patbuf, "%s", patterns ? patterns : "");
        S.npat = 0;
        {
            static char work[1024];   /* the patterns live as long as the log (S.pats points into it) */
            snprintf(work, sizeof work, "%s", S.patbuf);
            s = work;
            while ((t = strsep(&s, ",")) && S.npat < 64) {
                while (*t == ' ') t++;
                if (*t) { char *e = t + strlen(t); while (e > t && e[-1] == ' ') *--e = 0; S.pats[S.npat++] = t; }
            }
        }
        S.job.path = S.path;
        S.job.interval = interval;
        S.job.duration = duration;
        S.job.pat = S.pats;
        S.job.npat = S.npat;
        S.job.with_pm = with_pm;
        S.job.stop = &S.stop;
        S.job.get_run = get_run;
        S.job.progress = progress;
        S.stop = 0;
        S.rows = 0; S.elapsed = 0; S.ncol = 0; S.rc = 0;
        S.why[0] = S.err[0] = S.sumpath[0] = S.cur_run[0] = 0;
        slog_current_run(S.run, sizeof S.run);
        S.running = S.ran = 1;
        if (!S.exit_hook) { atexit(slog_gui_shutdown); S.exit_hook = 1; }
        S.th = g_thread_new("srs-sensor-log", thread_fn, NULL);
        if (getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1")) fprintf(stderr, "SRS-TEST: sensor log started: %s\n", base_name(S.path));
        S.timer = g_timeout_add(500, on_timer, NULL);
    }
    refresh();
}

static void on_click(GtkButton *b, gpointer d)
{
    (void)d;
    if (S.running) { S.stop = 1; return; }   /* the thread ends the log and writes the summary; on_done updates */
    start_log(GTK_WIDGET(b));
}

/* tests (SRS_TESTING=1 only): SRS_TEST_SENSOR_LOG=FILE starts a log to FILE when the Sensors tab opens, without the dialog;
   SRS_TEST_SENSOR_LOG_INTERVAL (default 0.5), SRS_TEST_SENSOR_LOG_SECONDS (default 0 = until Stop or SRS ends),
   SRS_TEST_SENSOR_LOG_SENSORS (patterns) */
static gboolean test_start(gpointer d)
{
    const char *f = getenv("SRS_TEST_SENSOR_LOG"), *iv = getenv("SRS_TEST_SENSOR_LOG_INTERVAL"), *du = getenv("SRS_TEST_SENSOR_LOG_SECONDS");
    (void)d;
    if (!S.running && f && *f)
        begin(f, iv ? atof(iv) : 0.5, du ? atof(du) : 0, getenv("SRS_TEST_SENSOR_LOG_SENSORS"), 0);
    return G_SOURCE_REMOVE;
}

GtkWidget *slog_gui_button(void)
{
    GtkWidget *b = gtk_button_new_with_label("Log to file...");
    S.buttons = g_slist_prepend(S.buttons, b);
    g_object_weak_ref(G_OBJECT(b), forget, NULL);
    g_signal_connect(b, "clicked", G_CALLBACK(on_click), NULL);
    set_button(b);
    {
        const char *t = getenv("SRS_TESTING");
        if (t && !strcmp(t, "1") && getenv("SRS_TEST_SENSOR_LOG") && !S.ran) { S.ran = 1; g_idle_add(test_start, NULL); }
    }
    return b;
}

GtkWidget *slog_gui_status(void)
{
    GtkWidget *l = gtk_label_new("");
    char s[1600];
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    gtk_widget_set_can_focus(l, FALSE);
    gtk_widget_set_margin_start(l, 8);
    gtk_widget_set_margin_end(l, 8);
    gtk_widget_set_no_show_all(l, TRUE);
    S.labels = g_slist_prepend(S.labels, l);
    g_object_weak_ref(G_OBJECT(l), forget, NULL);
    status_text(s, sizeof s);
    gtk_label_set_text(GTK_LABEL(l), s);
    gtk_widget_set_visible(l, S.running || S.ran);
    return l;
}
